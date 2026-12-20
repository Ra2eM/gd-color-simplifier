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

std::optional<RGBColor> ColorSimplifierManager::resolveChannelRGB(int colorID, LevelEditorLayer* editorLayer) {
    if (colorID <= 0) {
        return RGBColor{1.0f, 1.0f, 1.0f};
    }
    if (!editorLayer) {
        return std::nullopt;
    }
    auto* effectManager = editorLayer->m_effectManager;
    if (!effectManager) {
        return std::nullopt;
    }
    auto* colorAction = effectManager->getColorAction(colorID);
    if (colorAction) {
        auto col = colorAction->getColor();
        return RGBColor{col.r / 255.0f, col.g / 255.0f, col.b / 255.0f};
    }
    return std::nullopt;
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
            // A master must be an actual reusable level color channel.
            if (id < 1 || id > 999) {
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
    plan.masterChannelID = findMasterColorChannel(report, editorLayer);
    if (plan.masterChannelID <= 0) {
        plan.valid = false;
        plan.summaryMessage = "No safe static master color channel was found.";
        return plan;
    }
    auto masterRGB = resolveChannelRGB(plan.masterChannelID, editorLayer);
    if (!masterRGB) {
        plan.valid = false;
        plan.summaryMessage = "Could not resolve the master channel color.";
        return plan;
    }
    std::size_t skippedSlots = 0;
    auto canMerge = [&](ColorSlotSnapshot const& slot) {
        if (!slot.present) {
            return false;
        }
        if (slot.effectiveColorID == plan.masterChannelID) {
            return false;
        }
        auto sourceRGB = resolveChannelRGB(slot.effectiveColorID, editorLayer);
        return sourceRGB && sameChannelRGB(*sourceRGB, *masterRGB);
    };
    for (auto const& inspection : report.objects) {
        if (!isSafeStaticObject(inspection)) {
            ++plan.unsupportedCount;
            continue;
        }
        if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
            inspection.primary.present) {
            if (canMerge(inspection.primary)) {
                ++plan.supportedPrimaryCount;
            }
            else if (inspection.primary.effectiveColorID != plan.masterChannelID) {
                ++skippedSlots;
            }
        }
        if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
            inspection.secondary.present) {
            if (canMerge(inspection.secondary)) {
                ++plan.supportedSecondaryCount;
            }
            else if (inspection.secondary.effectiveColorID != plan.masterChannelID) {
                ++skippedSlots;
            }
        }
    }
    plan.unsupportedCount += skippedSlots;
    if (plan.supportedPrimaryCount == 0 &&
        plan.supportedSecondaryCount == 0) {
        plan.valid = false;
        plan.summaryMessage =
            "No safely mergeable duplicate color channels were found.\n"
            "Objects with different RGB colors or dynamic behavior were left unchanged.";
        return plan;
    }
    plan.valid = true;
    plan.summaryMessage =
        "Master Channel: " + std::to_string(plan.masterChannelID) +
        "\nPrimary slots to merge: " + std::to_string(plan.supportedPrimaryCount) +
        "\nSecondary slots to merge: " + std::to_string(plan.supportedSecondaryCount) +
        "\nSkipped objects or slots: " + std::to_string(plan.unsupportedCount) +
        "\n\nOnly channels with identical resolved RGB values will be merged.";
    return plan;
}

