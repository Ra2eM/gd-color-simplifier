#include "ColorSimplifier.hpp"
#include "ObjectColorInspector.hpp"

#include <Geode/Enums.hpp>
#include <Geode/ObjectIDs.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/GradientTriggerObject.hpp>
#include <Geode/binding/GJSpriteColor.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/GJEffectManager.hpp>
#include <Geode/binding/ColorAction.hpp>
#include <Geode/binding/ColorActionSprite.hpp>
#include <Geode/binding/GameToolbox.hpp>
#include <Geode/loader/Log.hpp>
#include <Geode/utils/casts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace {
using ClassificationFlags = std::uint16_t;

bool hasClassification(
    ObjectColorInspection const& inspection,
    ColorClassification classification
) {
    return (
        inspection.classificationFlags &
        static_cast<ClassificationFlags>(classification)
    ) != 0;
}

bool isSafeStaticObject(ObjectColorInspection const& inspection) {
    return inspection.safeForFutureSimplification &&
        hasClassification(inspection, ColorClassification::StaticColor) &&
        !hasClassification(inspection, ColorClassification::Unsupported) &&
        !hasClassification(inspection, ColorClassification::SpecialHandling) &&
        !hasClassification(inspection, ColorClassification::TriggerDependent) &&
        !hasClassification(inspection, ColorClassification::Animated) &&
        !hasClassification(inspection, ColorClassification::CopiedColor);
}

bool parseStrictInt(char const* str, int& outValue) {
    if (!str || *str == '\0') {
        return false;
    }
    char* end = nullptr;
    long const val = std::strtol(str, &end, 10);
    if (end == str || *end != '\0' ||
        val < std::numeric_limits<int>::min() ||
        val > std::numeric_limits<int>::max()) {
        return false;
    }
    outValue = static_cast<int>(val);
    return true;
}

bool isReasonTheoreticallySupportable(std::string const& reason) {
    return reason.find("pulse trigger") != std::string::npos ||
        reason.find("legacy or area tint trigger") != std::string::npos ||
        reason.find("glow color configuration") != std::string::npos ||
        reason.find("non-standard game object class") != std::string::npos ||
        reason.find("special or non-colorable") != std::string::npos ||
        reason.find("WHITE") != std::string::npos ||
        reason.find("exact rendered RGB") != std::string::npos;
}

std::string buildUnsafeReason(ObjectColorInspection const& inspection, bool isTrigger) {
    if (!inspection.reasons.empty()) {
        return inspection.reasons.front();
    }
    if (isTrigger) {
        return "Selected object is a trigger.";
    }
    if (hasClassification(inspection, ColorClassification::Animated)) {
        return "Object is animated.";
    }
    if (hasClassification(inspection, ColorClassification::CopiedColor)) {
        return "Object uses a copied color channel.";
    }
    if (hasClassification(inspection, ColorClassification::TriggerDependent)) {
        return "Object is dependent on a trigger.";
    }
    if (hasClassification(inspection, ColorClassification::SpecialHandling)) {
        return "Object requires special handling.";
    }
    if (hasClassification(inspection, ColorClassification::Unsupported)) {
        return "Object is marked unsupported.";
    }
    if (!hasClassification(inspection, ColorClassification::StaticColor)) {
        return "Object is not classified as StaticColor.";
    }
    return "Object failed safeForFutureSimplification check.";
}

std::string buildFailedCondition(ObjectColorInspection const& inspection, bool isTrigger) {
    if (isTrigger) {
        return "m_isTrigger";
    }
    if (hasClassification(inspection, ColorClassification::Unsupported)) {
        return "ColorClassification::Unsupported";
    }
    if (hasClassification(inspection, ColorClassification::Animated)) {
        return "ColorClassification::Animated";
    }
    if (hasClassification(inspection, ColorClassification::CopiedColor)) {
        return "ColorClassification::CopiedColor";
    }
    if (hasClassification(inspection, ColorClassification::TriggerDependent)) {
        return "ColorClassification::TriggerDependent";
    }
    if (hasClassification(inspection, ColorClassification::SpecialHandling)) {
        return "ColorClassification::SpecialHandling";
    }
    if (!inspection.safeForFutureSimplification) {
        return "safeForFutureSimplification==false";
    }
    return "isSafeStaticObject";
}

bool isFiniteRGB(RGBColor const& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b);
}

bool isFiniteHSV(HSVColor const& h) {
    return std::isfinite(h.h) && std::isfinite(h.s) && std::isfinite(h.v);
}

int toByte(float value) {
    return std::clamp(
        static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f)),
        0,
        255
    );
}

int rgbManhattanDistance(RGBColor const& a, RGBColor const& b) {
    return std::abs(toByte(a.r) - toByte(b.r)) +
        std::abs(toByte(a.g) - toByte(b.g)) +
        std::abs(toByte(a.b) - toByte(b.b));
}

std::string formatRGB255(RGBColor const& c) {
    return "(" + std::to_string(toByte(c.r)) + ", " +
        std::to_string(toByte(c.g)) + ", " +
        std::to_string(toByte(c.b)) + ")";
}

std::string formatHSV(HSVColor const& h) {
    auto fmtFloat = [](float v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.4f", v);
        return std::string(buf);
    };
    return "(h=" + fmtFloat(h.h) +
        ", s=" + fmtFloat(h.s) + (h.absoluteSaturation ? "+" : "*") +
        ", v=" + fmtFloat(h.v) + (h.absoluteBrightness ? "+" : "*") + ")";
}

bool isValidGDModifier(HSVColor const& m) {
    if (!isFiniteHSV(m)) {
        return false;
    }
    if (m.h < -180.0f || m.h > 180.0f) {
        return false;
    }
    if (m.absoluteSaturation) {
        if (m.s < -1.0f || m.s > 1.0f) {
            return false;
        }
    } else {
        if (m.s < 0.0f || m.s > 2.0f) {
            return false;
        }
    }
    if (m.absoluteBrightness) {
        if (m.v < -1.0f || m.v > 1.0f) {
            return false;
        }
    } else {
        if (m.v < 0.0f || m.v > 2.0f) {
            return false;
        }
    }
    return true;
}

bool checkChannelExistsReadOnly(
    GJEffectManager* effectManager,
    int colorID,
    bool* outFoundInDict = nullptr,
    bool* outFoundInActions = nullptr,
    std::size_t* outDictCount = nullptr,
    std::size_t* outActionsCount = nullptr
) {
    if (!effectManager || colorID <= 0) {
        return false;
    }

    // Check channel existence without calling GJEffectManager::colorExists(int)
    // (unresolved on iOS arm64 in Geode 6.1.0 / GD 2.2091) and without creating
    // missing channels. Check m_colorActionDict keys first (handles static
    // channels whose ColorAction::m_colorID may still be 0), using allKeys() +
    // typeinfo_cast to avoid CCAssert on key type mismatch.
    bool foundInDict = false;
    std::size_t dictCount = 0;
    if (auto* dict = effectManager->m_colorActionDict) {
        dictCount = dict->count();
        if (auto* keys = dict->allKeys()) {
            unsigned int const keyCount = keys->count();
            for (unsigned int index = 0; index < keyCount; ++index) {
                auto* keyObj = keys->objectAtIndex(index);
                if (auto* intKey = geode::cast::typeinfo_cast<cocos2d::CCInteger*>(keyObj)) {
                    if (intKey->getValue() == colorID) {
                        foundInDict = true;
                        break;
                    }
                } else if (auto* strKey = geode::cast::typeinfo_cast<cocos2d::CCString*>(keyObj)) {
                    int parsed = 0;
                    if (parseStrictInt(strKey->getCString(), parsed) && parsed == colorID) {
                        foundInDict = true;
                        break;
                    }
                }
            }
        }
    }

    bool foundInActions = false;
    std::size_t actionsCount = 0;
    if (!foundInDict) {
        if (auto* colorActions = effectManager->getAllColorActions()) {
            actionsCount = colorActions->count();
            unsigned int const count = colorActions->count();
            for (unsigned int index = 0; index < count; ++index) {
                auto* action = static_cast<ColorAction*>(colorActions->objectAtIndex(index));
                if (action && action->m_colorID == colorID) {
                    foundInActions = true;
                    break;
                }
            }
        }
    }

    if (outFoundInDict) *outFoundInDict = foundInDict;
    if (outFoundInActions) *outFoundInActions = foundInActions;
    if (outDictCount) *outDictCount = dictCount;
    if (outActionsCount) *outActionsCount = actionsCount;
    return foundInDict || foundInActions;
}

bool detectChannel985TriggerConflict(
    std::span<GameObject const* const> levelObjects,
    std::string& outDetail
) {
    constexpr int kID = ColorSimplifierManager::kMasterChannelID;
    for (auto const* object : levelObjects) {
        if (!object) {
            continue;
        }
        if (object->m_objectID == ObjectID::GradientTrigger) {
            auto const& gradient = static_cast<GradientTriggerObject const&>(*object);
            if (gradient.m_upBottomLeftID == kID ||
                gradient.m_downBottomRightID == kID ||
                gradient.m_leftTopLeftID == kID ||
                gradient.m_rightTopRightID == kID) {
                outDetail = "Gradient trigger references master channel 985.";
                return true;
            }
        }
        if (object->m_classType != GameObjectClassType::Effect) {
            continue;
        }
        auto const& effect = static_cast<EffectGameObject const&>(*object);
        if ((object->m_isColorTrigger || object->m_objectID == ObjectID::ColorTrigger) &&
            effect.m_targetColor == kID) {
            outDetail = "Color trigger targets master channel 985.";
            return true;
        }
        if (object->m_objectID == ObjectID::PulseTrigger &&
            effect.m_pulseTargetType == 0 &&
            (effect.m_targetGroupID == kID || effect.m_targetColor == kID)) {
            outDetail = "Pulse trigger targets master channel 985.";
            return true;
        }
    }
    return false;
}

WhiteCompensationResult makeWhiteCompensation(
    ColorSlotSnapshot const& slot,
    RGBColor const& sourceRGB
) {
    HSVColor originalHSV{
        slot.hsv.hue,
        slot.hsv.saturation,
        slot.hsv.value,
        slot.hsv.absoluteSaturation,
        slot.hsv.absoluteBrightness
    };
    return ColorSimplifierManager::computeWhiteBasedCompensation(
        slot.usesHSV,
        originalHSV,
        sourceRGB
    );
}

// Pure reference models used ONLY by unit tests to verify white-based inverse
// compensation without fabricating Geode GameObject instances.
// Production planning/execution ALWAYS verifies against GameToolbox::transformColor.
RGBColor softwareTransformAdditive(RGBColor const& baseRGB, HSVColor const& mod) {
    HSVColor hsv = ColorSimplifierManager::rgbToHSV(baseRGB);
    hsv.h = ColorSimplifierManager::normalizeHue(hsv.h + mod.h);
    hsv.s = std::clamp(
        mod.absoluteSaturation ? (hsv.s + mod.s) : (hsv.s * mod.s),
        0.0f,
        1.0f
    );
    hsv.v = std::clamp(
        mod.absoluteBrightness ? (hsv.v + mod.v) : (hsv.v * mod.v),
        0.0f,
        1.0f
    );
    return ColorSimplifierManager::hsvToRGB(hsv);
}

RGBColor softwareTransformOverride(RGBColor const& baseRGB, HSVColor const& mod) {
    HSVColor hsv = ColorSimplifierManager::rgbToHSV(baseRGB);
    hsv.h = ColorSimplifierManager::normalizeHue(hsv.h + mod.h);
    hsv.s = std::clamp(
        mod.absoluteSaturation ? mod.s : (hsv.s * mod.s),
        0.0f,
        1.0f
    );
    hsv.v = std::clamp(
        mod.absoluteBrightness ? mod.v : (hsv.v * mod.v),
        0.0f,
        1.0f
    );
    return ColorSimplifierManager::hsvToRGB(hsv);
}

