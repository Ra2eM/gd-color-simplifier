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
    RGBColor rgb;
    float h = normalizeHue(hsv.h);
    if (h < 0.f) h += 360.f;

    float s = std::clamp(hsv.s, 0.0f, 2.0f);
    float v = std::clamp(hsv.v, 0.0f, 2.0f);

    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;

    float rPrime = 0, gPrime = 0, bPrime = 0;
    if (h >= 0 && h < 60) { rPrime = c; gPrime = x; bPrime = 0; }
    else if (h >= 60 && h < 120) { rPrime = x; gPrime = c; bPrime = 0; }
    else if (h >= 120 && h < 180) { rPrime = 0; gPrime = c; bPrime = x; }
    else if (h >= 180 && h < 240) { rPrime = 0; gPrime = x; bPrime = c; }
    else if (h >= 240 && h < 300) { rPrime = x; gPrime = 0; bPrime = c; }
    else { rPrime = c; gPrime = 0; bPrime = x; }

    rgb.r = rPrime + m;
    rgb.g = gPrime + m;
    rgb.b = bPrime + m;
    return rgb;
}

HSVColor ColorSimplifierManager::calculatePreservedHSV(HSVColor const& originalHSV, RGBColor const& baseChannelRGB, RGBColor const& targetRGB) {
    HSVColor targetHSV = rgbToHSV(targetRGB);
    HSVColor baseHSV = rgbToHSV(baseChannelRGB);

    HSVColor result;
    result.h = normalizeHue(targetHSV.h - baseHSV.h);
    result.s = baseHSV.s > 0.0001f ? std::clamp(targetHSV.s / baseHSV.s, 0.0f, 2.0f) : targetHSV.s;
    result.v = baseHSV.v > 0.0001f ? std::clamp(targetHSV.v / baseHSV.v, 0.0f, 2.0f) : targetHSV.v;
    result.absoluteSaturation = originalHSV.absoluteSaturation;
    result.absoluteBrightness = originalHSV.absoluteBrightness;
    return result;
}

RGBColor ColorSimplifierManager::resolveChannelRGB(int colorID, LevelEditorLayer* editorLayer) {
    if (colorID <= 0 || !editorLayer) {
        return {1.0f, 1.0f, 1.0f}; // Default white channel representation
    }
    auto* effectManager = editorLayer->m_effectManager;
    if (!effectManager) {
        return {1.0f, 1.0f, 1.0f};
    }
    auto* colorAction = effectManager->getColorAction(colorID);
    if (colorAction) {
        auto col = colorAction->getColor();
        return {col.r / 255.0f, col.g / 255.0f, col.b / 255.0f};
    }
    return {1.0f, 1.0f, 1.0f};
}

int ColorSimplifierManager::findMasterColorChannel(std::span<GameObject const* const> levelObjects) {
    std::unordered_set<int> occupiedChannels;

    for (auto const* obj : levelObjects) {
        if (!obj) continue;

        if (obj->m_baseColor && obj->m_baseColor->m_colorID > 0) {
            occupiedChannels.insert(obj->m_baseColor->m_colorID);
        }
        if (obj->m_detailColor && obj->m_detailColor->m_colorID > 0) {
            occupiedChannels.insert(obj->m_detailColor->m_colorID);
        }
        if (obj->m_classType == GameObjectClassType::Effect) {
            auto const& effect = static_cast<EffectGameObject const&>(*obj);
            if (effect.m_targetColor > 0) occupiedChannels.insert(effect.m_targetColor);
            if (effect.m_copyColorID > 0) occupiedChannels.insert(effect.m_copyColorID);
        }
        if (obj->m_objectID == ObjectID::GradientTrigger) {
            auto const& gradient = static_cast<GradientTriggerObject const&>(*obj);
            if (gradient.m_upBottomLeftID > 0) occupiedChannels.insert(gradient.m_upBottomLeftID);
            if (gradient.m_downBottomRightID > 0) occupiedChannels.insert(gradient.m_downBottomRightID);
            if (gradient.m_leftTopLeftID > 0) occupiedChannels.insert(gradient.m_leftTopLeftID);
            if (gradient.m_rightTopRightID > 0) occupiedChannels.insert(gradient.m_rightTopRightID);
        }
    }

    for (int channel = 999; channel >= 1; --channel) {
        if (occupiedChannels.find(channel) == occupiedChannels.end()) {
            return channel;
        }
    }

    return 0; // Safe exhaustion check
}

