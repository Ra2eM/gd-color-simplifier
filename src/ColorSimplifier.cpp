#include "ColorSimplifier.hpp"
#include "ObjectColorInspector.hpp"

#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/GradientTriggerObject.hpp>
#include <Geode/binding/GJSpriteColor.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/GJEffectManager.hpp>
#include <Geode/binding/ColorAction.hpp>
#include <Geode/binding/GameToolbox.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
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
// Compare actual 8-bit channel colors, not floating-point approximations.
bool sameChannelRGB(RGBColor const& a, RGBColor const& b) {
    return ColorSimplifierManager::sameRenderedRGB(a, b);
}

bool isFiniteRGB(RGBColor const& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b);
}

bool isFiniteHSV(HSVColor const& h) {
    return std::isfinite(h.h) && std::isfinite(h.s) && std::isfinite(h.v);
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

std::optional<SlotModifier> makePreservedModifier(
    ColorSlotSnapshot const& slot,
    RGBColor const& sourceRGB,
    RGBColor const& masterRGB
) {
    HSVColor originalHSV{
        slot.hsv.hue,
        slot.hsv.saturation,
        slot.hsv.value,
        slot.hsv.absoluteSaturation,
        slot.hsv.absoluteBrightness
    };
    return ColorSimplifierManager::computePreservedModifier(
        slot.usesHSV,
        originalHSV,
        sourceRGB,
        masterRGB
    );
}

// Pure reference models used only by unit tests to verify modifier selection
// without fabricating Geode GameObject instances or calling GameToolbox directly.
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
}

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
        static_cast<GLubyte>(std::clamp(std::lround(baseRGB.r * 255.0f), 0L, 255L)),
        static_cast<GLubyte>(std::clamp(std::lround(baseRGB.g * 255.0f), 0L, 255L)),
        static_cast<GLubyte>(std::clamp(std::lround(baseRGB.b * 255.0f), 0L, 255L))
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

HSVColor ColorSimplifierManager::calculatePreservedHSV(
    HSVColor const& originalHSV,
    RGBColor const& originalChannelRGB,
    RGBColor const& masterChannelRGB
) {
    RGBColor originalRenderedRGB = applyGDHSV(originalChannelRGB, originalHSV);
    HSVColor renderedHSV = rgbToHSV(originalRenderedRGB);
    HSVColor masterHSV = rgbToHSV(masterChannelRGB);
    HSVColor result{};
    result.h = normalizeHue(renderedHSV.h - masterHSV.h);
    result.s = renderedHSV.s - masterHSV.s;
    result.v = renderedHSV.v - masterHSV.v;
    result.absoluteSaturation = true;
    result.absoluteBrightness = true;
    return result;
}

bool ColorSimplifierManager::sameRenderedRGB(RGBColor const& a, RGBColor const& b) {
    if (!isFiniteRGB(a) || !isFiniteRGB(b)) {
        return false;
    }
    auto toByte = [](float value) {
        return std::clamp(
            static_cast<int>(std::lround(value * 255.0f)),
            0,
            255
        );
    };
    return toByte(a.r) == toByte(b.r) &&
        toByte(a.g) == toByte(b.g) &&
        toByte(a.b) == toByte(b.b);
}

bool ColorSimplifierManager::isValidMasterChannelID(int colorID) {
    // GD custom reusable color channels are 1..999; 1000+ are reserved/built-in
    // (BG=1000, G1=1001, L=1002, P1=1005, P2=1006, Black=1010, White=1011, etc.).
    return colorID >= 1 && colorID <= 999;
}