RGBColor softwareTransformRelativeOnly(RGBColor const& baseRGB, HSVColor const& mod) {
    HSVColor hsv = ColorSimplifierManager::rgbToHSV(baseRGB);
    hsv.h = ColorSimplifierManager::normalizeHue(hsv.h + mod.h);
    hsv.s = std::clamp(hsv.s * mod.s, 0.0f, 1.0f);
    hsv.v = std::clamp(hsv.v * mod.v, 0.0f, 1.0f);
    return ColorSimplifierManager::hsvToRGB(hsv);
}

// Simulates an integer-quantized GD transform with ±1 truncation drift to test
// deterministic local refinement around analytical candidates.
RGBColor softwareTransformTruncated(RGBColor const& baseRGB, HSVColor const& mod) {
    RGBColor r = softwareTransformAdditive(baseRGB, mod);
    return {
        std::floor(std::clamp(r.r, 0.0f, 1.0f) * 255.0f) / 255.0f,
        std::floor(std::clamp(r.g, 0.0f, 1.0f) * 255.0f) / 255.0f,
        std::floor(std::clamp(r.b, 0.0f, 1.0f) * 255.0f) / 255.0f
    };
}
} // namespace

float ColorSimplifierManager::normalizeHue(float hue) {
    while (hue < -180.f) hue += 360.f;
    while (hue > 180.f) hue -= 360.f;
    return hue;
}

HSVColor ColorSimplifierManager::rgbToHSV(RGBColor const& rgb) {
    HSVColor hsv;
    float r = std::clamp(rgb.r, 0.0f, 1.0f);
    float g = std::clamp(rgb.g, 0.0f, 1.0f);
    float b = std::clamp(rgb.b, 0.0f, 1.0f);

    float maxVal = std::max({r, g, b});
    float minVal = std::min({r, g, b});
    float delta = maxVal - minVal;

    hsv.v = maxVal;

    if (delta < 0.00001f) {
        hsv.h = 0.0f;
        hsv.s = 0.0f;
    } else {
        hsv.s = maxVal > 0.0f ? (delta / maxVal) : 0.0f;

        if (std::abs(maxVal - r) < 0.00001f) {
            hsv.h = 60.0f * std::fmod(((g - b) / delta), 6.0f);
        } else if (std::abs(maxVal - g) < 0.00001f) {
            hsv.h = 60.0f * (((b - r) / delta) + 2.0f);
        } else {
            hsv.h = 60.0f * (((r - g) / delta) + 4.0f);
        }
    }

    hsv.h = normalizeHue(hsv.h);
    return hsv;
}

RGBColor ColorSimplifierManager::hsvToRGB(HSVColor const& hsv) {
    float h = std::fmod(hsv.h, 360.0f);
    if (h < 0.0f) h += 360.f;
    float s = std::clamp(hsv.s, 0.0f, 1.0f);
    float v = std::clamp(hsv.v, 0.0f, 1.0f);
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    RGBColor rgb{};
    if (h < 60.0f) {
        rgb = {c, x, 0.0f};
    } else if (h < 120.0f) {
        rgb = {x, c, 0.0f};
    } else if (h < 180.0f) {
        rgb = {0.0f, c, x};
    } else if (h < 240.0f) {
        rgb = {0.0f, x, c};
    } else if (h < 300.0f) {
        rgb = {x, 0.0f, c};
    } else {
        rgb = {c, 0.0f, x};
    }
    return {
        rgb.r + m,
        rgb.g + m,
        rgb.b + m
    };
}

RGBColor ColorSimplifierManager::applyGDHSV(RGBColor const& baseRGB, HSVColor const& modifier) {
    cocos2d::ccColor3B baseColor{
        static_cast<GLubyte>(toByte(baseRGB.r)),
        static_cast<GLubyte>(toByte(baseRGB.g)),
        static_cast<GLubyte>(toByte(baseRGB.b))
    };
    cocos2d::ccHSVValue gdHSV{
        modifier.h,
        modifier.s,
        modifier.v,
        modifier.absoluteSaturation,
        modifier.absoluteBrightness
    };
    auto result = GameToolbox::transformColor(baseColor, gdHSV);
    return {
        result.r / 255.0f,
        result.g / 255.0f,
        result.b / 255.0f
    };
}

bool ColorSimplifierManager::sameRenderedRGB(RGBColor const& a, RGBColor const& b) {
    if (!isFiniteRGB(a) || !isFiniteRGB(b)) {
        return false;
    }
    return toByte(a.r) == toByte(b.r) &&
        toByte(a.g) == toByte(b.g) &&
        toByte(a.b) == toByte(b.b);
}

bool ColorSimplifierManager::isMasterChannel985(int colorID) {
    return colorID == kMasterChannelID;
}

WhiteCompensationResult ColorSimplifierManager::computeWhiteBasedCompensation(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceChannelRGB,
    ColorTransformFn transformFn
) {
    WhiteCompensationResult outcome;
    if (!transformFn || !isFiniteRGB(sourceChannelRGB)) {
        outcome.failureReason = "Invalid transform function or non-finite source channel RGB.";
        return outcome;
    }

    HSVColor originalHSV{0.0f, 1.0f, 1.0f, false, false};
    if (slotUsesHSV) {
        if (!isFiniteHSV(slotHSV)) {
            outcome.failureReason = "Object slot contains non-finite HSV modifier values.";
            return outcome;
        }
        originalHSV = slotHSV;
    }

    // Step 1: Compute the object's ACTUAL original rendered RGB.
    // After this line, sourceChannelRGB is NEVER used as a compensation base.
    RGBColor const originalRendered = transformFn(sourceChannelRGB, originalHSV);
    if (!isFiniteRGB(originalRendered)) {
        outcome.failureReason = "Original rendered RGB evaluation produced non-finite values.";
        return outcome;
    }
    int const tr = toByte(originalRendered.r);
    int const tg = toByte(originalRendered.g);
    int const tb = toByte(originalRendered.b);
    RGBColor const targetRGB{tr / 255.0f, tg / 255.0f, tb / 255.0f};
    outcome.originalRenderedRGB = targetRGB;

    int bestDist = std::numeric_limits<int>::max();
    HSVColor bestCandidate{};
    RGBColor bestResult{};
    bool hasBest = false;

    auto tryCandidate = [&](HSVColor candidate, bool usesHSV) -> std::optional<SlotModifier> {
        if (!isFiniteHSV(candidate)) {
            return std::nullopt;
        }
        candidate.h = normalizeHue(candidate.h);
        if (!isValidGDModifier(candidate)) {
            return std::nullopt;
        }
        RGBColor const rendered = transformFn(kMasterBaseRGB, candidate);
        if (!isFiniteRGB(rendered)) {
            return std::nullopt;
        }
        int const dist = rgbManhattanDistance(rendered, targetRGB);
        if (dist < bestDist) {
            bestDist = dist;
            bestCandidate = candidate;
            bestResult = rendered;
            hasBest = true;
        }
        if (sameRenderedRGB(rendered, targetRGB)) {
            outcome.modifier = SlotModifier{candidate, usesHSV};
            outcome.attemptedHSV = candidate;
            outcome.resultingRenderedRGB = rendered;
            return outcome.modifier;
        }
        return std::nullopt;
    };

    // Fast path 1: pure white (255, 255, 255) needs no HSV adjustment on channel 985.
    if (tr == 255 && tg == 255 && tb == 255) {
        if (tryCandidate({0.0f, 1.0f, 1.0f, false, false}, false)) {
            return outcome;
        }
    }

    // Fast path 2: pure black (0, 0, 0).
    if (tr == 0 && tg == 0 && tb == 0) {
        if (tryCandidate({0.0f, 1.0f, 0.0f, false, false}, true) ||
            tryCandidate({0.0f, 0.0f, -1.0f, true, true}, true) ||
            tryCandidate({0.0f, 0.0f, 0.0f, true, true}, true) ||
            tryCandidate({0.0f, 0.0f, 0.0f, false, false}, true)) {
            return outcome;
        }
    }

    HSVColor const targetHSV = rgbToHSV(targetRGB);
    float const tH = normalizeHue(targetHSV.h);
    float const tS = std::clamp(targetHSV.s, 0.0f, 1.0f);
    float const tV = std::clamp(targetHSV.v, 0.0f, 1.0f);

    // Fast path 3: achromatic grays (R == G == B).
    if (tr == tg && tg == tb) {
        if (tryCandidate({0.0f, 0.0f, tV - 1.0f, true, true}, true) ||
            tryCandidate({0.0f, 1.0f, tV, false, false}, true) ||
            tryCandidate({0.0f, 0.0f, tV, false, false}, true) ||
            tryCandidate({0.0f, 0.0f, tV, true, true}, true) ||
            tryCandidate({0.0f, 0.0f, tV, true, false}, true)) {
            return outcome;
        }
    }

    // Analytical candidates from WHITE (H=0, S=0, V=1) across all GD transform modes.
    HSVColor const analyticalModes[] = {
        {tH, tS, tV - 1.0f, true, true},   // GD '+' / '+' (additive sat, additive bright)
        {tH, tS, tV, true, false},         // GD '+' / '*' (additive sat, relative bright)
        {tH, tS, tV, true, true},          // Override sat / override bright
        {tH, tS, tV - 1.0f, false, true},  // Relative sat / additive bright
        {tH, tS, tV, false, false},        // Relative sat / relative bright
        {tH, 1.0f, tV, false, false},      // Identity sat / relative bright
        {tH == 180.0f ? -180.0f : tH, tS, tV - 1.0f, true, true}
    };

    for (auto const& cand : analyticalModes) {
        if (tryCandidate(cand, true)) {
            return outcome;
        }
    }

    // Bounded deterministic local refinement around the closest valid candidate
    // to absorb ±1..2 rounding/truncation differences in GameToolbox::transformColor.
    if (hasBest) {
        HSVColor const base = bestCandidate;
        static constexpr float kHueOffsets[] = {0.0f, -0.5f, 0.5f, -1.0f, 1.0f};
        static constexpr float kUnitOffsets[] = {
            0.0f,
            1.0f / 255.0f,
            -1.0f / 255.0f,
            2.0f / 255.0f,
            -2.0f / 255.0f
        };
        for (float dh : kHueOffsets) {
            for (float ds : kUnitOffsets) {
                for (float dv : kUnitOffsets) {
                    if (dh == 0.0f && ds == 0.0f && dv == 0.0f) {
                        continue;
                    }
                    HSVColor refined{
                        normalizeHue(base.h + dh),
                        std::clamp(base.s + ds, base.absoluteSaturation ? -1.0f : 0.0f, base.absoluteSaturation ? 1.0f : 2.0f),
                        std::clamp(base.v + dv, base.absoluteBrightness ? -1.0f : 0.0f, base.absoluteBrightness ? 1.0f : 2.0f),
                        base.absoluteSaturation,
                        base.absoluteBrightness
                    };
                    if (tryCandidate(refined, true)) {
                        return outcome;
                    }
                }
            }
        }
    }

    if (hasBest) {
        outcome.attemptedHSV = bestCandidate;
        outcome.resultingRenderedRGB = bestResult;
        outcome.failureReason =
            "Exact rendered RGB match from WHITE (255, 255, 255) failed: target=" +
            formatRGB255(targetRGB) + ", got=" + formatRGB255(bestResult) +
            " with " + formatHSV(bestCandidate) + ".";
    } else {
        outcome.failureReason =
            "No valid GD HSV modifier could transform WHITE (255, 255, 255) into " +
            formatRGB255(targetRGB) + ".";
    }
    return outcome;
}

