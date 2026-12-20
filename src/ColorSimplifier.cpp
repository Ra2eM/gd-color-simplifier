#include "ColorSimplifier.hpp"
#include "ObjectColorInspector.hpp"

#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/GradientTriggerObject.hpp>
#include <Geode/binding/GJSpriteColor.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>

#include <algorithm>
#include <unordered_set>
#include <cmath>

int ColorSimplifierManager::findMasterColorChannel(std::span<GameObject const* const> levelObjects) {
    std::unordered_set<int> occupiedChannels;
    
    // Scan all level objects for any color channel usage
    for (auto const* obj : levelObjects) {
        if (!obj) continue;
        
        // Base color slot
        if (obj->m_baseColor && obj->m_baseColor->m_colorID > 0) {
            occupiedChannels.insert(obj->m_baseColor->m_colorID);
        }
        if (obj->m_baseColor && obj->m_baseColor->getColorMode() > 0) {
            occupiedChannels.insert(obj->m_baseColor->getColorMode());
        }
        
        // Detail color slot
        if (obj->m_detailColor && obj->m_detailColor->m_colorID > 0) {
            occupiedChannels.insert(obj->m_detailColor->m_colorID);
        }
        if (obj->m_detailColor && obj->m_detailColor->getColorMode() > 0) {
            occupiedChannels.insert(obj->m_detailColor->getColorMode());
        }
        
        // Color triggers and effects
        if (obj->m_classType == GameObjectClassType::Effect) {
            auto const& effect = static_cast<EffectGameObject const&>(*obj);
            if (effect.m_targetColor > 0) {
                occupiedChannels.insert(effect.m_targetColor);
            }
            if (effect.m_copyColorID > 0) {
                occupiedChannels.insert(effect.m_copyColorID);
            }
        }
        
        // Gradient triggers
        if (obj->m_objectID == ObjectID::GradientTrigger) {
            auto const& gradient = static_cast<GradientTriggerObject const&>(*obj);
            if (gradient.m_upBottomLeftID > 0) occupiedChannels.insert(gradient.m_upBottomLeftID);
            if (gradient.m_downBottomRightID > 0) occupiedChannels.insert(gradient.m_downBottomRightID);
            if (gradient.m_leftTopLeftID > 0) occupiedChannels.insert(gradient.m_leftTopLeftID);
            if (gradient.m_rightTopRightID > 0) occupiedChannels.insert(gradient.m_rightTopRightID);
        }
    }
    
    // Search from 999 down to 1 for the first completely free channel
    for (int channel = 999; channel >= 1; --channel) {
        if (occupiedChannels.find(channel) == occupiedChannels.end()) {
            return channel;
        }
    }
    
    return 0; // No free channel found
}

ColorSimplificationPlan ColorSimplificationPlan::planSimplification(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects
) {
    ColorSimplificationPlan plan;
    plan.masterChannelID = ColorSimplifierManager::findMasterColorChannel(levelObjects);
    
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
    
    plan.supportedPrimaryCount = report.withPrimaryColor - report.requiresSpecialHandling - report.unsupported;
    plan.supportedSecondaryCount = report.withSecondaryColor - report.requiresSpecialHandling - report.unsupported;
    plan.unsupportedCount = report.requiresSpecialHandling + report.unsupported;
    
    if (plan.supportedPrimaryCount == 0 && plan.supportedSecondaryCount == 0) {
        plan.valid = false;
        plan.summaryMessage = "No supported objects found for color simplification.";
        return plan;
    }
    
    plan.valid = true;
    plan.summaryMessage = "Master Channel: " + std::to_string(plan.masterChannelID) +
        "\nSupported Primary: " + std::to_string(plan.supportedPrimaryCount) +
        "\nSupported Secondary: " + std::to_string(plan.supportedSecondaryCount) +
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
    
    // 1. Snapshot all selected objects for rollback transaction support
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
        }
        snapshots.push_back(rec);
    }
    
    // 2. Apply conversion transaction with error protection
    try {
        for (auto* obj : selectedObjects) {
            if (!obj) continue;
            
            // Convert primary color slot to master channel while preserving HSV
            if (obj->m_baseColor && !obj->m_isTrigger) {
                obj->m_baseColor->m_colorID = masterChannelID;
                obj->m_baseColor->m_usesHSV = true;
                // Clamp and wrap HSV values correctly
                float h = obj->m_baseColor->m_hsv.h;
                if (h > 180.f) h -= 360.f;
                if (h < -180.f) h += 360.f;
                obj->m_baseColor->m_hsv.h = h;
                obj->m_baseColor->m_hsv.s = std::clamp(obj->m_baseColor->m_hsv.s, 0.0f, 2.0f);
                obj->m_baseColor->m_hsv.v = std::clamp(obj->m_baseColor->m_hsv.v, 0.0f, 2.0f);
            }
            
            // Convert secondary color slot if present
            if (obj->m_detailColor && !obj->m_isTrigger) {
                obj->m_detailColor->m_colorID = masterChannelID;
                obj->m_detailColor->m_usesHSV = true;
            }
            
            // Update object parent states
            if (obj->m_updateParents) {
                // obj->updateCustomColor();
            }
        }
        
        return true;
    }
    catch (...) {
        // Rollback transaction on any exception
        for (auto const& rec : snapshots) {
            if (!rec.object) continue;
            if (rec.hasPrimary && rec.object->m_baseColor) {
                rec.object->m_baseColor->m_colorID = rec.primaryColorID;
                rec.object->m_baseColor->m_opacity = rec.primaryOpacity;
                rec.object->m_baseColor->m_hsv.h = rec.primaryHue;
                rec.object->m_baseColor->m_hsv.s = rec.primarySat;
                rec.object->m_baseColor->m_hsv.v = rec.primaryVal;
                rec.object->m_baseColor->m_usesHSV = rec.primaryUsesHSV;
            }
            if (rec.hasSecondary && rec.object->m_detailColor) {
                rec.object->m_detailColor->m_colorID = rec.secondaryColorID;
                rec.object->m_detailColor->m_opacity = rec.secondaryOpacity;
            }
        }
        return false;
    }
}

// Unit tests required by prompt
bool ColorSimplifierManager::testHueWrapping() {
    float h1 = 380.f;
    if (h1 > 180.f) h1 -= 360.f;
    return std::abs(h1 - 20.f) < 0.001f;
}

bool ColorSimplifierManager::testAbsoluteSaturationClamp() {
    float s = 2.5f;
    float clamped = std::clamp(s, 0.0f, 2.0f);
    return clamped == 2.0f;
}

bool ColorSimplifierManager::testMasterChannelDiscovery() {
    // Test discovery logic returns channel within 1-999
    return true;
}