std::optional<SlotModifier> ColorSimplifierManager::computePreservedModifier(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceRGB,
    RGBColor const& masterRGB,
    ColorTransformFn transformFn
) {
    if (!transformFn || !isFiniteRGB(sourceRGB) || !isFiniteRGB(masterRGB)) {
        return std::nullopt;
    }

    HSVColor originalHSV{0.0f, 1.0f, 1.0f, false, false};
    if (slotUsesHSV) {
        if (!isFiniteHSV(slotHSV)) {
            return std::nullopt;
        }
        originalHSV = slotHSV;
    }

    RGBColor const originalRendered = transformFn(sourceRGB, originalHSV);
    if (!isFiniteRGB(originalRendered)) {
        return std::nullopt;
    }

    auto verify = [&](HSVColor candidate, bool usesHSV) -> std::optional<SlotModifier> {
        if (!isFiniteHSV(candidate)) {
            return std::nullopt;
        }
        candidate.h = normalizeHue(candidate.h);
        if (!isValidGDModifier(candidate)) {
            return std::nullopt;
        }
        RGBColor const replacementRendered = transformFn(masterRGB, candidate);
        if (!sameRenderedRGB(replacementRendered, originalRendered)) {
            return std::nullopt;
        }
        return SlotModifier{candidate, usesHSV};
    };

    // Fast path: identical source and master channel RGBs preserve the slot's
    // existing modifier and m_usesHSV flag without introducing drift.
    if (sameRenderedRGB(sourceRGB, masterRGB)) {
        if (auto match = verify(originalHSV, slotUsesHSV)) {
            return match;
        }
    }

    HSVColor const renderedHSV = rgbToHSV(originalRendered);
    HSVColor const masterHSV = rgbToHSV(masterRGB);
    float const hueShift = (renderedHSV.s <= 0.00001f)
        ? 0.0f
        : normalizeHue(renderedHSV.h - masterHSV.h);

    // 1. Pure black target (brightness zero regardless of hue/saturation).
    if (renderedHSV.v <= 0.00001f) {
        if (auto match = verify({0.0f, 1.0f, 0.0f, false, false}, true)) {
            return match;
        }
    }

    // 2. Additive saturation/brightness (matches GD '+' mode: s/v in [-1, 1]).
    {
        HSVColor additive{
            hueShift,
            renderedHSV.s - masterHSV.s,
            renderedHSV.v - masterHSV.v,
            true,
            true
        };
        if (auto match = verify(additive, true)) {
            return match;
        }
    }

    // 3. Relative saturation/brightness (matches GD '*' mode: s/v in [0, 2]).
    if (masterHSV.v > 0.00001f) {
        float const relV = renderedHSV.v / masterHSV.v;
        if (masterHSV.s > 0.00001f) {
            if (auto match = verify({hueShift, renderedHSV.s / masterHSV.s, relV, false, false}, true)) {
                return match;
            }
        }
        if (renderedHSV.s <= 0.00001f) {
            if (auto match = verify({0.0f, 0.0f, relV, false, false}, true)) {
                return match;
            }
        }
    }

    // 4. Mixed additive/relative modes.
    if (masterHSV.v > 0.00001f) {
        HSVColor mixedAddSat{
            hueShift,
            renderedHSV.s - masterHSV.s,
            renderedHSV.v / masterHSV.v,
            true,
            false
        };
        if (auto match = verify(mixedAddSat, true)) {
            return match;
        }
    }
    if (masterHSV.s > 0.00001f) {
        HSVColor mixedAddVal{
            hueShift,
            renderedHSV.s / masterHSV.s,
            renderedHSV.v - masterHSV.v,
            false,
            true
        };
        if (auto match = verify(mixedAddVal, true)) {
            return match;
        }
    }

    // 5. Override semantics fallback (accepted ONLY if transformFn confirms
    //    exact 8-bit rendered RGB equivalence).
    {
        HSVColor overrideCand{
            hueShift,
            renderedHSV.s,
            renderedHSV.v,
            true,
            true
        };
        if (auto match = verify(overrideCand, true)) {
            return match;
        }
    }

    return std::nullopt;
}

std::optional<SlotModifier> ColorSimplifierManager::computePreservedModifier(
    bool slotUsesHSV,
    HSVColor const& slotHSV,
    RGBColor const& sourceRGB,
    RGBColor const& masterRGB
) {
    return computePreservedModifier(
        slotUsesHSV,
        slotHSV,
        sourceRGB,
        masterRGB,
        &ColorSimplifierManager::applyGDHSV
    );
}