WhiteCompensationResult ColorSimplifierManager::computeWhiteBasedCompensation(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceChannelRGB
) {
    return computeWhiteBasedCompensation(
        slotUsesHSV,
        slotHSV,
        sourceChannelRGB,
        &ColorSimplifierManager::applyGDHSV
    );
}

std::optional<SlotModifier> ColorSimplifierManager::computeWhiteBasedModifier(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceChannelRGB,
    ColorTransformFn transformFn
) {
    return computeWhiteBasedCompensation(slotUsesHSV, slotHSV, sourceChannelRGB, transformFn).modifier;
}

std::optional<SlotModifier> ColorSimplifierManager::computeWhiteBasedModifier(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceChannelRGB
) {
    return computeWhiteBasedModifier(
        slotUsesHSV,
        slotHSV,
        sourceChannelRGB,
        &ColorSimplifierManager::applyGDHSV
    );
}

MasterChannel985Status ColorSimplifierManager::evaluateMasterChannel985(
    Channel985Snapshot const& snapshot
) {
    MasterChannel985Status status;
    status.exists = snapshot.exists;
    status.hasTriggerConflict = snapshot.hasTriggerConflict;
    status.r = snapshot.r;
    status.g = snapshot.g;
    status.b = snapshot.b;
    status.opacity = snapshot.fromOpacity;
    status.blending = snapshot.blending;
    status.copyID = snapshot.copyID;
    status.playerColor = snapshot.playerColor;

    if (snapshot.hasTriggerConflict) {
        status.valid = false;
        status.isConflict = true;
        status.conflictReason = !snapshot.triggerConflictDetail.empty()
            ? snapshot.triggerConflictDetail
            : "A level trigger targets dedicated master channel 985.";
        status.statusMessage =
            "Master channel 985 conflict: " + status.conflictReason +
            " Refusing to overwrite existing level behavior.";
        return status;
    }

    if (!snapshot.exists) {
        status.valid = true;
        status.needsInitialization = true;
        status.isPureWhite = true;
        status.r = 255;
        status.g = 255;
        status.b = 255;
        status.opacity = 1.0f;
        status.blending = false;
        status.copyID = 0;
        status.playerColor = 0;
        status.statusMessage =
            "Master channel 985 is uninitialized and will be initialized to pure white (255, 255, 255).";
        return status;
    }

    bool const baseWhite = snapshot.r == 255 && snapshot.g == 255 && snapshot.b == 255;
    bool const activeWhite = snapshot.activeR == 255 && snapshot.activeG == 255 && snapshot.activeB == 255;
    bool const fullOpacity = snapshot.fromOpacity >= 0.999f && snapshot.toOpacity >= 0.999f;
    status.isPureWhite = baseWhite && activeWhite;

    std::vector<std::string> conflicts;
    if (!baseWhite || !activeWhite) {
        conflicts.push_back(
            "color is (" + std::to_string(snapshot.r) + "," +
            std::to_string(snapshot.g) + "," + std::to_string(snapshot.b) +
            ") / active (" + std::to_string(snapshot.activeR) + "," +
            std::to_string(snapshot.activeG) + "," + std::to_string(snapshot.activeB) +
            ") instead of pure white (255,255,255)"
        );
    }
    if (!fullOpacity) {
        conflicts.push_back("opacity is less than 1.0");
    }
    if (snapshot.blending) {
        conflicts.push_back("blending is enabled");
    }
    if (snapshot.copyID != 0) {
        conflicts.push_back("copies channel " + std::to_string(snapshot.copyID));
    }
    if (snapshot.playerColor == 1 || snapshot.playerColor == 2) {
        conflicts.push_back("uses player color " + std::to_string(snapshot.playerColor));
    }

    if (!conflicts.empty()) {
        status.valid = false;
        status.isConflict = true;
        std::string joined;
        for (std::size_t i = 0; i < conflicts.size(); ++i) {
            if (i > 0) joined += "; ";
            joined += conflicts[i];
        }
        status.conflictReason = "Existing channel 985 is incompatible: " + joined + ".";
        status.statusMessage =
            "Master channel 985 conflict: " + status.conflictReason +
            " Refusing to overwrite existing channel definition.";
        return status;
    }

    status.valid = true;
    status.needsInitialization = false;
    status.statusMessage = "Master channel 985 is ready (pure white 255, 255, 255, opacity 1.0, normal blending).";
    return status;
}

MasterChannel985Status ColorSimplifierManager::inspectMasterChannel985(
    std::span<GameObject const* const> levelObjects,
    LevelEditorLayer* editorLayer
) {
    Channel985Snapshot snapshot;
    if (!editorLayer || !editorLayer->m_effectManager) {
        MasterChannel985Status status;
        status.valid = false;
        status.isConflict = true;
        status.conflictReason = "Editor layer or GJEffectManager is unavailable.";
        status.statusMessage = status.conflictReason;
        return status;
    }

    snapshot.hasTriggerConflict = detectChannel985TriggerConflict(
        levelObjects,
        snapshot.triggerConflictDetail
    );

    auto* effectManager = editorLayer->m_effectManager;
    // Read-only existence check: NEVER creates channel 985 during preview.
    snapshot.exists = checkChannelExistsReadOnly(effectManager, kMasterChannelID);
    if (snapshot.exists) {
        if (auto* action = effectManager->getColorAction(kMasterChannelID)) {
            auto const activeCol = effectManager->activeColorForIndex(kMasterChannelID);
            snapshot.r = action->m_fromColor.r;
            snapshot.g = action->m_fromColor.g;
            snapshot.b = action->m_fromColor.b;
            snapshot.activeR = activeCol.r;
            snapshot.activeG = activeCol.g;
            snapshot.activeB = activeCol.b;
            snapshot.fromOpacity = action->m_fromOpacity;
            snapshot.toOpacity = action->m_toOpacity;
            snapshot.blending = action->m_blending;
            snapshot.copyID = action->m_copyID;
            snapshot.playerColor = action->m_playerColor;
            // Also require m_toColor to be pure white if it differs from m_fromColor.
            if (action->m_toColor.r != 255 ||
                action->m_toColor.g != 255 ||
                action->m_toColor.b != 255) {
                snapshot.r = action->m_toColor.r;
                snapshot.g = action->m_toColor.g;
                snapshot.b = action->m_toColor.b;
            }
        } else {
            snapshot.exists = false;
        }
    }

    return evaluateMasterChannel985(snapshot);
}

std::string ColorSimplifierManager::serializeChannel985Entry() {
    // GD kS38 color channel record format for dedicated white master channel 985:
    // 1=fromR, 2=fromG, 3=fromB, 11=toR, 12=toG, 13=toB, 4=playerColor(-1=none),
    // 6=channelID(985), 7=opacity(1), 15=blending(0), 18=copyOpacity(0), 8=1
    return "1_255_2_255_3_255_11_255_12_255_13_255_4_-1_6_" +
        std::to_string(kMasterChannelID) + "_7_1_15_1_18_0_8_1";
}

bool ColorSimplifierManager::parseChannel985Entry(
    std::string const& entry,
    Channel985Snapshot& outSnapshot
) {
    outSnapshot = Channel985Snapshot{};
    std::unordered_map<int, std::string> kv;
    std::vector<std::string> tokens;
    std::size_t start = 0;
    while (start <= entry.size()) {
        std::size_t const pos = entry.find('_', start);
        if (pos == std::string::npos) {
            tokens.push_back(entry.substr(start));
            break;
        }
        tokens.push_back(entry.substr(start, pos - start));
        start = pos + 1;
    }
    if (tokens.size() < 2 || (tokens.size() % 2) != 0) {
        return false;
    }
    for (std::size_t i = 0; i + 1 < tokens.size(); i += 2) {
        int key = 0;
        if (!parseStrictInt(tokens[i].c_str(), key)) {
            return false;
        }
        kv[key] = tokens[i + 1];
    }
    auto readInt = [&](int key, int fallback) -> int {
        auto it = kv.find(key);
        int parsed = fallback;
        if (it != kv.end() && parseStrictInt(it->second.c_str(), parsed)) {
            return parsed;
        }
        return fallback;
    };
    auto readFloat = [&](int key, float fallback) -> float {
        auto it = kv.find(key);
        if (it == kv.end() || it->second.empty()) {
            return fallback;
        }
        char* end = nullptr;
        float const v = std::strtof(it->second.c_str(), &end);
        return (end != it->second.c_str() && *end == '\0' && std::isfinite(v)) ? v : fallback;
    };
    if (readInt(6, 0) != kMasterChannelID) {
        return false;
    }
    int const r = std::clamp(readInt(1, 255), 0, 255);
    int const g = std::clamp(readInt(2, 255), 0, 255);
    int const b = std::clamp(readInt(3, 255), 0, 255);
    int const toR = std::clamp(readInt(11, r), 0, 255);
    int const toG = std::clamp(readInt(12, g), 0, 255);
    int const toB = std::clamp(readInt(13, b), 0, 255);
    int const playerRaw = readInt(4, -1);
    outSnapshot.exists = true;
    outSnapshot.r = static_cast<std::uint8_t>(r);
    outSnapshot.g = static_cast<std::uint8_t>(g);
    outSnapshot.b = static_cast<std::uint8_t>(b);
    outSnapshot.activeR = static_cast<std::uint8_t>(toR);
    outSnapshot.activeG = static_cast<std::uint8_t>(toG);
    outSnapshot.activeB = static_cast<std::uint8_t>(toB);
    outSnapshot.fromOpacity = readFloat(7, 1.0f);
    outSnapshot.toOpacity = outSnapshot.fromOpacity;
    outSnapshot.blending = readInt(5, 0) != 0;
    outSnapshot.copyID = readInt(9, 0);
    outSnapshot.playerColor = (playerRaw == 1 || playerRaw == 2) ? playerRaw : 0;
    return true;
}

std::string ColorSimplifierManager::serializeHSVString(HSVColor const& hsv) {
    char buf[128];
    std::snprintf(
        buf,
        sizeof(buf),
        "%.6fa%.6fa%.6fa%da%d",
        hsv.h,
        hsv.s,
        hsv.v,
        hsv.absoluteSaturation ? 1 : 0,
        hsv.absoluteBrightness ? 1 : 0
    );
    return std::string(buf);
}

bool ColorSimplifierManager::parseHSVString(std::string const& text, HSVColor& outHSV) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t const pos = text.find('a', start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    if (parts.size() != 5) {
        return false;
    }
    auto parseF = [](std::string const& s, float& dst) -> bool {
        if (s.empty()) return false;
        char* end = nullptr;
        float const v = std::strtof(s.c_str(), &end);
        if (end == s.c_str() || *end != '\0' || !std::isfinite(v)) return false;
        dst = v;
        return true;
    };
    int absS = 0;
    int absV = 0;
    HSVColor parsed;
    if (!parseF(parts[0], parsed.h) ||
        !parseF(parts[1], parsed.s) ||
        !parseF(parts[2], parsed.v) ||
        !parseStrictInt(parts[3].c_str(), absS) ||
        !parseStrictInt(parts[4].c_str(), absV)) {
        return false;
    }
    parsed.absoluteSaturation = (absS != 0);
    parsed.absoluteBrightness = (absV != 0);
    outHSV = parsed;
    return true;
}