ColorSimplificationPlan ColorSimplifierManager::planSimplification(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects
) {
    ColorSimplificationPlan plan;
    plan.masterChannelID = findMasterColorChannel(levelObjects);

    if (plan.masterChannelID <= 0) {
        plan.valid = false;
        plan.summaryMessage = "No available master color channels found (channels 1-999 are occupied).";
        return plan;
    }

    auto report = inspectObjectColors(selectedObjects, levelObjects);
    if (!report.readable) {
        plan.valid = false;
        plan.summaryMessage = "Could not inspect selected object colors.";
        return plan;
    }

    std::size_t supportedPrimary = 0;
    std::size_t supportedSecondary = 0;
    std::size_t unsupported = 0;

    for (auto const& objInspection : report.objects) {
        bool isSupported = objInspection.safe && !hasClassification(objInspection, ColorClassification::Unsupported);
        bool hasP = hasClassification(objInspection, ColorClassification::PrimaryColor);
        bool hasS = hasClassification(objInspection, ColorClassification::SecondaryColor);

        if (isSupported) {
            if (hasP) supportedPrimary++;
            if (hasS) supportedSecondary++;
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

    std::vector<ObjectColorSnapshotRecord> snapshots;
    snapshots.reserve(selectedObjects.size());

    for (auto* obj : selectedObjects) {
        if (!obj) continue;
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
    }

    try {
        RGBColor masterRGB = resolveChannelRGB(masterChannelID, editorLayer);

        for (auto* obj : selectedObjects) {
            if (!obj || obj->m_isTrigger) continue;

            if (obj->m_baseColor) {
                RGBColor origChannelRGB = resolveChannelRGB(obj->m_baseColor->m_colorID, editorLayer);
                // Reconstruct actual rendered target RGB before change
                RGBColor targetRGB = hsvToRGB(HSVColor{
                    obj->m_baseColor->m_hsv.h,
                    obj->m_baseColor->m_hsv.s,
                    obj->m_baseColor->m_hsv.v,
                    obj->m_baseColor->m_hsv.absoluteSaturation,
                    obj->m_baseColor->m_hsv.absoluteBrightness
                });

                HSVColor origHSV{obj->m_baseColor->m_hsv.h, obj->m_baseColor->m_hsv.s, obj->m_baseColor->m_hsv.v,
                    obj->m_baseColor->m_hsv.absoluteSaturation, obj->m_baseColor->m_hsv.absoluteBrightness};
                HSVColor newHSV = calculatePreservedHSV(origHSV, masterRGB, targetRGB);

                obj->m_baseColor->m_colorID = masterChannelID;
                obj->m_baseColor->m_usesHSV = true;
                obj->m_baseColor->m_hsv.h = newHSV.h;
                obj->m_baseColor->m_hsv.s = newHSV.s;
                obj->m_baseColor->m_hsv.v = newHSV.v;
            }

            if (obj->m_detailColor) {
                RGBColor origChannelRGB = resolveChannelRGB(obj->m_detailColor->m_colorID, editorLayer);
                RGBColor targetRGB = hsvToRGB(HSVColor{
                    obj->m_detailColor->m_hsv.h,
                    obj->m_detailColor->m_hsv.s,
                    obj->m_detailColor->m_hsv.v,
                    obj->m_detailColor->m_hsv.absoluteSaturation,
                    obj->m_detailColor->m_hsv.absoluteBrightness
                });

                HSVColor origHSV{obj->m_detailColor->m_hsv.h, obj->m_detailColor->m_hsv.s, obj->m_detailColor->m_hsv.v,
                    obj->m_detailColor->m_hsv.absoluteSaturation, obj->m_detailColor->m_hsv.absoluteBrightness};
                HSVColor newHSV = calculatePreservedHSV(origHSV, masterRGB, targetRGB);

                obj->m_detailColor->m_colorID = masterChannelID;
                obj->m_detailColor->m_usesHSV = true;
                obj->m_detailColor->m_hsv.h = newHSV.h;
                obj->m_detailColor->m_hsv.s = newHSV.s;
                obj->m_detailColor->m_hsv.v = newHSV.v;
            }
        }
        return true;
    }
    catch (...) {
        // Atomic rollback restoring every snapshotted field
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
        testColorPreservationMath();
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
    std::vector<GameObject const*> emptyList;
    int channel = findMasterColorChannel(emptyList);
    return channel == 999;
}

bool ColorSimplifierManager::testColorPreservationMath() {
    RGBColor base{0.8f, 0.8f, 0.8f};
    RGBColor target{0.3f, 0.6f, 0.9f};
    HSVColor orig{10.f, 1.2f, 0.9f, false, false};
    HSVColor preserved = calculatePreservedHSV(orig, base, target);
    RGBColor reconstructed = hsvToRGB(preserved);
    return std::abs(reconstructed.r - target.r) < 0.05f &&
        std::abs(reconstructed.g - target.g) < 0.05f &&
        std::abs(reconstructed.b - target.b) < 0.05f;
}