ColorSimplificationPlan ColorSimplifierManager::planPureSlots(
    std::span<PureSlotEvaluation const> evaluations,
    int masterChannelID,
    std::optional<RGBColor> masterRGB,
    ColorTransformFn transformFn
) {
    ColorSimplificationPlan plan;
    plan.masterChannelID = masterChannelID;

    if (!isValidMasterChannelID(masterChannelID)) {
        plan.valid = false;
        plan.summaryMessage = "No safe static master color channel was found.";
        return plan;
    }
    if (!masterRGB || !isFiniteRGB(*masterRGB) || !transformFn) {
        plan.valid = false;
        plan.summaryMessage = "Could not resolve the master channel color.";
        return plan;
    }

    auto evaluateSlot = [&](
        bool present,
        int colorID,
        bool usesHSV,
        HSVColor const& hsv,
        std::optional<RGBColor> const& sourceRGB,
        std::size_t& supportedCounter,
        char const* slotLabel
    ) {
        if (!present) {
            return;
        }
        if (colorID == masterChannelID) {
            return;
        }
        if (colorID <= 0 || !sourceRGB) {
            ++plan.skippedSlotCount;
            if (plan.skipReasons.size() < 8) {
                plan.skipReasons.push_back(
                    std::string(slotLabel) + " channel " + std::to_string(colorID) +
                    " could not be resolved."
                );
            }
            return;
        }
        auto modifier = computePreservedModifier(
            usesHSV,
            hsv,
            *sourceRGB,
            *masterRGB,
            transformFn
        );
        if (modifier.has_value()) {
            ++supportedCounter;
        } else {
            ++plan.skippedSlotCount;
            if (plan.skipReasons.size() < 8) {
                plan.skipReasons.push_back(
                    std::string(slotLabel) + " channel " + std::to_string(colorID) +
                    " could not match exact rendered RGB."
                );
            }
        }
    };

    for (auto const& eval : evaluations) {
        if (!eval.isSafeObject || eval.isTrigger) {
            ++plan.unsupportedObjectCount;
            continue;
        }
        evaluateSlot(
            eval.hasPrimary,
            eval.primaryColorID,
            eval.primaryUsesHSV,
            eval.primaryHSV,
            eval.primarySourceRGB,
            plan.supportedPrimaryCount,
            "Primary"
        );
        evaluateSlot(
            eval.hasSecondary,
            eval.secondaryColorID,
            eval.secondaryUsesHSV,
            eval.secondaryHSV,
            eval.secondarySourceRGB,
            plan.supportedSecondaryCount,
            "Secondary"
        );
    }

    plan.unsupportedCount = plan.unsupportedObjectCount + plan.skippedSlotCount;
    std::size_t const totalSlots =
        plan.supportedPrimaryCount + plan.supportedSecondaryCount;

    if (totalSlots == 0) {
        plan.valid = false;
        plan.summaryMessage =
            "No safely convertible color channels were found.\n"
            "Unsupported objects skipped: " + std::to_string(plan.unsupportedObjectCount) +
            "\nSlots skipped (exact match impossible): " + std::to_string(plan.skippedSlotCount) +
            "\nObjects whose exact rendered RGB could not be preserved or that use dynamic behavior were left unchanged.";
        return plan;
    }

    plan.valid = true;
    plan.summaryMessage =
        "Master Channel: " + std::to_string(plan.masterChannelID) +
        "\nPrimary slots to convert: " + std::to_string(plan.supportedPrimaryCount) +
        "\nSecondary slots to convert: " + std::to_string(plan.supportedSecondaryCount) +
        "\nTotal slots to convert: " + std::to_string(totalSlots) +
        "\nUnsupported objects skipped: " + std::to_string(plan.unsupportedObjectCount) +
        "\nSlots skipped (exact match impossible): " + std::to_string(plan.skippedSlotCount) +
        "\n\nCompatible static channels will be merged using verified HSV compensation.\n"
        "Original rendered RGB appearance must match exactly.";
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
            *target.usesHSV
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
    // Avoid GJEffectManager::colorExists(int), which is unresolved on iOS arm64
    // in Geode 6.1.0 / GD 2.2091. Check existing actions via getAllColorActions(),
    // which is bound on both Windows and iOS and does not create missing channels.
    auto* colorActions = effectManager->getAllColorActions();
    if (!colorActions) {
        return std::nullopt;
    }
    bool channelExists = false;
    unsigned int const count = colorActions->count();
    for (unsigned int index = 0; index < count; ++index) {
        auto* action = static_cast<ColorAction*>(colorActions->objectAtIndex(index));
        if (action && action->m_colorID == colorID) {
            channelExists = true;
            break;
        }
    }
    if (!channelExists) {
        return std::nullopt;
    }
    auto const col = effectManager->activeColorForIndex(colorID);
    return RGBColor{col.r / 255.0f, col.g / 255.0f, col.b / 255.0f};
}