std::vector<SkipReasonSummary> ColorSimplifierManager::groupSkipDiagnostics(
    std::span<SkippedObjectDiagnostic const> entries
) {
    std::unordered_map<std::string, std::size_t> indexByKey;
    std::vector<SkipReasonSummary> grouped;
    for (auto const& entry : entries) {
        std::string key = entry.failedCondition;
        key.push_back('\x1f');
        key += entry.reason;
        auto it = indexByKey.find(key);
        if (it == indexByKey.end()) {
            indexByKey.emplace(std::move(key), grouped.size());
            grouped.push_back({
                entry.reason,
                entry.failedCondition,
                1,
                entry.theoreticallySupportable,
                entry.objectID,
                entry.primaryColorID,
                entry.secondaryColorID
            });
        } else {
            ++grouped[it->second].count;
            grouped[it->second].theoreticallySupportable =
                grouped[it->second].theoreticallySupportable || entry.theoreticallySupportable;
        }
    }
    std::sort(
        grouped.begin(),
        grouped.end(),
        [](SkipReasonSummary const& a, SkipReasonSummary const& b) {
            if (a.count != b.count) {
                return a.count > b.count;
            }
            return a.reason < b.reason;
        }
    );
    return grouped;
}

ColorSimplificationPlan ColorSimplifierManager::planPureSlots(
    std::span<PureSlotEvaluation const> evaluations,
    MasterChannel985Status const& masterStatus,
    ColorTransformFn transformFn
) {
    ColorSimplificationPlan plan;
    plan.masterChannelID = kMasterChannelID;
    plan.masterBaseRGB = kMasterBaseRGB;
    plan.masterStatus = masterStatus;

    if (!masterStatus.valid) {
        plan.valid = false;
        plan.summaryMessage = !masterStatus.statusMessage.empty()
            ? masterStatus.statusMessage
            : "Master channel 985 conflict detected.";
        return plan;
    }
    if (!transformFn) {
        plan.valid = false;
        plan.summaryMessage = "Color transformation function is unavailable.";
        return plan;
    }

    auto evaluateSlot = [&](
        PureSlotEvaluation const& eval,
        bool present,
        int colorID,
        bool usesHSV,
        HSVColor const& hsv,
        std::optional<RGBColor> const& sourceRGB,
        std::size_t& supportedCounter,
        char const* slotLabel,
        bool& objectConverted,
        bool& objectSkippedSlot
    ) {
        if (!present) {
            return;
        }
        // If already on channel 985, it already uses the dedicated white master.
        if (colorID == kMasterChannelID) {
            return;
        }
        if (colorID <= 0 || !sourceRGB) {
            ++plan.skippedSlotCount;
            objectSkippedSlot = true;
            std::string const reason = std::string(slotLabel) + " channel " +
                std::to_string(colorID) + " could not be resolved.";
            if (plan.skipReasons.size() < 8) {
                plan.skipReasons.push_back(reason);
            }
            plan.skippedObjects.push_back({
                eval.objectID,
                eval.objectType,
                eval.primaryColorID,
                eval.secondaryColorID,
                slotLabel,
                usesHSV ? std::optional<HSVColor>(hsv) : std::nullopt,
                std::nullopt,
                std::nullopt,
                std::nullopt,
                colorID <= 0 ? "unsupported-behavior" : "implementation-limitation",
                reason,
                colorID <= 0 ? "invalidChannelID(<=0)" : "resolveChannelRGB==nullopt",
                colorID > 0
            });
            return;
        }

        auto comp = computeWhiteBasedCompensation(
            usesHSV,
            hsv,
            *sourceRGB,
            transformFn
        );
        if (comp.modifier.has_value()) {
            ++supportedCounter;
            objectConverted = true;
        } else {
            ++plan.skippedSlotCount;
            ++plan.exactRGBVerificationFailures;
            objectSkippedSlot = true;
            std::string const reason = !comp.failureReason.empty()
                ? (std::string(slotLabel) + " channel " + std::to_string(colorID) + ": " + comp.failureReason)
                : (std::string(slotLabel) + " channel " + std::to_string(colorID) + " could not match exact rendered RGB from WHITE.");
            if (plan.skipReasons.size() < 8) {
                plan.skipReasons.push_back(reason);
            }
            plan.skippedObjects.push_back({
                eval.objectID,
                eval.objectType,
                eval.primaryColorID,
                eval.secondaryColorID,
                slotLabel,
                usesHSV ? std::optional<HSVColor>(hsv) : std::nullopt,
                comp.originalRenderedRGB,
                comp.attemptedHSV,
                comp.resultingRenderedRGB,
                "implementation-limitation",
                reason,
                "computeWhiteBasedCompensation==nullopt",
                true
            });
        }
    };

    for (auto const& eval : evaluations) {
        if (!eval.isSafeObject || eval.isTrigger) {
            ++plan.unsupportedObjectCount;
            ++plan.skippedObjectCount;
            std::string const reason = !eval.unsafeReason.empty()
                ? eval.unsafeReason
                : (eval.isTrigger ? "Selected object is a trigger." : "Object failed safe static inspection.");
            std::string const condition = !eval.failedCondition.empty()
                ? eval.failedCondition
                : (eval.isTrigger ? "m_isTrigger" : "isSafeStaticObject");
            std::string const slotLabel =
                (eval.hasPrimary && eval.hasSecondary) ? "primary+secondary" :
                eval.hasPrimary ? "primary" :
                eval.hasSecondary ? "secondary" : "object";
            bool const supportable = eval.theoreticallySupportable || isReasonTheoreticallySupportable(reason);
            plan.skippedObjects.push_back({
                eval.objectID,
                eval.objectType,
                eval.primaryColorID,
                eval.secondaryColorID,
                slotLabel,
                eval.primaryUsesHSV ? std::optional<HSVColor>(eval.primaryHSV) : std::nullopt,
                std::nullopt,
                std::nullopt,
                std::nullopt,
                supportable ? "implementation-limitation" : "unsupported-behavior",
                reason,
                condition,
                supportable
            });
            continue;
        }
        bool objectConverted = false;
        bool objectSkippedSlot = false;
        evaluateSlot(
            eval,
            eval.hasPrimary,
            eval.primaryColorID,
            eval.primaryUsesHSV,
            eval.primaryHSV,
            eval.primarySourceRGB,
            plan.supportedPrimaryCount,
            "Primary",
            objectConverted,
            objectSkippedSlot
        );
        evaluateSlot(
            eval,
            eval.hasSecondary,
            eval.secondaryColorID,
            eval.secondaryUsesHSV,
            eval.secondaryHSV,
            eval.secondarySourceRGB,
            plan.supportedSecondaryCount,
            "Secondary",
            objectConverted,
            objectSkippedSlot
        );
        if (objectConverted) {
            ++plan.convertedObjectCount;
        } else if (objectSkippedSlot) {
            ++plan.skippedObjectCount;
        }
    }

    plan.groupedSkipReasons = groupSkipDiagnostics(plan.skippedObjects);
    plan.unsupportedCount = plan.unsupportedObjectCount + plan.skippedSlotCount;
    std::size_t const totalSlots =
        plan.supportedPrimaryCount + plan.supportedSecondaryCount;

    auto appendTopReasons = [&](std::string& message) {
        if (plan.groupedSkipReasons.empty()) {
            return;
        }
        message += "\nTop skip reasons:";
        std::size_t const shown = std::min<std::size_t>(3, plan.groupedSkipReasons.size());
        for (std::size_t i = 0; i < shown; ++i) {
            auto const& g = plan.groupedSkipReasons[i];
            message += "\n- (" + std::to_string(g.count) + ") " + g.reason;
        }
    };

    if (totalSlots == 0) {
        plan.valid = false;
        plan.summaryMessage =
            "Master Channel: 985 (WHITE 255,255,255)\n"
            "No safely convertible color slots were found.\n"
            "Objects converted: 0\n"
            "Objects skipped: " + std::to_string(plan.skippedObjectCount) +
            "\nUnsupported objects skipped: " + std::to_string(plan.unsupportedObjectCount) +
            "\nExact RGB verification failures: " + std::to_string(plan.exactRGBVerificationFailures);
        appendTopReasons(plan.summaryMessage);
        return plan;
    }

    plan.valid = true;
    plan.summaryMessage =
        "Master Channel: 985 (WHITE 255,255,255)" +
        std::string(masterStatus.needsInitialization ? " [will initialize]" : " [ready]") +
        "\nObjects to convert: " + std::to_string(plan.convertedObjectCount) +
        "\nObjects skipped: " + std::to_string(plan.skippedObjectCount) +
        "\nPrimary slots to convert: " + std::to_string(plan.supportedPrimaryCount) +
        "\nSecondary slots to convert: " + std::to_string(plan.supportedSecondaryCount) +
        "\nExact RGB verification failures: " + std::to_string(plan.exactRGBVerificationFailures);
    appendTopReasons(plan.summaryMessage);
    plan.summaryMessage +=
        "\n\nEach converted slot is recomputed from pure white (255,255,255) "
        "and verified for exact 8-bit RGB equivalence.";
    return plan;
}

bool ColorSimplifierManager::executeSlotTransaction(
    std::span<ColorSlotRef const> snapshotTargets,
    std::span<ColorSlotMutation const> mutations
) {
    if (mutations.empty()) {
        return false;
    }

    struct SlotBackup {
        ColorSlotRef target{};
        int colorID = 0;
        float opacity = 1.0f;
        float h = 0.0f;
        float s = 1.0f;
        float v = 1.0f;
        bool absSat = false;
        bool absVal = false;
        bool usesHSV = false;
        bool ownerUsesHSV = false;
    };

    std::vector<SlotBackup> backups;
    backups.reserve(snapshotTargets.size());
    for (auto const& target : snapshotTargets) {
        if (!target.colorID || !target.opacity ||
            !target.h || !target.s || !target.v ||
            !target.absSat || !target.absVal || !target.usesHSV) {
            continue;
        }
        backups.push_back({
            target,
            *target.colorID,
            *target.opacity,
            *target.h,
            *target.s,
            *target.v,
            *target.absSat,
            *target.absVal,
            *target.usesHSV,
            target.ownerUsesHSV ? *target.ownerUsesHSV : false
        });
    }

    try {
        for (auto const& mutation : mutations) {
            auto const& t = mutation.target;
            if (!t.colorID || !t.h || !t.s || !t.v ||
                !t.absSat || !t.absVal || !t.usesHSV) {
                throw std::runtime_error("Invalid pending color conversion.");
            }
            *t.colorID = mutation.newColorID;
            *t.h = mutation.newHSV.h;
            *t.s = mutation.newHSV.s;
            *t.v = mutation.newHSV.v;
            *t.absSat = mutation.newHSV.absoluteSaturation;
            *t.absVal = mutation.newHSV.absoluteBrightness;
            *t.usesHSV = mutation.newUsesHSV;
            if (t.ownerUsesHSV) {
                *t.ownerUsesHSV = mutation.newUsesHSV;
            }
        }
        return true;
    }
    catch (...) {
        // ROLLBACK: restore every snapshotted property.
        for (auto const& backup : backups) {
            *backup.target.colorID = backup.colorID;
            *backup.target.opacity = backup.opacity;
            *backup.target.h = backup.h;
            *backup.target.s = backup.s;
            *backup.target.v = backup.v;
            *backup.target.absSat = backup.absSat;
            *backup.target.absVal = backup.absVal;
            *backup.target.usesHSV = backup.usesHSV;
            if (backup.target.ownerUsesHSV) {
                *backup.target.ownerUsesHSV = backup.ownerUsesHSV;
            }
        }
        return false;
    }
}

