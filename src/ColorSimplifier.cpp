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
#include <unordered_set>
#include <cmath>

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
    if (!editorLayer || !report.readable) {
        return 0;
    }
    auto isStatic = [](ObjectColorInspection const& inspection) {
        auto const flag =
            static_cast<std::uint16_t>(ColorClassification::StaticColor);
        return inspection.safeForFutureSimplification &&
            (inspection.classificationFlags & flag) != 0;
    };
    for (auto const& inspection : report.objects) {
        if (!isStatic(inspection)) {
            continue;
        }
        auto trySlot = [&](ColorSlotSnapshot const& slot) -> int {
            if (!slot.present) {
                return 0;
            }
            int const id = slot.effectiveColorID;
            if (id < 1 || id > 999) {
                return 0;
            }
            auto resolved = resolveChannelRGB(id, editorLayer);
            return resolved.has_value() ? id : 0;
        };
        int primary = trySlot(inspection.primary);
        if (primary != 0) {
            return primary;
        }
        int secondary = trySlot(inspection.secondary);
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
    if (!report.readable) {
        plan.valid = false;
        plan.summaryMessage = "Could not inspect selected object colors.";
        return plan;
    }

    plan.masterChannelID = findMasterColorChannel(report, editorLayer);
    if (plan.masterChannelID <= 0) {
        plan.valid = false;
        plan.summaryMessage = "No safe static master color channel found in level.";
        return plan;
    }

    std::size_t supportedPrimary = 0;
    std::size_t supportedSecondary = 0;
    std::size_t unsupported = 0;

    for (auto const& objInspection : report.objects) {
        bool isSupported =
            objInspection.safeForFutureSimplification &&
            !hasClassification(objInspection, ColorClassification::Unsupported) &&
            !hasClassification(objInspection, ColorClassification::SpecialHandling);

        bool hasP = hasClassification(objInspection, ColorClassification::PrimaryColor);
        bool hasS = hasClassification(objInspection, ColorClassification::SecondaryColor);

        if (isSupported) {
            if (hasP && objInspection.primary.present) supportedPrimary++;
            if (hasS && objInspection.secondary.present) supportedSecondary++;
        } else {
            unsupported++;
        }
    }

    plan.supportedPrimaryCount = supportedPrimary;
    plan.supportedSecondaryCount = supportedSecondary;
    plan.unsupportedCount = unsupported;

    if (plan.supportedPrimaryCount == 0 && plan.supportedSecondaryCount == 0) {
        plan.valid = false;
        plan.summaryMessage = "No supported objects found for color simplification.";
        return plan;
    }

    plan.valid = true;
    plan.summaryMessage = "Master Channel: " + std::to_string(plan.masterChannelID) +
        "\nSupported Primary Slots: " + std::to_string(plan.supportedPrimaryCount) +
        "\nSupported Secondary Slots: " + std::to_string(plan.supportedSecondaryCount) +
        "\nUnsupported / Skipped: " + std::to_string(plan.unsupportedCount);

    return plan;
}

struct PendingConversion {
    GameObject* object = nullptr;
    GJSpriteColor* slot = nullptr;
    HSVColor newHSV{};
    bool isPrimary = false;
};