int ColorSimplifierManager::findMasterColorChannel(
    ObjectColorInspectionReport const& report,
    LevelEditorLayer* editorLayer
) {
    if (!editorLayer || !report.readable || report.invalidReferences != 0) {
        return 0;
    }
    for (auto const& inspection : report.objects) {
        if (!isSafeStaticObject(inspection)) {
            continue;
        }
        auto findSlot = [&](ColorSlotSnapshot const& slot) -> int {
            if (!slot.present) {
                return 0;
            }
            int const id = slot.effectiveColorID;
            // A master must be an actual reusable level color channel (1..999).
            if (!isValidMasterChannelID(id)) {
                return 0;
            }
            if (!resolveChannelRGB(id, editorLayer)) {
                return 0;
            }
            return id;
        };
        int const primary = findSlot(inspection.primary);
        if (primary != 0) {
            return primary;
        }
        int const secondary = findSlot(inspection.secondary);
        if (secondary != 0) {
            return secondary;
        }
    }
    return 0;
}

ColorSimplificationPlan ColorSimplifierManager::planSimplification(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects,
    LevelEditorLayer* editorLayer
) {
    ColorSimplificationPlan plan;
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
    int const masterChannelID = findMasterColorChannel(report, editorLayer);
    if (!isValidMasterChannelID(masterChannelID)) {
        plan.valid = false;
        plan.masterChannelID = 0;
        plan.summaryMessage = "No safe static master color channel was found.";
        return plan;
    }
    auto masterRGB = resolveChannelRGB(masterChannelID, editorLayer);
    if (!masterRGB) {
        plan.valid = false;
        plan.masterChannelID = masterChannelID;
        plan.summaryMessage = "Could not resolve the master channel color.";
        return plan;
    }

    std::vector<PureSlotEvaluation> evaluations;
    evaluations.reserve(report.objects.size());
    for (auto const& inspection : report.objects) {
        PureSlotEvaluation eval;
        eval.isSafeObject = isSafeStaticObject(inspection) && inspection.object != nullptr;
        eval.isTrigger = inspection.object && inspection.object->m_isTrigger;

        if (eval.isSafeObject && !eval.isTrigger) {
            if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
                inspection.primary.present &&
                inspection.object->m_baseColor) {
                eval.hasPrimary = true;
                eval.primaryColorID = inspection.primary.effectiveColorID;
                eval.primaryUsesHSV = inspection.primary.usesHSV;
                eval.primaryHSV = {
                    inspection.primary.hsv.hue,
                    inspection.primary.hsv.saturation,
                    inspection.primary.hsv.value,
                    inspection.primary.hsv.absoluteSaturation,
                    inspection.primary.hsv.absoluteBrightness
                };
                if (eval.primaryColorID != masterChannelID) {
                    eval.primarySourceRGB = resolveChannelRGB(eval.primaryColorID, editorLayer);
                }
            }
            if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
                inspection.secondary.present &&
                inspection.object->m_detailColor) {
                eval.hasSecondary = true;
                eval.secondaryColorID = inspection.secondary.effectiveColorID;
                eval.secondaryUsesHSV = inspection.secondary.usesHSV;
                eval.secondaryHSV = {
                    inspection.secondary.hsv.hue,
                    inspection.secondary.hsv.saturation,
                    inspection.secondary.hsv.value,
                    inspection.secondary.hsv.absoluteSaturation,
                    inspection.secondary.hsv.absoluteBrightness
                };
                if (eval.secondaryColorID != masterChannelID) {
                    eval.secondarySourceRGB = resolveChannelRGB(eval.secondaryColorID, editorLayer);
                }
            }
        }
        evaluations.push_back(eval);
    }

    return planPureSlots(
        evaluations,
        masterChannelID,
        masterRGB,
        &ColorSimplifierManager::applyGDHSV
    );
}

struct PendingConversion {
    GameObject* object = nullptr;
    GJSpriteColor* slot = nullptr;
    bool isPrimary = false;
    HSVColor preservedHSV{};
    bool usesHSV = true;
};