std::optional<RGBColor> ColorSimplifierManager::resolveChannelRGB(int colorID, LevelEditorLayer* editorLayer) {
    if (colorID <= 0 || !editorLayer) {
        return std::nullopt;
    }
    auto* effectManager = editorLayer->m_effectManager;
    if (!effectManager) {
        return std::nullopt;
    }

    bool foundInDict = false;
    bool foundInActions = false;
    std::size_t dictCount = 0;
    std::size_t actionsCount = 0;
    if (!checkChannelExistsReadOnly(
            effectManager,
            colorID,
            &foundInDict,
            &foundInActions,
            &dictCount,
            &actionsCount
        )) {
        // Untouched default channels: 1004 (Obj) is white, 1010 is black.
        if (colorID == 1004) {
            return RGBColor{1.0f, 1.0f, 1.0f};
        }
        if (colorID == 1010) {
            return RGBColor{0.0f, 0.0f, 0.0f};
        }
        geode::log::warn(
            "resolveChannelRGB failed for channel {} (dictCount={}, actionsCount={}, foundInDict={}, foundInActions={}).",
            colorID,
            dictCount,
            actionsCount,
            foundInDict,
            foundInActions
        );
        return std::nullopt;
    }

    auto const col = effectManager->activeColorForIndex(colorID);
    return RGBColor{col.r / 255.0f, col.g / 255.0f, col.b / 255.0f};
}

ColorSimplificationPlan ColorSimplifierManager::planSimplification(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects,
    LevelEditorLayer* editorLayer
) {
    ColorSimplificationPlan plan;
    plan.masterChannelID = kMasterChannelID;
    plan.masterBaseRGB = kMasterBaseRGB;
    if (!editorLayer) {
        plan.valid = false;
        plan.summaryMessage = "Editor layer is unavailable.";
        return plan;
    }

    auto report = inspectObjectColors(selectedObjects, levelObjects);
    if (!report.readable || report.invalidReferences != 0) {
        plan.valid = false;
        plan.summaryMessage = "Could not safely inspect the selected objects.";
        return plan;
    }

    MasterChannel985Status const masterStatus = inspectMasterChannel985(levelObjects, editorLayer);
    if (!masterStatus.valid) {
        plan.valid = false;
        plan.masterStatus = masterStatus;
        plan.summaryMessage = masterStatus.statusMessage;
        geode::log::warn("{}", plan.summaryMessage);
        return plan;
    }

    std::unordered_map<int, std::optional<RGBColor>> rgbCache;
    auto cachedResolve = [&](int id) -> std::optional<RGBColor> {
        auto it = rgbCache.find(id);
        if (it != rgbCache.end()) {
            return it->second;
        }
        auto resolved = resolveChannelRGB(id, editorLayer);
        rgbCache.emplace(id, resolved);
        return resolved;
    };

    std::vector<PureSlotEvaluation> evaluations;
    evaluations.reserve(report.objects.size());
    for (auto const& inspection : report.objects) {
        PureSlotEvaluation eval;
        eval.objectID = inspection.objectID;
        eval.objectType = inspection.objectType;
        eval.primaryColorID = inspection.primary.present ? inspection.primary.effectiveColorID : 0;
        eval.secondaryColorID = inspection.secondary.present ? inspection.secondary.effectiveColorID : 0;
        eval.isSafeObject = isSafeStaticObject(inspection) && inspection.object != nullptr;
        eval.isTrigger = inspection.object && inspection.object->m_isTrigger;
        eval.hasPrimary = inspection.primary.present;
        eval.hasSecondary = inspection.secondary.present;

        if (!eval.isSafeObject || eval.isTrigger) {
            eval.unsafeReason = buildUnsafeReason(inspection, eval.isTrigger);
            eval.failedCondition = buildFailedCondition(inspection, eval.isTrigger);
            eval.theoreticallySupportable = isReasonTheoreticallySupportable(eval.unsafeReason);
        } else {
            eval.hasPrimary = false;
            eval.hasSecondary = false;
            if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
                inspection.primary.present &&
                inspection.object->m_baseColor) {
                eval.hasPrimary = true;
                eval.primaryColorID = inspection.primary.effectiveColorID;
                eval.primaryUsesHSV = inspection.primary.usesHSV || inspection.baseUsesHSV;
                eval.primaryHSV = {
                    inspection.primary.hsv.hue,
                    inspection.primary.hsv.saturation,
                    inspection.primary.hsv.value,
                    inspection.primary.hsv.absoluteSaturation,
                    inspection.primary.hsv.absoluteBrightness
                };
                if (eval.primaryColorID != kMasterChannelID) {
                    eval.primarySourceRGB = cachedResolve(eval.primaryColorID);
                }
            }
            if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
                inspection.secondary.present &&
                inspection.object->m_detailColor) {
                eval.hasSecondary = true;
                eval.secondaryColorID = inspection.secondary.effectiveColorID;
                eval.secondaryUsesHSV = inspection.secondary.usesHSV || inspection.detailUsesHSV;
                eval.secondaryHSV = {
                    inspection.secondary.hsv.hue,
                    inspection.secondary.hsv.saturation,
                    inspection.secondary.hsv.value,
                    inspection.secondary.hsv.absoluteSaturation,
                    inspection.secondary.hsv.absoluteBrightness
                };
                if (eval.secondaryColorID != kMasterChannelID) {
                    eval.secondarySourceRGB = cachedResolve(eval.secondaryColorID);
                }
            }
        }
        evaluations.push_back(std::move(eval));
    }

    plan = planPureSlots(
        evaluations,
        masterStatus,
        &ColorSimplifierManager::applyGDHSV
    );

    geode::log::info(
        "ColorSimplifier plan: master=985 (WHITE 255,255,255), convertedObjects={}, skippedObjects={}, primary={}, secondary={}, unsupportedObjects={}, skippedSlots={}, exactRGBFailures={}.",
        plan.convertedObjectCount,
        plan.skippedObjectCount,
        plan.supportedPrimaryCount,
        plan.supportedSecondaryCount,
        plan.unsupportedObjectCount,
        plan.skippedSlotCount,
        plan.exactRGBVerificationFailures
    );
    for (auto const& g : plan.groupedSkipReasons) {
        geode::log::info(
            "  Skip group: count={}, condition={}, supportable={}, sampleObjID={}, sampleP={}, sampleS={}, reason={}",
            g.count,
            g.failedCondition,
            g.theoreticallySupportable ? "yes" : "no",
            g.sampleObjectID,
            g.samplePrimaryID,
            g.sampleSecondaryID,
            g.reason
        );
    }
    std::size_t const maxDetailed = std::min<std::size_t>(256, plan.skippedObjects.size());
    for (std::size_t i = 0; i < maxDetailed; ++i) {
        auto const& s = plan.skippedObjects[i];
        geode::log::info(
            "  Skipped[{}]: objID={}, type={}, primary={}, secondary={}, slot={}, origHSV={}, origRGB={}, calcHSV={}, category={}, condition={}, supportable={}, reason={}",
            i,
            s.objectID,
            s.objectType,
            s.primaryColorID,
            s.secondaryColorID,
            s.inspectedSlot,
            s.originalHSV ? formatHSV(*s.originalHSV) : "n/a",
            s.originalRenderedRGB ? formatRGB255(*s.originalRenderedRGB) : "n/a",
            s.calculatedHSV ? formatHSV(*s.calculatedHSV) : "n/a",
            s.rejectionCategory,
            s.failedCondition,
            s.theoreticallySupportable ? "yes" : "no",
            s.reason
        );
    }
    if (plan.skippedObjects.size() > maxDetailed) {
        geode::log::info(
            "  ... truncated {} additional skipped-object log entries.",
            plan.skippedObjects.size() - maxDetailed
        );
    }

    return plan;
}

struct PendingConversion {
    GameObject* object = nullptr;
    GJSpriteColor* slot = nullptr;
    bool isPrimary = false;
    HSVColor preservedHSV{};
    bool usesHSV = true;
    RGBColor expectedRenderedRGB{};
};