struct PendingConversion {
    GameObject* object = nullptr;
    GJSpriteColor* slot = nullptr;
    bool isPrimary = false;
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
        masterChannelID < 1 ||
        masterChannelID > 999) {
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
    std::vector<ObjectColorSnapshotRecord> snapshots;
    pendingConversions.reserve(selectedObjects.size() * 2);
    snapshots.reserve(selectedObjects.size());
    auto isMergeable = [&](ColorSlotSnapshot const& snapshot) {
        if (!snapshot.present ||
            snapshot.effectiveColorID == masterChannelID) {
            return false;
        }
        auto sourceRGB = resolveChannelRGB(
            snapshot.effectiveColorID,
            editorLayer
        );
        return sourceRGB && sameChannelRGB(*sourceRGB, *masterRGB);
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
        ObjectColorSnapshotRecord snapshot;
        snapshot.object = object;
        if (object->m_baseColor) {
            auto* color = object->m_baseColor;
            snapshot.hasPrimary = true;
            snapshot.primaryColorID = color->m_colorID;
            snapshot.primaryOpacity = color->m_opacity;
            snapshot.primaryHue = color->m_hsv.h;
            snapshot.primarySat = color->m_hsv.s;
            snapshot.primaryVal = color->m_hsv.v;
            snapshot.primaryAbsSat = color->m_hsv.absoluteSaturation;
            snapshot.primaryAbsVal = color->m_hsv.absoluteBrightness;
            snapshot.primaryUsesHSV = color->m_usesHSV;
        }
        if (object->m_detailColor) {
            auto* color = object->m_detailColor;
            snapshot.hasSecondary = true;
            snapshot.secondaryColorID = color->m_colorID;
            snapshot.secondaryOpacity = color->m_opacity;
            snapshot.secondaryHue = color->m_hsv.h;
            snapshot.secondarySat = color->m_hsv.s;
            snapshot.secondaryVal = color->m_hsv.v;
            snapshot.secondaryAbsSat = color->m_hsv.absoluteSaturation;
            snapshot.secondaryAbsVal = color->m_hsv.absoluteBrightness;
            snapshot.secondaryUsesHSV = color->m_usesHSV;
        }
        snapshots.push_back(snapshot);
        if (hasClassification(inspection, ColorClassification::PrimaryColor) &&
            object->m_baseColor &&
            isMergeable(inspection.primary)) {
            pendingConversions.push_back({
                object,
                object->m_baseColor,
                true
            });
        }
        if (hasClassification(inspection, ColorClassification::SecondaryColor) &&
            object->m_detailColor &&
            isMergeable(inspection.secondary)) {
            pendingConversions.push_back({
                object,
                object->m_detailColor,
                false
            });
        }
    }
    // Never report success when nothing was actually changed.
    if (pendingConversions.empty()) {
        return false;
    }
    // COMMIT: only change the channel ID.
    // The RGB channels were proven identical, so preserve all HSV,
    // opacity, blending, and other slot properties exactly as stored.
    try {
        for (auto const& conversion : pendingConversions) {
            if (!conversion.object || !conversion.slot) {
                throw std::runtime_error("Invalid pending color conversion.");
            }
            conversion.slot->m_colorID = masterChannelID;
        }
        return true;
    }
    catch (...) {
        // ROLLBACK: restore every snapshotted property.
        for (auto const& snapshot : snapshots) {
            if (!snapshot.object) {
                continue;
            }
            if (snapshot.hasPrimary && snapshot.object->m_baseColor) {
                auto* color = snapshot.object->m_baseColor;
                color->m_colorID = snapshot.primaryColorID;
                color->m_opacity = snapshot.primaryOpacity;
                color->m_hsv.h = snapshot.primaryHue;
                color->m_hsv.s = snapshot.primarySat;
                color->m_hsv.v = snapshot.primaryVal;
                color->m_hsv.absoluteSaturation = snapshot.primaryAbsSat;
                color->m_hsv.absoluteBrightness = snapshot.primaryAbsVal;
                color->m_usesHSV = snapshot.primaryUsesHSV;
            }
            if (snapshot.hasSecondary && snapshot.object->m_detailColor) {
                auto* color = snapshot.object->m_detailColor;
                color->m_colorID = snapshot.secondaryColorID;
                color->m_opacity = snapshot.secondaryOpacity;
                color->m_hsv.h = snapshot.secondaryHue;
                color->m_hsv.s = snapshot.secondarySat;
                color->m_hsv.v = snapshot.secondaryVal;
                color->m_hsv.absoluteSaturation = snapshot.secondaryAbsSat;
                color->m_hsv.absoluteBrightness = snapshot.secondaryAbsVal;
                color->m_usesHSV = snapshot.secondaryUsesHSV;
            }
        }
        return false;
    }
}

// Unit Tests Implementation
bool ColorSimplifierManager::runAllUnitTests() {
    return testHueWrapping() &&
        testAchromaticHandling() &&
        testAbsoluteSaturationClamp() &&
        testRGBToHSVConversion();
}

bool ColorSimplifierManager::testHueWrapping() {
    float h1 = normalizeHue(400.f);
    float h2 = normalizeHue(-200.f);
    return std::abs(h1 - 40.f) < 0.001f && std::abs(h2 - 160.f) < 0.001f;
}

bool ColorSimplifierManager::testAchromaticHandling() {
    RGBColor grey{0.5f, 0.5f, 0.5f};
    HSVColor hsv = rgbToHSV(grey);
    return std::abs(hsv.s) < 0.001f && std::abs(hsv.v - 0.5f) < 0.001f;
}

bool ColorSimplifierManager::testAbsoluteSaturationClamp() {
    HSVColor hsv{0.f, 2.5f, 1.5f, true, true};
    RGBColor rgb = hsvToRGB(hsv);
    return rgb.r >= 0.0f && rgb.r <= 1.0f;
}

bool ColorSimplifierManager::testRGBToHSVConversion() {
    RGBColor red{1.0f, 0.0f, 0.0f};
    HSVColor hsv = rgbToHSV(red);
    RGBColor back = hsvToRGB(hsv);
    return std::abs(back.r - 1.0f) < 0.01f && std::abs(back.g) < 0.01f && std::abs(back.b) < 0.01f;
}