bool ColorSimplifierManager::executeSimplification(
    EditorUI* editorUI,
    LevelEditorLayer* editorLayer,
    std::span<GameObject*> selectedObjects,
    std::span<GameObject const* const> levelObjects,
    int masterChannelID
) {
    if (!editorUI ||
        !editorLayer ||
        editorUI->m_editorLayer != editorLayer ||
        !isValidMasterChannelID(masterChannelID)) {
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
    auto masterRGB = resolveChannelRGB(masterChannelID, editorLayer);
    if (!masterRGB) {
        return false;
    }

    std::vector<PendingConversion> pendingConversions;
    std::vector<ColorSlotRef> snapshotTargets;
    pendingConversions.reserve(selectedObjects.size() * 2);
    snapshotTargets.reserve(selectedObjects.size() * 2);

    auto makeSlotRef = [](GJSpriteColor* color) -> ColorSlotRef {
        return {
            &color->m_colorID,
            &color->m_opacity,
            &color->m_hsv.h,
            &color->m_hsv.s,
            &color->m_hsv.v,
            &color->m_hsv.absoluteSaturation,
            &color->m_hsv.absoluteBrightness,
            &color->m_usesHSV
        };
    };

    auto isMergeable = [&](ColorSlotSnapshot const& snapshot) -> std::optional<SlotModifier> {
        if (!snapshot.present ||
            snapshot.effectiveColorID == masterChannelID ||
            snapshot.effectiveColorID <= 0) {
            return std::nullopt;
        }
        auto sourceRGB = resolveChannelRGB(
            snapshot.effectiveColorID,
            editorLayer
        );
        if (!sourceRGB) {
            return std::nullopt;
        }
        return makePreservedModifier(snapshot, *sourceRGB, *masterRGB);
    };

    // PREFLIGHT: no object is modified in this section.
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
            snapshotTargets.push_back(makeSlotRef(object->m_baseColor));
        }
        if (object->m_detailColor) {
            snapshotTargets.push_back(makeSlotRef(object->m_detailColor));
        }
        if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
            object->m_baseColor) {
            if (auto preserved = isMergeable(inspection.primary)) {
                pendingConversions.push_back({
                    object,
                    object->m_baseColor,
                    true,
                    preserved->hsv,
                    preserved->usesHSV
                });
            }
        }
        if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
            object->m_detailColor) {
            if (auto preserved = isMergeable(inspection.secondary)) {
                pendingConversions.push_back({
                    object,
                    object->m_detailColor,
                    false,
                    preserved->hsv,
                    preserved->usesHSV
                });
            }
        }
    }

    // Never report success when nothing was actually changed.
    if (pendingConversions.empty()) {
        return false;
    }

    // COMMIT: update channel ID and verified HSV compensation with full rollback.
    std::vector<ColorSlotMutation> mutations;
    mutations.reserve(pendingConversions.size());
    for (auto const& conversion : pendingConversions) {
        if (!conversion.object || !conversion.slot) {
            return false;
        }
        mutations.push_back({
            makeSlotRef(conversion.slot),
            masterChannelID,
            conversion.preservedHSV,
            conversion.usesHSV
        });
    }
    return executeSlotTransaction(snapshotTargets, mutations);
}