bool ColorSimplifierManager::executeSimplification(
    EditorUI* editorUI,
    LevelEditorLayer* editorLayer,
    std::span<GameObject*> selectedObjects,
    std::span<GameObject const* const> levelObjects,
    int masterChannelID
) {
    // Strictly enforce dedicated master channel 985 — never fall back to another channel.
    if (!editorUI ||
        !editorLayer ||
        editorUI->m_editorLayer != editorLayer ||
        !isMasterChannel985(masterChannelID)) {
        return false;
    }

    auto* effectManager = editorLayer->m_effectManager;
    if (!effectManager) {
        return false;
    }

    MasterChannel985Status const masterStatus = inspectMasterChannel985(levelObjects, editorLayer);
    if (!masterStatus.valid) {
        geode::log::warn("Execution aborted: {}", masterStatus.statusMessage);
        return false;
    }

    std::vector<GameObject const*> constSelectedObjects;
    constSelectedObjects.reserve(selectedObjects.size());
    for (GameObject* object : selectedObjects) {
        if (!object) {
            return false;
        }
        constSelectedObjects.push_back(object);
    }

    auto report = inspectObjectColors(
        std::span<GameObject const* const>(
            constSelectedObjects.data(),
            constSelectedObjects.size()
        ),
        levelObjects
    );
    if (!report.readable ||
        report.invalidReferences != 0 ||
        report.objects.size() != selectedObjects.size()) {
        return false;
    }

    std::vector<PendingConversion> pendingConversions;
    std::vector<ColorSlotRef> snapshotTargets;
    pendingConversions.reserve(selectedObjects.size() * 2);
    snapshotTargets.reserve(selectedObjects.size() * 2);

    auto makeSlotRef = [](GJSpriteColor* color, bool* ownerUsesHSV) -> ColorSlotRef {
        return {
            &color->m_colorID,
            &color->m_opacity,
            &color->m_hsv.h,
            &color->m_hsv.s,
            &color->m_hsv.v,
            &color->m_hsv.absoluteSaturation,
            &color->m_hsv.absoluteBrightness,
            &color->m_usesHSV,
            ownerUsesHSV
        };
    };

    auto buildConversion = [&](ColorSlotSnapshot const& snapshot, bool ownerUsesHSV) -> std::optional<WhiteCompensationResult> {
        if (!snapshot.present ||
            snapshot.effectiveColorID == kMasterChannelID ||
            snapshot.effectiveColorID <= 0) {
            return std::nullopt;
        }
        auto sourceRGB = resolveChannelRGB(snapshot.effectiveColorID, editorLayer);
        if (!sourceRGB) {
            return std::nullopt;
        }
        ColorSlotSnapshot effective = snapshot;
        effective.usesHSV = snapshot.usesHSV || ownerUsesHSV;
        auto comp = makeWhiteCompensation(effective, *sourceRGB);
        if (!comp.modifier.has_value() || !comp.originalRenderedRGB.has_value()) {
            return std::nullopt;
        }
        return comp;
    };

    // PREFLIGHT: no object and no color channel is modified in this section.
    for (std::size_t i = 0; i < selectedObjects.size(); ++i) {
        GameObject* object = selectedObjects[i];
        auto const& inspection = report.objects[i];
        if (inspection.object != object) {
            return false;
        }
        if (!isSafeStaticObject(inspection) || object->m_isTrigger) {
            continue;
        }
        if (object->m_baseColor) {
            snapshotTargets.push_back(makeSlotRef(object->m_baseColor, &object->m_baseUsesHSV));
        }
        if (object->m_detailColor) {
            snapshotTargets.push_back(makeSlotRef(object->m_detailColor, &object->m_detailUsesHSV));
        }
        if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
            object->m_baseColor) {
            if (auto comp = buildConversion(inspection.primary, inspection.baseUsesHSV)) {
                pendingConversions.push_back({
                    object,
                    object->m_baseColor,
                    true,
                    comp->modifier->hsv,
                    comp->modifier->usesHSV,
                    *comp->originalRenderedRGB
                });
            }
        }
        if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
            object->m_detailColor) {
            if (auto comp = buildConversion(inspection.secondary, inspection.detailUsesHSV)) {
                pendingConversions.push_back({
                    object,
                    object->m_detailColor,
                    false,
                    comp->modifier->hsv,
                    comp->modifier->usesHSV,
                    *comp->originalRenderedRGB
                });
            }
        }
    }

    if (pendingConversions.empty()) {
        return false;
    }

    // Backup & initialize dedicated white master channel 985 (ColorAction +
    // m_colorActionDict registration + ColorActionSprite runtime cache).
    struct Action985Backup {
        ColorAction* action = nullptr;
        int colorID = 0;
        cocos2d::ccColor3B fromColor{255, 255, 255};
        cocos2d::ccColor3B toColor{255, 255, 255};
        float fromOpacity = 1.0f;
        float toOpacity = 1.0f;
        float currentOpacity = 1.0f;
        bool blending = false;
        int playerColor = 0;
        int copyID = 0;
    };
    struct Sprite985Backup {
        ColorActionSprite* sprite = nullptr;
        cocos2d::ccColor3B color{255, 255, 255};
    };

    Action985Backup backup985;
    Sprite985Backup spriteBackup985;
    bool modifiedAction985 = false;
    bool modifiedSprite985 = false;
    auto restoreAction985 = [&]() {
        if (modifiedAction985 && backup985.action) {
            backup985.action->m_colorID = backup985.colorID;
            backup985.action->m_fromColor = backup985.fromColor;
            backup985.action->m_toColor = backup985.toColor;
            backup985.action->m_fromOpacity = backup985.fromOpacity;
            backup985.action->m_toOpacity = backup985.toOpacity;
            backup985.action->m_currentOpacity = backup985.currentOpacity;
            backup985.action->m_blending = backup985.blending;
            backup985.action->m_playerColor = backup985.playerColor;
            backup985.action->m_copyID = backup985.copyID;
        }
        if (modifiedSprite985 && spriteBackup985.sprite) {
            spriteBackup985.sprite->m_color = spriteBackup985.color;
        }
    };

    if (masterStatus.needsInitialization) {
        auto* action985 = effectManager->getColorAction(kMasterChannelID);
        if (!action985) {
            geode::log::error("Could not initialize master channel 985: getColorAction(985) returned null.");
            return false;
        }
        backup985 = {
            action985,
            action985->m_colorID,
            action985->m_fromColor,
            action985->m_toColor,
            action985->m_fromOpacity,
            action985->m_toOpacity,
            action985->m_currentOpacity,
            action985->m_blending,
            action985->m_playerColor,
            action985->m_copyID
        };
        modifiedAction985 = true;
        action985->m_colorID = kMasterChannelID;
        action985->m_fromColor = {255, 255, 255};
        action985->m_toColor = {255, 255, 255};
        action985->m_fromOpacity = 1.0f;
        action985->m_toOpacity = 1.0f;
        action985->m_currentOpacity = 1.0f;
        action985->m_blending = false;
        action985->m_playerColor = 0;
        action985->m_copyID = 0;

        // Guarantee registration in m_colorActionDict for level kS38 serialization.
        if (!checkChannelExistsReadOnly(effectManager, kMasterChannelID)) {
            effectManager->setColorAction(action985, kMasterChannelID);
        }

        // Sync ColorActionSprite runtime cache so activeColorForIndex(985) reflects #FFFFFF immediately.
        if (auto* sprite985 = effectManager->getColorSprite(kMasterChannelID)) {
            spriteBackup985 = {sprite985, sprite985->m_color};
            modifiedSprite985 = true;
            sprite985->m_color = {255, 255, 255};
        }

        bool const registeredInDict = checkChannelExistsReadOnly(effectManager, kMasterChannelID);
        auto const verifyActive = effectManager->activeColorForIndex(kMasterChannelID);
        if (!registeredInDict ||
            action985->m_colorID != kMasterChannelID ||
            action985->m_fromColor.r != 255 || action985->m_fromColor.g != 255 || action985->m_fromColor.b != 255 ||
            action985->m_toColor.r != 255 || action985->m_toColor.g != 255 || action985->m_toColor.b != 255 ||
            verifyActive.r != 255 || verifyActive.g != 255 || verifyActive.b != 255) {
            restoreAction985();
            geode::log::error(
                "Master channel 985 pure-white verification failed after initialization (registered={}, active=({},{},{})).",
                registeredInDict,
                verifyActive.r,
                verifyActive.g,
                verifyActive.b
            );
            return false;
        }
    }

    // Snapshot original slot + ownerUsesHSV values before committing so post-commit
    // verification failure can roll back completely.
    struct FullSlotBackup {
        GJSpriteColor* slot = nullptr;
        bool* ownerUsesHSV = nullptr;
        int colorID = 0;
        float opacity = 1.0f;
        float h = 0.0f;
        float s = 1.0f;
        float v = 1.0f;
        bool absSat = false;
        bool absVal = false;
        bool usesHSV = false;
        bool ownerUsesHSVVal = false;
    };
    std::vector<FullSlotBackup> fullBackups;
    fullBackups.reserve(pendingConversions.size());
    std::vector<ColorSlotMutation> mutations;
    mutations.reserve(pendingConversions.size());

    for (auto const& conversion : pendingConversions) {
        if (!conversion.object || !conversion.slot) {
            restoreAction985();
            return false;
        }
        auto* s = conversion.slot;
        bool* ownerFlag = conversion.isPrimary
            ? &conversion.object->m_baseUsesHSV
            : &conversion.object->m_detailUsesHSV;
        fullBackups.push_back({
            s,
            ownerFlag,
            s->m_colorID,
            s->m_opacity,
            s->m_hsv.h,
            s->m_hsv.s,
            s->m_hsv.v,
            s->m_hsv.absoluteSaturation,
            s->m_hsv.absoluteBrightness,
            s->m_usesHSV,
            *ownerFlag
        });
        mutations.push_back({
            makeSlotRef(s, ownerFlag),
            kMasterChannelID,
            conversion.preservedHSV,
            conversion.usesHSV
        });
    }

    if (!executeSlotTransaction(snapshotTargets, mutations)) {
        restoreAction985();
        return false;
    }

    // POST-COMMIT VERIFICATION: confirm channel 985 is registered & active white,
    // AND every converted object slot actually references channel 985 (m_colorID
    // and getColorMode), has synchronized m_usesHSV/ownerUsesHSV flags, and
    // reproduces exact original 8-bit RGB via GameToolbox::transformColor from #FFFFFF.
    bool const ch985Registered = checkChannelExistsReadOnly(effectManager, kMasterChannelID);
    auto const ch985Active = effectManager->activeColorForIndex(kMasterChannelID);
    bool postCommitOk = ch985Registered &&
        ch985Active.r == 255 && ch985Active.g == 255 && ch985Active.b == 255;

    auto rollbackAll = [&]() {
        for (auto const& b : fullBackups) {
            b.slot->m_colorID = b.colorID;
            b.slot->m_opacity = b.opacity;
            b.slot->m_hsv.h = b.h;
            b.slot->m_hsv.s = b.s;
            b.slot->m_hsv.v = b.v;
            b.slot->m_hsv.absoluteSaturation = b.absSat;
            b.slot->m_hsv.absoluteBrightness = b.absVal;
            b.slot->m_usesHSV = b.usesHSV;
            if (b.ownerUsesHSV) {
                *b.ownerUsesHSV = b.ownerUsesHSVVal;
            }
        }
        restoreAction985();
    };

    if (!postCommitOk) {
        geode::log::error(
            "Post-commit master channel 985 verification failed (registered={}, active=({},{},{})). Rolling back.",
            ch985Registered,
            ch985Active.r,
            ch985Active.g,
            ch985Active.b
        );
        rollbackAll();
        return false;
    }

    for (auto const& conversion : pendingConversions) {
        auto* s = conversion.slot;
        bool const ownerUsesHSV = conversion.isPrimary
            ? conversion.object->m_baseUsesHSV
            : conversion.object->m_detailUsesHSV;
        HSVColor appliedHSV{
            s->m_usesHSV ? s->m_hsv.h : 0.0f,
            s->m_usesHSV ? s->m_hsv.s : 1.0f,
            s->m_usesHSV ? s->m_hsv.v : 1.0f,
            s->m_usesHSV ? s->m_hsv.absoluteSaturation : false,
            s->m_usesHSV ? s->m_hsv.absoluteBrightness : false
        };
        RGBColor const afterRGB = applyGDHSV(kMasterBaseRGB, appliedHSV);
        if (s->m_colorID != kMasterChannelID ||
            s->getColorMode() != kMasterChannelID ||
            s->m_usesHSV != conversion.usesHSV ||
            ownerUsesHSV != conversion.usesHSV ||
            !sameRenderedRGB(afterRGB, conversion.expectedRenderedRGB)) {
            geode::log::error(
                "Post-commit verification failed for {} slot on objID={}: m_colorID={}, getColorMode={}, usesHSV={}, ownerUsesHSV={}, expected={}, got={}. Rolling back.",
                conversion.isPrimary ? "primary" : "secondary",
                conversion.object->m_objectID,
                s->m_colorID,
                s->getColorMode(),
                s->m_usesHSV,
                ownerUsesHSV,
                formatRGB255(conversion.expectedRenderedRGB),
                formatRGB255(afterRGB)
            );
            rollbackAll();
            return false;
        }
    }

    geode::log::info(
        "Committed {} slot conversion(s) to verified white master channel 985 (registered={}, active=255,255,255).",
        pendingConversions.size(),
        ch985Registered
    );
    return true;
}

// Unit Tests Implementation
bool ColorSimplifierManager::runAllUnitTests() {
    return testHueWrapping() &&
        testAchromaticHandling() &&
        testRGBToHSVConversion() &&
        testWhiteBasedPrimaryColors() &&
        testWhiteBasedAchromaticColors() &&
        testWhiteBasedMultipleColorsInOneBuild() &&
        testWhiteBasedPrimaryAndSecondarySlots() &&
        testWhiteBasedWithExistingObjectHSV() &&
        testWhiteBasedBrightnessAndSaturationExtremes() &&
        testNonReproducibleColorsSkipped() &&
        testMasterChannel985ValidationAndConflict() &&
        testChannel985SerializationAndLevelCopy() &&
        testActualObjectSlotAssignmentAndHSVSync() &&
        testDynamicAndTriggerDependentRejected() &&
        testCopyToNewLevelWithoutSourceChannels() &&
        testLargeSelectionDiagnosticsGrouping() &&
        testTransactionSuccessAndRollback() &&
        testTransactionRollback();
}

bool ColorSimplifierManager::testHueWrapping() {
    float h1 = normalizeHue(400.f);
    float h2 = normalizeHue(-200.f);
    float h3 = normalizeHue(540.f);
    float h4 = normalizeHue(-540.f);
    return std::abs(h1 - 40.f) < 0.001f &&
        std::abs(h2 - 160.f) < 0.001f &&
        std::abs(std::abs(h3) - 180.f) < 0.001f &&
        std::abs(std::abs(h4) - 180.f) < 0.001f;
}