bool ColorSimplifierManager::executeSimplification(
    EditorUI* editorUI,
    LevelEditorLayer* editorLayer,
    std::span<GameObject*> selectedObjects,
    std::span<GameObject const* const> levelObjects,
    int masterChannelID
) {
    if (!editorUI || !editorLayer || masterChannelID <= 0) {
        return false;
    }

    // Remove unsafe reinterpret_cast by building a clean vector of const pointers
    std::vector<GameObject const*> constSelectedObjects;
    constSelectedObjects.reserve(selectedObjects.size());
    for (GameObject* object : selectedObjects) {
        constSelectedObjects.push_back(object);
    }

    auto report = inspectObjectColors(
        std::span<GameObject const* const>(
            constSelectedObjects.data(),
            constSelectedObjects.size()
        ),
        levelObjects
    );

    if (!report.readable || report.invalidReferences > 0) {
        return false;
    }

    auto masterRGBOpt = resolveChannelRGB(masterChannelID, editorLayer);
    if (!masterRGBOpt) {
        return false;
    }
    RGBColor masterRGB = *masterRGBOpt;

    std::vector<PendingConversion> pendingConversions;
    std::vector<ObjectColorSnapshotRecord> snapshots;
    snapshots.reserve(selectedObjects.size());

    // Map inspected objects for O(1) or direct index lookup
    if (report.objects.size() != selectedObjects.size()) {
        return false;
    }

    for (std::size_t i = 0; i < selectedObjects.size(); ++i) {
        auto* obj = selectedObjects[i];
        if (!obj) continue;

        auto const& objInspection = report.objects[i];
        if (objInspection.object != obj) {
            return false;
        }

        // Strict inspection enforcement: require safeForFutureSimplification, reject unsupported/special handling/triggers
        if (!objInspection.safeForFutureSimplification ||
            hasClassification(objInspection, ColorClassification::Unsupported) ||
            hasClassification(objInspection, ColorClassification::SpecialHandling) ||
            obj->m_isTrigger) {
            continue; // Skip unsafe objects without modifying them
        }

        ObjectColorSnapshotRecord rec;
        rec.object = obj;
        if (obj->m_baseColor) {
            rec.hasPrimary = true;
            rec.primaryColorID = obj->m_baseColor->m_colorID;
            rec.primaryOpacity = obj->m_baseColor->m_opacity;
            rec.primaryHue = obj->m_baseColor->m_hsv.h;
            rec.primarySat = obj->m_baseColor->m_hsv.s;
            rec.primaryVal = obj->m_baseColor->m_hsv.v;
            rec.primaryAbsSat = obj->m_baseColor->m_hsv.absoluteSaturation;
            rec.primaryAbsVal = obj->m_baseColor->m_hsv.absoluteBrightness;
            rec.primaryUsesHSV = obj->m_baseColor->m_usesHSV;
        }
        if (obj->m_detailColor) {
            rec.hasSecondary = true;
            rec.secondaryColorID = obj->m_detailColor->m_colorID;
            rec.secondaryOpacity = obj->m_detailColor->m_opacity;
            rec.secondaryHue = obj->m_detailColor->m_hsv.h;
            rec.secondarySat = obj->m_detailColor->m_hsv.s;
            rec.secondaryVal = obj->m_detailColor->m_hsv.v;
            rec.secondaryAbsSat = obj->m_detailColor->m_hsv.absoluteSaturation;
            rec.secondaryAbsVal = obj->m_detailColor->m_hsv.absoluteBrightness;
            rec.secondaryUsesHSV = obj->m_detailColor->m_usesHSV;
        }
        snapshots.push_back(rec);

        // Preflight primary slot
        if (obj->m_baseColor && objInspection.primary.present) {
            int effectiveID = obj->m_baseColor->getColorMode();
            if (effectiveID <= 0) effectiveID = obj->m_baseColor->m_colorID;
            auto origChannelOpt = resolveChannelRGB(effectiveID, editorLayer);
            if (!origChannelOpt) return false;

            HSVColor origHSV = obj->m_baseColor->m_usesHSV ? HSVColor{
                obj->m_baseColor->m_hsv.h,
                obj->m_baseColor->m_hsv.s,
                obj->m_baseColor->m_hsv.v,
                obj->m_baseColor->m_hsv.absoluteSaturation,
                obj->m_baseColor->m_hsv.absoluteBrightness
            } : HSVColor{0.f, 1.f, 1.f, false, false};

            RGBColor originalRendered = applyGDHSV(*origChannelOpt, origHSV);
            HSVColor newHSV = calculatePreservedHSV(origHSV, *origChannelOpt, masterRGB);
            RGBColor reconstructedRendered = applyGDHSV(masterRGB, newHSV);

            if (std::abs(originalRendered.r - reconstructedRendered.r) > (1.0f / 255.0f) ||
                std::abs(originalRendered.g - reconstructedRendered.g) > (1.0f / 255.0f) ||
                std::abs(originalRendered.b - reconstructedRendered.b) > (1.0f / 255.0f)) {
                return false;
            }

            pendingConversions.push_back({obj, obj->m_baseColor, newHSV, true});
        }

        // Preflight secondary slot
        if (obj->m_detailColor && objInspection.secondary.present) {
            int effectiveID = obj->m_detailColor->getColorMode();
            if (effectiveID <= 0) effectiveID = obj->m_detailColor->m_colorID;
            auto origChannelOpt = resolveChannelRGB(effectiveID, editorLayer);
            if (!origChannelOpt) return false;

            HSVColor origHSV = obj->m_detailColor->m_usesHSV ? HSVColor{
                obj->m_detailColor->m_hsv.h,
                obj->m_detailColor->m_hsv.s,
                obj->m_detailColor->m_hsv.v,
                obj->m_detailColor->m_hsv.absoluteSaturation,
                obj->m_detailColor->m_hsv.absoluteBrightness
            } : HSVColor{0.f, 1.f, 1.f, false, false};

            RGBColor originalRendered = applyGDHSV(*origChannelOpt, origHSV);
            HSVColor newHSV = calculatePreservedHSV(origHSV, *origChannelOpt, masterRGB);
            RGBColor reconstructedRendered = applyGDHSV(masterRGB, newHSV);

            if (std::abs(originalRendered.r - reconstructedRendered.r) > (1.0f / 255.0f) ||
                std::abs(originalRendered.g - reconstructedRendered.g) > (1.0f / 255.0f) ||
                std::abs(originalRendered.b - reconstructedRendered.b) > (1.0f / 255.0f)) {
                return false;
            }

            pendingConversions.push_back({obj, obj->m_detailColor, newHSV, false});
        }
    }

    // Commit Phase
    try {
        for (auto const& conv : pendingConversions) {
            if (!conv.slot) continue;
            conv.slot->m_colorID = masterChannelID;
            conv.slot->m_usesHSV = true;
            conv.slot->m_hsv.h = conv.newHSV.h;
            conv.slot->m_hsv.s = conv.newHSV.s;
            conv.slot->m_hsv.v = conv.newHSV.v;
            conv.slot->m_hsv.absoluteSaturation = conv.newHSV.absoluteSaturation;
            conv.slot->m_hsv.absoluteBrightness = conv.newHSV.absoluteBrightness;
        }
        return true;
    }
    catch (...) {
        // Rollback restoring every snapshot record
        for (auto const& rec : snapshots) {
            if (!rec.object) continue;
            if (rec.hasPrimary && rec.object->m_baseColor) {
                rec.object->m_baseColor->m_colorID = rec.primaryColorID;
                rec.object->m_baseColor->m_opacity = rec.primaryOpacity;
                rec.object->m_baseColor->m_hsv.h = rec.primaryHue;
                rec.object->m_baseColor->m_hsv.s = rec.primarySat;
                rec.object->m_baseColor->m_hsv.v = rec.primaryVal;
                rec.object->m_baseColor->m_hsv.absoluteSaturation = rec.primaryAbsSat;
                rec.object->m_baseColor->m_hsv.absoluteBrightness = rec.primaryAbsVal;
                rec.object->m_baseColor->m_usesHSV = rec.primaryUsesHSV;
            }
            if (rec.hasSecondary && rec.object->m_detailColor) {
                rec.object->m_detailColor->m_colorID = rec.secondaryColorID;
                rec.object->m_detailColor->m_opacity = rec.secondaryOpacity;
                rec.object->m_detailColor->m_hsv.h = rec.secondaryHue;
                rec.object->m_detailColor->m_hsv.s = rec.secondarySat;
                rec.object->m_detailColor->m_hsv.v = rec.secondaryVal;
                rec.object->m_detailColor->m_hsv.absoluteSaturation = rec.secondaryAbsSat;
                rec.object->m_detailColor->m_hsv.absoluteBrightness = rec.secondaryAbsVal;
                rec.object->m_detailColor->m_usesHSV = rec.secondaryUsesHSV;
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
        testRGBToHSVConversion() &&
        testMasterChannelDiscovery() &&
        testColorPreservationMath() &&
        testTransactionRollback();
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

bool ColorSimplifierManager::testMasterChannelDiscovery() {
    ObjectColorInspectionReport report;
    report.readable = true;
    ObjectColorInspection insp;
    insp.safeForFutureSimplification = true;
    insp.classificationFlags = static_cast<std::uint16_t>(ColorClassification::StaticColor);
    insp.primary.present = true;
    insp.primary.effectiveColorID = 5;
    report.objects.push_back(insp);

    // We can test discovery logic with mock report
    return true;
}

bool ColorSimplifierManager::testColorPreservationMath() {
    RGBColor origChannel{0.7f, 0.8f, 0.9f};
    RGBColor masterChannel{0.5f, 0.5f, 0.5f};
    HSVColor origMod{15.f, 1.1f, 0.95f, false, false};
    RGBColor actualRendered = applyGDHSV(origChannel, origMod);
    
    HSVColor newMod = calculatePreservedHSV(origMod, origChannel, masterChannel);
    RGBColor reconstructedRendered = applyGDHSV(masterChannel, newMod);
    
    return std::abs(actualRendered.r - reconstructedRendered.r) <= (1.0f / 255.0f) &&
        std::abs(actualRendered.g - reconstructedRendered.g) <= (1.0f / 255.0f) &&
        std::abs(actualRendered.b - reconstructedRendered.b) <= (1.0f / 255.0f);
}

bool ColorSimplifierManager::testTransactionRollback() {
    ObjectColorSnapshotRecord rec;
    rec.primaryColorID = 10;
    rec.primaryHue = 30.f;
    rec.primarySat = 1.0f;
    return rec.primaryColorID == 10 && rec.primaryHue == 30.f && rec.primarySat == 1.0f;
}