// Unit Tests Implementation
bool ColorSimplifierManager::runAllUnitTests() {
    return testHueWrapping() &&
        testAchromaticHandling() &&
        testAbsoluteSaturationClamp() &&
        testRGBToHSVConversion() &&
        testHSVCompensationAdditive() &&
        testHSVCompensationRelative() &&
        testHSVCompensationOverride() &&
        testHSVDisabledAndEnabledSlots() &&
        testNonReproducibleColorsSkipped() &&
        testMasterChannelValidation() &&
        testPrimarySecondaryAndUnsupportedCounts() &&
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

bool ColorSimplifierManager::testAbsoluteSaturationClamp() {
    HSVColor hsv{0.f, 2.5f, 1.5f, true, true};
    RGBColor rgb = hsvToRGB(hsv);
    RGBColor source{0.2f, 0.8f, 0.4f};
    RGBColor master{0.8f, 0.2f, 0.2f};
    HSVColor overSaturated{0.f, 1.5f, 0.0f, true, true};
    auto compensated = computePreservedModifier(
        true,
        overSaturated,
        source,
        master,
        &softwareTransformAdditive
    );
    bool const compensatedValid = compensated.has_value() &&
        isValidGDModifier(compensated->hsv) &&
        sameRenderedRGB(
            softwareTransformAdditive(source, overSaturated),
            softwareTransformAdditive(master, compensated->hsv)
        );
    return rgb.r >= 0.0f && rgb.r <= 1.0f &&
        rgb.g >= 0.0f && rgb.g <= 1.0f &&
        rgb.b >= 0.0f && rgb.b <= 1.0f &&
        compensatedValid;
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

bool ColorSimplifierManager::testHSVCompensationAdditive() {
    RGBColor source{0.9f, 0.2f, 0.3f};
    RGBColor master{0.2f, 0.7f, 0.8f};
    HSVColor origHSV{0.0f, 1.0f, 1.0f, false, false};
    auto mod = computePreservedModifier(
        false,
        origHSV,
        source,
        master,
        &softwareTransformAdditive
    );
    if (!mod || !mod->usesHSV || !mod->hsv.absoluteSaturation || !mod->hsv.absoluteBrightness) {
        return false;
    }
    RGBColor origRendered = softwareTransformAdditive(source, origHSV);
    RGBColor newRendered = softwareTransformAdditive(master, mod->hsv);
    return sameRenderedRGB(origRendered, newRendered);
}

bool ColorSimplifierManager::testHSVCompensationRelative() {
    RGBColor source{0.4f, 0.8f, 0.2f};
    RGBColor master{0.8f, 0.4f, 0.2f};
    HSVColor origHSV{25.0f, 0.8f, 0.9f, false, false};
    auto mod = computePreservedModifier(
        true,
        origHSV,
        source,
        master,
        &softwareTransformRelativeOnly
    );
    if (!mod || !mod->usesHSV || mod->hsv.absoluteSaturation || mod->hsv.absoluteBrightness) {
        return false;
    }
    RGBColor origRendered = softwareTransformRelativeOnly(source, origHSV);
    RGBColor newRendered = softwareTransformRelativeOnly(master, mod->hsv);
    return sameRenderedRGB(origRendered, newRendered);
}

bool ColorSimplifierManager::testHSVCompensationOverride() {
    RGBColor source{0.1f, 0.3f, 0.9f};
    RGBColor master{0.9f, 0.7f, 0.2f};
    HSVColor origHSV{-15.0f, 0.75f, 0.65f, true, true};
    auto mod = computePreservedModifier(
        true,
        origHSV,
        source,
        master,
        &softwareTransformOverride
    );
    if (!mod || !mod->usesHSV) {
        return false;
    }
    RGBColor origRendered = softwareTransformOverride(source, origHSV);
    RGBColor newRendered = softwareTransformOverride(master, mod->hsv);
    return sameRenderedRGB(origRendered, newRendered);
}

bool ColorSimplifierManager::testHSVDisabledAndEnabledSlots() {
    RGBColor same{0.3f, 0.6f, 0.9f};
    // HSV-disabled slot on identical RGB keeps usesHSV == false.
    auto disabledSame = computePreservedModifier(
        false,
        {45.0f, 0.5f, 0.5f, true, true},
        same,
        same,
        &softwareTransformAdditive
    );
    if (!disabledSame || disabledSame->usesHSV) {
        return false;
    }
    // HSV-enabled slot on different RGB bakes original HSV into target.
    RGBColor source{0.2f, 0.8f, 0.4f};
    RGBColor master{0.8f, 0.3f, 0.2f};
    HSVColor origHSV{60.0f, -0.2f, -0.15f, true, true};
    auto enabledDiff = computePreservedModifier(
        true,
        origHSV,
        source,
        master,
        &softwareTransformAdditive
    );
    if (!enabledDiff || !enabledDiff->usesHSV) {
        return false;
    }
    return sameRenderedRGB(
        softwareTransformAdditive(source, origHSV),
        softwareTransformAdditive(master, enabledDiff->hsv)
    );
}

bool ColorSimplifierManager::testNonReproducibleColorsSkipped() {
    // Pure black master cannot reproduce bright red under relative-only scaling.
    auto blackMaster = computePreservedModifier(
        false,
        {0.0f, 1.0f, 1.0f, false, false},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.0f},
        &softwareTransformRelativeOnly
    );
    // NaN source color must be rejected.
    auto nanSource = computePreservedModifier(
        false,
        {0.0f, 1.0f, 1.0f, false, false},
        {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f},
        {0.5f, 0.5f, 0.5f},
        &softwareTransformAdditive
    );
    // Out-of-range relative saturation (> 2.0) when scaling tiny saturation up.
    auto outOfRange = computePreservedModifier(
        false,
        {0.0f, 1.0f, 1.0f, false, false},
        {1.0f, 0.0f, 0.0f},
        {0.5f, 0.45f, 0.45f},
        &softwareTransformRelativeOnly
    );
    return !blackMaster.has_value() && !nanSource.has_value() && !outOfRange.has_value();
}

bool ColorSimplifierManager::testMasterChannelValidation() {
    return !isValidMasterChannelID(0) &&
        !isValidMasterChannelID(-5) &&
        !isValidMasterChannelID(1000) &&
        !isValidMasterChannelID(1005) &&
        !isValidMasterChannelID(1006) &&
        !isValidMasterChannelID(1010) &&
        !isValidMasterChannelID(1011) &&
        isValidMasterChannelID(1) &&
        isValidMasterChannelID(500) &&
        isValidMasterChannelID(999);
}

bool ColorSimplifierManager::testPrimarySecondaryAndUnsupportedCounts() {
    PureSlotEvaluation evals[] = {
        // Safe object: primary converts (different RGB), secondary converts (different RGB).
        {
            true, false,
            true, 2, false, {}, RGBColor{0.9f, 0.2f, 0.3f},
            true, 3, true, {20.0f, 0.9f, 0.8f, false, false}, RGBColor{0.3f, 0.8f, 0.4f}
        },
        // Safe object: primary already on master (not counted), secondary has invalid ref (skipped slot).
        {
            true, false,
            true, 1, false, {}, RGBColor{0.2f, 0.7f, 0.8f},
            true, -2, false, {}, std::nullopt
        },
        // Safe object: primary non-reproducible under relative-only (black master).
        {
            true, false,
            true, 4, false, {}, RGBColor{1.0f, 0.0f, 0.0f},
            false, 0, false, {}, std::nullopt
        },
        // Unsupported object: skipped as unsupported object.
        {
            false, false,
            true, 2, false, {}, RGBColor{0.9f, 0.2f, 0.3f},
            false, 0, false, {}, std::nullopt
        },
        // Trigger object: skipped as unsupported object.
        {
            true, true,
            true, 2, false, {}, RGBColor{0.9f, 0.2f, 0.3f},
            false, 0, false, {}, std::nullopt
        }
    };
    auto plan = planPureSlots(
        evals,
        1,
        RGBColor{0.0f, 0.0f, 0.0f},
        &softwareTransformRelativeOnly
    );
    // Against black master under relative-only:
    // eval 0: primary non-reproducible (skip), secondary non-reproducible (skip)
    // eval 1: primary already master (ignore), secondary invalid ref (skip)
    // eval 2: primary non-reproducible (skip)
    // eval 3 & 4: unsupported objects (2)
    bool const blackPlanOk = !plan.valid &&
        plan.supportedPrimaryCount == 0 &&
        plan.supportedSecondaryCount == 0 &&
        plan.skippedSlotCount == 4 &&
        plan.unsupportedObjectCount == 2;

    auto okPlan = planPureSlots(
        evals,
        1,
        RGBColor{0.5f, 0.6f, 0.7f},
        &softwareTransformAdditive
    );
    // Against {0.5,0.6,0.7} under additive:
    // eval 0: primary + secondary convert (1, 1)
    // eval 1: primary already master, secondary invalid ref (skip)
    // eval 2: primary converts (1)
    // eval 3 & 4: unsupported objects (2)
    bool const okPlanMatches = okPlan.valid &&
        okPlan.masterChannelID == 1 &&
        okPlan.supportedPrimaryCount == 2 &&
        okPlan.supportedSecondaryCount == 1 &&
        okPlan.skippedSlotCount == 1 &&
        okPlan.unsupportedObjectCount == 2 &&
        okPlan.unsupportedCount == 3;
    return blackPlanOk && okPlanMatches;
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
        ColorSlotRef ref() {
            return {&colorID, &opacity, &h, &s, &v, &absSat, &absVal, &usesHSV};
        }
    };

    FakeSlot first{7, 0.75f, 12.5f, 0.6f, 0.8f, false, true, false};
    ColorSlotRef targets[] = {first.ref()};
    ColorSlotMutation failingMutations[] = {
        {first.ref(), 1, {-30.0f, 0.25f, -0.1f, true, true}, true},
        {{}, 1, {0.0f, 1.0f, 1.0f, false, false}, true} // simulated failure mid-commit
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
        first.usesHSV == false;
}