bool ColorSimplifierManager::testAchromaticHandling() {
    RGBColor grey{0.5f, 0.5f, 0.5f};
    RGBColor black{0.0f, 0.0f, 0.0f};
    RGBColor white{1.0f, 1.0f, 1.0f};
    HSVColor hg = rgbToHSV(grey);
    HSVColor hb = rgbToHSV(black);
    HSVColor hw = rgbToHSV(white);
    return std::abs(hg.s) < 0.001f && std::abs(hg.v - 0.5f) < 0.001f &&
        std::abs(hb.s) < 0.001f && std::abs(hb.v) < 0.001f &&
        std::abs(hw.s) < 0.001f && std::abs(hw.v - 1.0f) < 0.001f;
}

bool ColorSimplifierManager::testRGBToHSVConversion() {
    RGBColor const samples[] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 0.0f},
        {0.25f, 0.60f, 0.90f},
        {0.80f, 0.35f, 0.55f}
    };
    for (auto const& sample : samples) {
        HSVColor hsv = rgbToHSV(sample);
        RGBColor back = hsvToRGB(hsv);
        if (!sameRenderedRGB(sample, back)) {
            return false;
        }
    }
    return true;
}

bool ColorSimplifierManager::testWhiteBasedPrimaryColors() {
    RGBColor const primaries[] = {
        {1.0f, 0.0f, 0.0f}, // Red
        {0.0f, 1.0f, 0.0f}, // Green
        {0.0f, 0.0f, 1.0f}, // Blue
        {1.0f, 1.0f, 0.0f}  // Yellow
    };
    ColorTransformFn const models[] = {
        &softwareTransformAdditive,
        &softwareTransformOverride,
        &softwareTransformTruncated
    };
    for (auto fn : models) {
        for (auto const& color : primaries) {
            auto comp = computeWhiteBasedCompensation(false, {}, color, fn);
            if (!comp.modifier || !comp.modifier->usesHSV) {
                return false;
            }
            RGBColor const fromWhite = fn(kMasterBaseRGB, comp.modifier->hsv);
            RGBColor const expected = fn(color, {0.0f, 1.0f, 1.0f, false, false});
            if (!sameRenderedRGB(fromWhite, expected)) {
                return false;
            }
        }
    }
    return true;
}

bool ColorSimplifierManager::testWhiteBasedAchromaticColors() {
    RGBColor const grays[] = {
        {1.0f, 1.0f, 1.0f},          // Pure white
        {0.0f, 0.0f, 0.0f},          // Pure black
        {64.0f / 255.0f, 64.0f / 255.0f, 64.0f / 255.0f},
        {128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f},
        {200.0f / 255.0f, 200.0f / 255.0f, 200.0f / 255.0f}
    };
    for (auto const& c : grays) {
        auto comp = computeWhiteBasedCompensation(false, {}, c, &softwareTransformAdditive);
        if (!comp.modifier) {
            return false;
        }
        RGBColor const rendered = comp.modifier->usesHSV
            ? softwareTransformAdditive(kMasterBaseRGB, comp.modifier->hsv)
            : kMasterBaseRGB;
        if (!sameRenderedRGB(rendered, c)) {
            return false;
        }
    }
    // Pure white must keep usesHSV == false (identity on channel 985).
    auto whiteComp = computeWhiteBasedCompensation(false, {}, {1.0f, 1.0f, 1.0f}, &softwareTransformAdditive);
    return whiteComp.modifier.has_value() && !whiteComp.modifier->usesHSV;
}

bool ColorSimplifierManager::testWhiteBasedMultipleColorsInOneBuild() {
    RGBColor const palette[] = {
        {1.0f, 0.0f, 0.0f},             // Red
        {0.0f, 1.0f, 0.0f},             // Green
        {0.0f, 0.0f, 1.0f},             // Blue
        {1.0f, 1.0f, 0.0f},             // Yellow
        {0.0f, 1.0f, 1.0f},             // Cyan
        {1.0f, 0.0f, 1.0f},             // Magenta
        {1.0f, 0.5f, 0.0f},             // Orange
        {0.5f, 0.5f, 0.5f},             // Gray
        {0.0f, 0.0f, 0.0f},             // Black
        {1.0f, 1.0f, 1.0f}              // White
    };
    std::vector<PureSlotEvaluation> evals;
    for (std::size_t i = 0; i < std::size(palette); ++i) {
        PureSlotEvaluation e;
        e.isSafeObject = true;
        e.objectID = static_cast<int>(i + 1);
        e.hasPrimary = true;
        e.primaryColorID = static_cast<int>(i + 1);
        e.primarySourceRGB = palette[i];
        evals.push_back(std::move(e));
    }
    MasterChannel985Status status = evaluateMasterChannel985({false, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    auto plan = planPureSlots(evals, status, &softwareTransformAdditive);
    return plan.valid &&
        plan.masterChannelID == 985 &&
        sameRenderedRGB(plan.masterBaseRGB, kMasterBaseRGB) &&
        plan.convertedObjectCount == std::size(palette) &&
        plan.supportedPrimaryCount == std::size(palette) &&
        plan.skippedObjectCount == 0 &&
        plan.exactRGBVerificationFailures == 0;
}

bool ColorSimplifierManager::testWhiteBasedPrimaryAndSecondarySlots() {
    RGBColor const primarySource{1.0f, 0.1f, 0.15f};
    RGBColor const secondarySource{0.1f, 0.85f, 0.9f};
    auto pComp = computeWhiteBasedCompensation(false, {}, primarySource, &softwareTransformAdditive);
    auto sComp = computeWhiteBasedCompensation(false, {}, secondarySource, &softwareTransformAdditive);
    if (!pComp.modifier || !sComp.modifier) {
        return false;
    }
    RGBColor const pAfter = softwareTransformAdditive(kMasterBaseRGB, pComp.modifier->hsv);
    RGBColor const sAfter = softwareTransformAdditive(kMasterBaseRGB, sComp.modifier->hsv);
    // Primary and secondary must stay distinct and match their own originals.
    return !sameRenderedRGB(pAfter, sAfter) &&
        sameRenderedRGB(pAfter, primarySource) &&
        sameRenderedRGB(sAfter, secondarySource);
}

bool ColorSimplifierManager::testWhiteBasedWithExistingObjectHSV() {
    RGBColor const sourceChannel{0.9f, 0.25f, 0.2f};
    HSVColor const existingHSV{115.0f, -0.25f, -0.15f, true, true};
    RGBColor const expectedRendered = softwareTransformAdditive(sourceChannel, existingHSV);
    auto comp = computeWhiteBasedCompensation(true, existingHSV, sourceChannel, &softwareTransformAdditive);
    if (!comp.modifier || !comp.modifier->usesHSV) {
        return false;
    }
    RGBColor const actualFromWhite = softwareTransformAdditive(kMasterBaseRGB, comp.modifier->hsv);
    return sameRenderedRGB(actualFromWhite, expectedRendered);
}

bool ColorSimplifierManager::testWhiteBasedBrightnessAndSaturationExtremes() {
    int const levels[] = {0, 1, 17, 64, 127, 128, 191, 254, 255};
    for (int r : levels) {
        for (int g : levels) {
            for (int b : {0, 1, 127, 254, 255}) {
                RGBColor const target{r / 255.0f, g / 255.0f, b / 255.0f};
                auto comp = computeWhiteBasedCompensation(false, {}, target, &softwareTransformAdditive);
                if (!comp.modifier) {
                    return false;
                }
                RGBColor const rendered = comp.modifier->usesHSV
                    ? softwareTransformAdditive(kMasterBaseRGB, comp.modifier->hsv)
                    : kMasterBaseRGB;
                if (!sameRenderedRGB(rendered, target)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool ColorSimplifierManager::testNonReproducibleColorsSkipped() {
    // Under relative-only semantics, WHITE (S=0) can never gain saturation to become red.
    auto redRelOnly = computeWhiteBasedCompensation(
        false,
        {},
        {1.0f, 0.0f, 0.0f},
        &softwareTransformRelativeOnly
    );
    // NaN source color must be rejected cleanly.
    auto nanSource = computeWhiteBasedCompensation(
        false,
        {},
        {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f},
        &softwareTransformAdditive
    );
    return !redRelOnly.modifier.has_value() &&
        redRelOnly.originalRenderedRGB.has_value() &&
        !redRelOnly.failureReason.empty() &&
        !nanSource.modifier.has_value() &&
        !nanSource.failureReason.empty();
}

bool ColorSimplifierManager::testMasterChannel985ValidationAndConflict() {
    if (!isMasterChannel985(985) || isMasterChannel985(1) || isMasterChannel985(984) || isMasterChannel985(1000)) {
        return false;
    }

    // 1. Uninitialized channel 985 with no triggers -> valid & needsInitialization.
    auto uninit = evaluateMasterChannel985({false, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    if (!uninit.valid || !uninit.needsInitialization || uninit.isConflict) {
        return false;
    }

    // 2. Existing pure white channel 985 -> valid & ready.
    auto ready = evaluateMasterChannel985({true, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    if (!ready.valid || ready.needsInitialization || ready.isConflict) {
        return false;
    }

    // 3. Existing non-white channel 985 -> explicit conflict.
    auto nonWhite = evaluateMasterChannel985({true, false, "", 255, 0, 0, 255, 0, 0, 1.f, 1.f, false, 0, 0});
    if (nonWhite.valid || !nonWhite.isConflict || nonWhite.conflictReason.empty()) {
        return false;
    }

    // 4. Existing blending channel 985 -> explicit conflict.
    auto blending = evaluateMasterChannel985({true, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, true, 0, 0});
    if (blending.valid || !blending.isConflict) {
        return false;
    }

    // 5. Existing copyID channel 985 -> explicit conflict.
    auto copying = evaluateMasterChannel985({true, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 3, 0});
    if (copying.valid || !copying.isConflict) {
        return false;
    }

    // 6. Existing player color channel 985 -> explicit conflict.
    auto player = evaluateMasterChannel985({true, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 1});
    if (player.valid || !player.isConflict) {
        return false;
    }

    // 7. Existing reduced opacity channel 985 -> explicit conflict.
    auto lowOpacity = evaluateMasterChannel985({true, false, "", 255, 255, 255, 255, 255, 255, 0.5f, 1.f, false, 0, 0});
    if (lowOpacity.valid || !lowOpacity.isConflict) {
        return false;
    }

    // 8. Trigger targeting channel 985 -> explicit conflict.
    auto triggerConflict = evaluateMasterChannel985({false, true, "Color trigger targets master channel 985.", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    return !triggerConflict.valid && triggerConflict.isConflict && triggerConflict.hasTriggerConflict;
}

bool ColorSimplifierManager::testCopyToNewLevelWithoutSourceChannels() {
    // Source level has 5 distinct custom channels (1..5).
    std::unordered_map<int, RGBColor> const sourceLevelChannels = {
        {1, {1.0f, 0.0f, 0.0f}},
        {2, {0.0f, 0.8f, 0.2f}},
        {3, {0.1f, 0.4f, 1.0f}},
        {4, {1.0f, 0.9f, 0.1f}},
        {5, {0.45f, 0.45f, 0.45f}}
    };

    struct CopiedSlot {
        int channelID;
        bool usesHSV;
        HSVColor hsv;
        RGBColor expectedOriginalRendered;
    };

    std::vector<CopiedSlot> simplifiedBuild;
    for (auto const& [chanID, rgb] : sourceLevelChannels) {
        HSVColor const origHSV{30.0f, -0.1f, -0.05f, true, true};
        RGBColor const origRendered = softwareTransformAdditive(rgb, origHSV);
        auto comp = computeWhiteBasedCompensation(true, origHSV, rgb, &softwareTransformAdditive);
        if (!comp.modifier) {
            return false;
        }
        simplifiedBuild.push_back({
            kMasterChannelID,
            comp.modifier->usesHSV,
            comp.modifier->hsv,
            origRendered
        });
    }

    // Destination level has NONE of source channels 1..5 — only default white channel 985!
    std::unordered_map<int, RGBColor> const destinationLevelChannels = {
        {985, {1.0f, 1.0f, 1.0f}}
    };
    for (auto const& slot : simplifiedBuild) {
        if (slot.channelID != 985) {
            return false;
        }
        auto it = destinationLevelChannels.find(slot.channelID);
        if (it == destinationLevelChannels.end()) {
            return false;
        }
        RGBColor const destRendered = slot.usesHSV
            ? softwareTransformAdditive(it->second, slot.hsv)
            : it->second;
        if (!sameRenderedRGB(destRendered, slot.expectedOriginalRendered)) {
            return false;
        }
    }
    return simplifiedBuild.size() == sourceLevelChannels.size();
}

bool ColorSimplifierManager::testLargeSelectionDiagnosticsGrouping() {
    std::vector<PureSlotEvaluation> evals;
    evals.reserve(220);
    for (int i = 0; i < 74; ++i) {
        PureSlotEvaluation e;
        e.isSafeObject = false;
        e.objectID = 211;
        e.objectType = 0;
        e.hasPrimary = true;
        e.primaryColorID = 1004;
        e.unsafeReason = "Level contains a legacy or area tint trigger with unresolved targeting.";
        e.failedCondition = "ColorClassification::TriggerDependent";
        e.theoreticallySupportable = true;
        evals.push_back(std::move(e));
    }
    for (int i = 0; i < 20; ++i) {
        PureSlotEvaluation e;
        e.isSafeObject = false;
        e.isTrigger = true;
        e.objectID = 899;
        e.objectType = 7;
        e.unsafeReason = "Selected object is a trigger.";
        e.failedCondition = "m_isTrigger";
        e.theoreticallySupportable = false;
        evals.push_back(std::move(e));
    }
    for (int i = 0; i < 126; ++i) {
        PureSlotEvaluation e;
        e.isSafeObject = true;
        e.objectID = 1;
        e.hasPrimary = true;
        e.primaryColorID = 2;
        e.primarySourceRGB = RGBColor{0.9f, 0.2f, 0.3f};
        evals.push_back(std::move(e));
    }

    MasterChannel985Status status = evaluateMasterChannel985({false, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    auto plan = planPureSlots(evals, status, &softwareTransformAdditive);
    return plan.valid &&
        plan.masterChannelID == 985 &&
        plan.convertedObjectCount == 126 &&
        plan.supportedPrimaryCount == 126 &&
        plan.skippedObjectCount == 94 &&
        plan.unsupportedObjectCount == 94 &&
        plan.skippedObjects.size() == 94 &&
        plan.groupedSkipReasons.size() == 2 &&
        plan.groupedSkipReasons[0].count == 74 &&
        plan.groupedSkipReasons[0].theoreticallySupportable &&
        plan.groupedSkipReasons[1].count == 20 &&
        !plan.groupedSkipReasons[1].theoreticallySupportable &&
        plan.summaryMessage.find("985") != std::string::npos &&
        plan.summaryMessage.find("(74)") != std::string::npos;
}

bool ColorSimplifierManager::testChannel985SerializationAndLevelCopy() {
    // 1. Serialize dedicated white master channel 985 in GD kS38 format and parse back.
    std::string const ks38Entry = serializeChannel985Entry();
    Channel985Snapshot parsed985;
    if (!parseChannel985Entry(ks38Entry, parsed985)) {
        return false;
    }
    MasterChannel985Status const parsedStatus = evaluateMasterChannel985(parsed985);
    if (!parsedStatus.valid || !parsedStatus.exists || parsedStatus.needsInitialization || !parsedStatus.isPureWhite) {
        return false;
    }

    // 2. Round-trip HSV strings for multiple distinct colors moved to channel 985
    //    into a fresh destination level with ZERO original source channels (1..4).
    RGBColor const originals[] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 0.0f}
    };
    struct SerializedSlot {
        int channelID;
        bool usesHSV;
        std::string hsvStr;
        RGBColor expectedRGB;
    };
    std::vector<SerializedSlot> copied;
    for (auto const& src : originals) {
        auto comp = computeWhiteBasedCompensation(false, {}, src, &softwareTransformAdditive);
        if (!comp.modifier || !comp.originalRenderedRGB) {
            return false;
        }
        copied.push_back({
            kMasterChannelID,
            comp.modifier->usesHSV,
            serializeHSVString(comp.modifier->hsv),
            *comp.originalRenderedRGB
        });
    }

    RGBColor const destBase{parsed985.r / 255.0f, parsed985.g / 255.0f, parsed985.b / 255.0f};
    for (auto const& slot : copied) {
        if (slot.channelID != 985) {
            return false;
        }
        HSVColor destHSV;
        if (!parseHSVString(slot.hsvStr, destHSV)) {
            return false;
        }
        RGBColor const rendered = slot.usesHSV
            ? softwareTransformAdditive(destBase, destHSV)
            : destBase;
        if (!sameRenderedRGB(rendered, slot.expectedRGB)) {
            return false;
        }
    }
    return copied.size() == std::size(originals);
}

bool ColorSimplifierManager::testActualObjectSlotAssignmentAndHSVSync() {
    struct MockSlot {
        int colorID = 3;
        int defaultColorID = 1004;
        float opacity = 0.8f;
        float h = 0.0f;
        float s = 1.0f;
        float v = 1.0f;
        bool absSat = false;
        bool absVal = false;
        bool usesHSV = false;
        bool ownerUsesHSV = false;
        int getColorMode() const { return colorID != 0 ? colorID : defaultColorID; }
        ColorSlotRef ref() {
            return {&colorID, &opacity, &h, &s, &v, &absSat, &absVal, &usesHSV, &ownerUsesHSV};
        }
    };

    MockSlot primary{3, 1004, 0.8f, 0.0f, 1.0f, 1.0f, false, false, false, false};
    MockSlot secondary{5, 1004, 1.0f, 10.0f, 0.9f, 0.9f, false, false, true, true};
    auto pComp = computeWhiteBasedCompensation(false, {}, {1.0f, 0.0f, 0.0f}, &softwareTransformAdditive);
    auto sComp = computeWhiteBasedCompensation(true, {10.0f, 0.9f, 0.9f, false, false}, {0.1f, 0.4f, 1.0f}, &softwareTransformAdditive);
    if (!pComp.modifier || !sComp.modifier) {
        return false;
    }

    ColorSlotRef targets[] = {primary.ref(), secondary.ref()};
    ColorSlotMutation mutations[] = {
        {primary.ref(), kMasterChannelID, pComp.modifier->hsv, pComp.modifier->usesHSV},
        {secondary.ref(), kMasterChannelID, sComp.modifier->hsv, sComp.modifier->usesHSV}
    };
    if (!executeSlotTransaction(targets, mutations)) {
        return false;
    }
    return primary.colorID == 985 &&
        primary.getColorMode() == 985 &&
        primary.usesHSV == pComp.modifier->usesHSV &&
        primary.ownerUsesHSV == pComp.modifier->usesHSV &&
        secondary.colorID == 985 &&
        secondary.getColorMode() == 985 &&
        secondary.usesHSV == sComp.modifier->usesHSV &&
        secondary.ownerUsesHSV == sComp.modifier->usesHSV &&
        sameRenderedRGB(softwareTransformAdditive(kMasterBaseRGB, {primary.h, primary.s, primary.v, primary.absSat, primary.absVal}), *pComp.originalRenderedRGB) &&
        sameRenderedRGB(softwareTransformAdditive(kMasterBaseRGB, {secondary.h, secondary.s, secondary.v, secondary.absSat, secondary.absVal}), *sComp.originalRenderedRGB);
}

bool ColorSimplifierManager::testDynamicAndTriggerDependentRejected() {
    PureSlotEvaluation evals[] = {
        {
            false, false, true, 1, false, {}, RGBColor{1.0f, 0.0f, 0.0f},
            false, 0, false, {}, std::nullopt,
            1, 0, "Color channel is targeted by a level trigger.", "ColorClassification::TriggerDependent", false
        },
        {
            false, true, true, 2, false, {}, RGBColor{0.0f, 1.0f, 0.0f},
            false, 0, false, {}, std::nullopt,
            899, 7, "Selected object is a trigger.", "m_isTrigger", false
        }
    };
    MasterChannel985Status status = evaluateMasterChannel985({false, false, "", 255, 255, 255, 255, 255, 255, 1.f, 1.f, false, 0, 0});
    auto plan = planPureSlots(evals, status, &softwareTransformAdditive);
    return !plan.valid &&
        plan.convertedObjectCount == 0 &&
        plan.skippedObjectCount == 2 &&
        plan.skippedObjects.size() == 2 &&
        plan.skippedObjects[0].rejectionCategory == "unsupported-behavior" &&
        plan.skippedObjects[1].rejectionCategory == "unsupported-behavior";
}

bool ColorSimplifierManager::testTransactionSuccessAndRollback() {
    struct FakeSlot {
        int colorID;
        float opacity;
        float h;
        float s;
        float v;
        bool absSat;
        bool absVal;
        bool usesHSV;
        bool ownerUsesHSV;
        ColorSlotRef ref() {
            return {&colorID, &opacity, &h, &s, &v, &absSat, &absVal, &usesHSV, &ownerUsesHSV};
        }
    };

    FakeSlot slot{4, 0.65f, 0.0f, 1.0f, 1.0f, false, false, false, false};
    ColorSlotRef targets[] = {slot.ref()};
    if (executeSlotTransaction(targets, {})) {
        return false;
    }
    ColorSlotMutation validMutations[] = {
        {slot.ref(), kMasterChannelID, {0.0f, 1.0f, 0.0f, true, true}, true}
    };
    bool const ok = executeSlotTransaction(targets, validMutations);
    return ok &&
        slot.colorID == 985 &&
        std::abs(slot.opacity - 0.65f) < 0.0001f &&
        std::abs(slot.h - 0.0f) < 0.0001f &&
        std::abs(slot.s - 1.0f) < 0.0001f &&
        std::abs(slot.v - 0.0f) < 0.0001f &&
        slot.absSat == true &&
        slot.absVal == true &&
        slot.usesHSV == true &&
        slot.ownerUsesHSV == true;
}

bool ColorSimplifierManager::testTransactionRollback() {
    struct FakeSlot {
        int colorID;
        float opacity;
        float h;
        float s;
        float v;
        bool absSat;
        bool absVal;
        bool usesHSV;
        bool ownerUsesHSV;
        ColorSlotRef ref() {
            return {&colorID, &opacity, &h, &s, &v, &absSat, &absVal, &usesHSV, &ownerUsesHSV};
        }
    };

    FakeSlot first{7, 0.75f, 12.5f, 0.6f, 0.8f, false, true, false, false};
    ColorSlotRef targets[] = {first.ref()};
    ColorSlotMutation failingMutations[] = {
        {first.ref(), kMasterChannelID, {-30.0f, 0.8f, -0.1f, true, true}, true},
        {{}, kMasterChannelID, {0.0f, 1.0f, 1.0f, false, false}, true}
    };

    bool const result = executeSlotTransaction(targets, failingMutations);
    return !result &&
        first.colorID == 7 &&
        std::abs(first.opacity - 0.75f) < 0.0001f &&
        std::abs(first.h - 12.5f) < 0.0001f &&
        std::abs(first.s - 0.6f) < 0.0001f &&
        std::abs(first.v - 0.8f) < 0.0001f &&
        first.absSat == false &&
        first.absVal == true &&
        first.usesHSV == false &&
        first.ownerUsesHSV == false;
}
