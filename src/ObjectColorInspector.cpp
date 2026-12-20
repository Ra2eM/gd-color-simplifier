#include "ObjectColorInspector.hpp"

#include <Geode/Enums.hpp>
#include <Geode/ObjectIDs.hpp>
#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/GradientTriggerObject.hpp>
#include <Geode/binding/GJSpriteColor.hpp>

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

using ClassificationFlags = std::uint16_t;

constexpr ClassificationFlags flag(ColorClassification classification) {
    return static_cast<ClassificationFlags>(classification);
}

void addClassification(ObjectColorInspection& inspection, ColorClassification classification) {
    inspection.classificationFlags |= flag(classification);
}

bool hasClassification(
    ObjectColorInspection const& inspection,
    ColorClassification classification
) {
    return (inspection.classificationFlags & flag(classification)) != 0;
}

bool hasHSVAdjustment(cocos2d::ccHSVValue const& hsv) {
    return hsv.h != 0.f || hsv.s != 1.f || hsv.v != 1.f ||
        hsv.absoluteSaturation || hsv.absoluteBrightness;
}

HSVSnapshot snapshotHSV(cocos2d::ccHSVValue const& hsv) {
    return {
        .hue = hsv.h,
        .saturation = hsv.s,
        .value = hsv.v,
        .absoluteSaturation = hsv.absoluteSaturation,
        .absoluteBrightness = hsv.absoluteBrightness,
        .adjusted = hasHSVAdjustment(hsv),
    };
}

ColorSlotSnapshot snapshotColorSlot(GJSpriteColor* color) {
    ColorSlotSnapshot snapshot;
    if (!color) {
        return snapshot;
    }

    snapshot.present = true;
    snapshot.colorID = color->m_colorID;
    snapshot.defaultColorID = color->m_defaultColorID;
    snapshot.effectiveColorID = color->getColorMode();
    snapshot.opacity = color->m_opacity;
    snapshot.baseOpacity = color->m_baseOpacity;
    snapshot.hsv = snapshotHSV(color->m_hsv);
    snapshot.usesHSV = color->m_usesHSV;
    snapshot.usesCustomBlend = color->m_usesCustomBlend;
    snapshot.customColor = {
        .red = color->m_customColor.r,
        .green = color->m_customColor.g,
        .blue = color->m_customColor.b,
    };
    return snapshot;
}

bool isLegacyColorTrigger(int objectID) {
    return objectID == ObjectID::LegacyBackgroundTrigger ||
        objectID == ObjectID::LegacyGroundTrigger ||
        objectID == ObjectID::LegacyObjColorTrigger ||
        objectID == ObjectID::Legacy3DLTrigger ||
        objectID == ObjectID::LegacyGround2Trigger ||
        objectID == ObjectID::LegacyLineTrigger2;
}

bool isChannelColorTrigger(GameObject const& object) {
    return object.m_isColorTrigger || isLegacyColorTrigger(object.m_objectID) ||
        object.m_objectID == ObjectID::ColorTrigger;
}

bool isPulseTrigger(GameObject const& object) {
    return object.m_objectID == ObjectID::PulseTrigger;
}

int resolveLegacyColorChannelTrigger(int objectID) {
    switch (objectID) {
        case ObjectID::LegacyColor1Trigger:
            return 1;
        case ObjectID::LegacyColor2Trigger:
            return 2;
        case ObjectID::LegacyColor3Trigger:
            return 3;
        case ObjectID::LegacyColor4Trigger:
            return 4;
        default:
            return 0;
    }
}

bool isUnresolvedColorTrigger(GameObject const& object) {
    return object.m_objectID == ObjectID::AreaTintTrigger ||
        object.m_objectID == ObjectID::EditAreaTintTrigger ||
        object.m_objectID == ObjectID::EnterTintTrigger;
}

int resolveColorTriggerTarget(EffectGameObject const& trigger) {
    switch (trigger.m_objectID) {
        case ObjectID::LegacyBackgroundTrigger:
            return static_cast<int>(GJColorIndex::BG);
        case ObjectID::LegacyGroundTrigger:
            return static_cast<int>(GJColorIndex::G1);
        case ObjectID::LegacyObjColorTrigger:
            return static_cast<int>(GJColorIndex::Obj);
        case ObjectID::Legacy3DLTrigger:
            return static_cast<int>(GJColorIndex::TDL);
        case ObjectID::LegacyGround2Trigger:
            return static_cast<int>(GJColorIndex::G2);
        case ObjectID::LegacyLineTrigger2:
            return static_cast<int>(GJColorIndex::L);
        default:
            return trigger.m_targetColor;
    }
}

struct ChannelTrigger {
    TriggerColorSnapshot snapshot;
};

struct GroupTrigger {
    GroupTriggerSnapshot snapshot;
};

using ChannelTriggerMap = std::unordered_map<int, std::vector<ChannelTrigger>>;

void addReason(ObjectColorInspection& inspection, std::string reason) {
    if (std::find(
            inspection.reasons.begin(),
            inspection.reasons.end(),
            reason
        ) == inspection.reasons.end()) {
        inspection.reasons.push_back(std::move(reason));
    }
    addClassification(inspection, ColorClassification::Unsupported);
    addClassification(inspection, ColorClassification::SpecialHandling);
}

void addSpecialReason(ObjectColorInspection& inspection, std::string reason) {
    if (std::find(
            inspection.reasons.begin(),
            inspection.reasons.end(),
            reason
        ) == inspection.reasons.end()) {
        inspection.reasons.push_back(std::move(reason));
    }
    addClassification(inspection, ColorClassification::SpecialHandling);
}

void readGroups(
    std::array<short, 10>* groups,
    short count,
    std::vector<short>& result,
    ObjectColorInspection& inspection,
    char const* description
) {
    if (count < 0 || count > 10 || (count > 0 && !groups)) {
        addReason(inspection, std::string("Could not read ") + description + ".");
        return;
    }

    if (!groups) {
        return;
    }

    result.reserve(static_cast<std::size_t>(count));
    for (short index = 0; index < count; ++index) {
        result.push_back((*groups)[static_cast<std::size_t>(index)]);
    }
}

bool hasGroup(GameObject const& object, int targetGroupID) {
    if (!object.m_groups || object.m_groupCount <= 0 || object.m_groupCount > 10) {
        return false;
    }

    for (short index = 0; index < object.m_groupCount; ++index) {
        if ((*object.m_groups)[static_cast<std::size_t>(index)] == targetGroupID) {
            return true;
        }
    }
    return false;
}

bool isPlayerColor(int colorID) {
    return colorID == static_cast<int>(GJColorIndex::P1) ||
        colorID == static_cast<int>(GJColorIndex::P2);
}

void appendCopyRelationship(
    ObjectColorInspection& inspection,
    ColorCopyRelationship const& relationship
) {
    auto const duplicate = std::find_if(
        inspection.copyRelationships.begin(),
        inspection.copyRelationships.end(),
        [&relationship](ColorCopyRelationship const& existing) {
            return existing.triggerObjectID == relationship.triggerObjectID &&
                existing.targetColorID == relationship.targetColorID &&
                existing.sourceColorID == relationship.sourceColorID;
        }
    );
    if (duplicate == inspection.copyRelationships.end()) {
        inspection.copyRelationships.push_back(relationship);
    }
}

TriggerColorSnapshot snapshotTrigger(
    EffectGameObject const& trigger,
    int targetColorID,
    bool targetColorResolved
) {
    auto const isPulse = trigger.m_objectID == ObjectID::PulseTrigger;
    return {
        .present = true,
        .triggerObjectID = trigger.m_objectID,
        .targetColorID = targetColorID,
        .rawTargetID = trigger.m_targetColor,
        .targetColorResolved = targetColorResolved,
        .sourceColorID = trigger.m_copyColorID,
        .copiesOpacity = trigger.m_copyOpacity,
        .opacity = trigger.m_opacity,
        .targetColor = {
            .red = trigger.m_triggerTargetColor.r,
            .green = trigger.m_triggerTargetColor.g,
            .blue = trigger.m_triggerTargetColor.b,
        },
        .duration = trigger.m_duration,
        .fadeInDuration = trigger.m_fadeInDuration,
        .holdDuration = trigger.m_holdDuration,
        .fadeOutDuration = trigger.m_fadeOutDuration,
        .pulseMode = trigger.m_pulseMode,
        .pulseTargetType = trigger.m_pulseTargetType,
        .hsv = snapshotHSV(trigger.m_hsvValue),
        .usesPlayerColor1 = trigger.m_usesPlayerColor1,
        .usesPlayerColor2 = trigger.m_usesPlayerColor2,
        .usesBlending = trigger.m_usesBlending,
        .legacyHSV = trigger.m_legacyHSV,
        .pulseMainOnly = trigger.m_pulseMainOnly,
        .pulseDetailOnly = trigger.m_pulseDetailOnly,
        .pulseExclusive = trigger.m_pulseExclusive,
        .animated = isPulse || trigger.m_duration > 0.f ||
            trigger.m_fadeInDuration > 0.f || trigger.m_holdDuration > 0.f ||
            trigger.m_fadeOutDuration > 0.f,
    };
}

void appendRelatedTrigger(
    ObjectColorInspection& inspection,
    TriggerColorSnapshot const& trigger
) {
    auto const duplicate = std::find_if(
        inspection.relatedColorTriggers.begin(),
        inspection.relatedColorTriggers.end(),
        [&trigger](TriggerColorSnapshot const& existing) {
            return existing.triggerObjectID == trigger.triggerObjectID &&
                existing.targetColorID == trigger.targetColorID;
        }
    );
    if (duplicate == inspection.relatedColorTriggers.end()) {
        inspection.relatedColorTriggers.push_back(trigger);
    }
}

void classifyColorSlot(
    ColorSlotSnapshot const& slot,
    ObjectColorInspection& inspection,
    ChannelTriggerMap const& channelTriggers
) {
    if (!slot.present) {
        return;
    }

    if (slot.effectiveColorID > 0) {
        addClassification(inspection, ColorClassification::ChannelDependent);
    }

    if (slot.hsv.adjusted || slot.usesHSV) {
        addClassification(inspection, ColorClassification::HSVAdjusted);
    }

    if (slot.usesCustomBlend) {
        addSpecialReason(inspection, "Uses custom color blending.");
    }

    if (slot.effectiveColorID < 0) {
        addReason(inspection, "Has an invalid color channel reference.");
        return;
    }

    if (slot.effectiveColorID == 0 && slot.colorID == 0 && slot.defaultColorID == 0) {
        addReason(inspection, "Has no resolvable color channel or default color.");
        return;
    }

    if (isPlayerColor(slot.effectiveColorID)) {
        addSpecialReason(inspection, "Uses a player color channel.");
    }

    auto const triggers = channelTriggers.find(slot.effectiveColorID);
    if (triggers != channelTriggers.end()) {
        addClassification(inspection, ColorClassification::TriggerDependent);
        addClassification(inspection, ColorClassification::SpecialHandling);
        addSpecialReason(inspection, "Color channel is targeted by a level trigger.");
        for (auto const& trigger : triggers->second) {
            appendRelatedTrigger(inspection, trigger.snapshot);
            if (trigger.snapshot.hsv.adjusted || trigger.snapshot.legacyHSV) {
                addClassification(inspection, ColorClassification::HSVAdjusted);
            }
            if (trigger.snapshot.animated) {
                addClassification(inspection, ColorClassification::Animated);
            }
            if (trigger.snapshot.sourceColorID != 0) {
                addClassification(inspection, ColorClassification::CopiedColor);
                appendCopyRelationship(
                    inspection,
                    {
                        .triggerObjectID = trigger.snapshot.triggerObjectID,
                        .targetColorID = trigger.snapshot.targetColorID,
                        .sourceColorID = trigger.snapshot.sourceColorID,
                        .copiesOpacity = trigger.snapshot.copiesOpacity,
                        .targetOpacity = trigger.snapshot.opacity,
                        .duration = trigger.snapshot.duration,
                    }
                );
            }
            if (trigger.snapshot.usesPlayerColor1 || trigger.snapshot.usesPlayerColor2) {
                addSpecialReason(inspection, "Color trigger uses a player color.");
            }
            if (trigger.snapshot.usesBlending) {
                addSpecialReason(inspection, "Color trigger uses blending.");
            }
            if (trigger.snapshot.legacyHSV) {
                addSpecialReason(inspection, "Color trigger uses legacy HSV behavior.");
            }
        }
    }
}

void inspectSelectedTrigger(
    GameObject const& object,
    ObjectColorInspection& inspection
) {
    if (object.m_classType != GameObjectClassType::Effect ||
        (!isChannelColorTrigger(object) && !isPulseTrigger(object))) {
        return;
    }

    auto const& effect = static_cast<EffectGameObject const&>(object);
    auto const isPulse = isPulseTrigger(object);
    inspection.trigger = snapshotTrigger(
        effect,
        isPulse ? 0 : resolveColorTriggerTarget(effect),
        !isPulse
    );

    if (!isPulse && effect.m_copyColorID != 0) {
        addClassification(inspection, ColorClassification::CopiedColor);
        appendCopyRelationship(
            inspection,
            {
                .triggerObjectID = object.m_objectID,
                .targetColorID = inspection.trigger.targetColorID,
                .sourceColorID = effect.m_copyColorID,
                .copiesOpacity = effect.m_copyOpacity,
                .targetOpacity = effect.m_opacity,
                .duration = effect.m_duration,
            }
        );
    }

    if (inspection.trigger.hsv.adjusted || inspection.trigger.legacyHSV) {
        addClassification(inspection, ColorClassification::HSVAdjusted);
    }
    if (inspection.trigger.animated) {
        addClassification(inspection, ColorClassification::Animated);
    }
    if (inspection.trigger.usesPlayerColor1 || inspection.trigger.usesPlayerColor2) {
        addSpecialReason(inspection, "Color trigger uses a player color.");
    }
    if (inspection.trigger.usesBlending) {
        addSpecialReason(inspection, "Color trigger uses blending.");
    }
    if (inspection.trigger.legacyHSV) {
        addSpecialReason(inspection, "Color trigger uses legacy HSV behavior.");
    }
}

void applyGroupTriggers(
    ObjectColorInspection& inspection,
    std::vector<GroupTrigger> const& groupTriggers
) {
    if (!inspection.object) {
        return;
    }

    for (auto const& trigger : groupTriggers) {
        if (!hasGroup(*inspection.object, trigger.snapshot.targetGroupID)) {
            continue;
        }
        inspection.relatedGroupTriggers.push_back(trigger.snapshot);
        addClassification(inspection, ColorClassification::TriggerDependent);
        addSpecialReason(
            inspection,
            trigger.snapshot.triggerObjectID == ObjectID::AlphaTrigger
                ? "Opacity is affected by a group-targeted alpha trigger."
                : "Color is affected by a group-targeted invert-color trigger."
        );
    }
}

void countInspection(
    ObjectColorInspectionReport& report,
    ObjectColorInspection const& inspection
) {
    if (hasClassification(inspection, ColorClassification::PrimaryColor)) {
        ++report.withPrimaryColor;
    }
    if (hasClassification(inspection, ColorClassification::SecondaryColor)) {
        ++report.withSecondaryColor;
    }
    if (hasClassification(inspection, ColorClassification::ChannelDependent)) {
        ++report.channelDependent;
    }
    if (hasClassification(inspection, ColorClassification::HSVAdjusted)) {
        ++report.hsvAdjusted;
    }
    if (hasClassification(inspection, ColorClassification::SpecialHandling)) {
        ++report.requiresSpecialHandling;
    }
    if (hasClassification(inspection, ColorClassification::Unsupported)) {
        ++report.unsupported;
    }
}

} // namespace

ObjectColorInspectionReport inspectObjectColors(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects
) {
    ObjectColorInspectionReport report;
    report.totalSelected = selectedObjects.size();
    report.objects.reserve(selectedObjects.size());

    std::unordered_set<GameObject const*> knownObjects;
    knownObjects.reserve(levelObjects.size());
    for (auto const* object : levelObjects) {
        if (object) {
            knownObjects.insert(object);
        }
    }

    ChannelTriggerMap channelTriggers;
    std::vector<GroupTrigger> groupTriggers;
    std::vector<GroupTrigger> pulseGroupTriggers;
    std::vector<GradientTriggerSnapshot> gradientTriggers;
    bool hasUnresolvedPulseTrigger = false;
    bool hasUnresolvedColorTrigger = false;
    for (auto const* object : levelObjects) {
        if (!object) {
            continue;
        }

        if (object->m_objectID == ObjectID::GradientTrigger) {
            auto const& gradient = static_cast<GradientTriggerObject const&>(*object);
            gradientTriggers.push_back({
                .triggerObjectID = object->m_objectID,
                .gradientID = gradient.m_gradientID,
                .colorChannelIDs = {
                    gradient.m_upBottomLeftID,
                    gradient.m_downBottomRightID,
                    gradient.m_leftTopLeftID,
                    gradient.m_rightTopRightID,
                },
                .blendingLayer = gradient.m_blendingLayer,
                .blendingMode = gradient.m_blendingMode,
                .vertexMode = gradient.m_vertexMode,
                .disabled = gradient.m_disable,
                .disabledAll = gradient.m_disableAll,
                .previewOpacity = gradient.m_previewOpacity,
            });
        }

        if (int const legacyChannel = resolveLegacyColorChannelTrigger(object->m_objectID); legacyChannel > 0) {
            TriggerColorSnapshot snap;
            snap.present = true;
            snap.triggerObjectID = object->m_objectID;
            snap.targetColorID = legacyChannel;
            snap.rawTargetID = legacyChannel;
            snap.targetColorResolved = true;
            channelTriggers[legacyChannel].push_back({ .snapshot = snap });
        }
        else if (isUnresolvedColorTrigger(*object)) {
            hasUnresolvedColorTrigger = true;
        }
        if (object->m_classType != GameObjectClassType::Effect) {
            continue;
        }

        auto const& effect = static_cast<EffectGameObject const&>(*object);
        if (isChannelColorTrigger(*object)) {
            auto const targetColorID = resolveColorTriggerTarget(effect);
            ChannelTrigger trigger{
                .snapshot = snapshotTrigger(effect, targetColorID, true),
            };
            channelTriggers[targetColorID].push_back(trigger);
        }
        else if (isPulseTrigger(*object)) {
            if (effect.m_pulseTargetType == 0) {
                bool resolvedChannel = false;
                if (effect.m_targetGroupID > 0) {
                    channelTriggers[effect.m_targetGroupID].push_back({
                        .snapshot = snapshotTrigger(effect, effect.m_targetGroupID, true),
                    });
                    resolvedChannel = true;
                }
                if (effect.m_targetColor > 0 && effect.m_targetColor != effect.m_targetGroupID) {
                    channelTriggers[effect.m_targetColor].push_back({
                        .snapshot = snapshotTrigger(effect, effect.m_targetColor, true),
                    });
                    resolvedChannel = true;
                }
                if (!resolvedChannel) {
                    hasUnresolvedPulseTrigger = true;
                }
            }
            else if (effect.m_pulseTargetType == 1 && effect.m_targetGroupID > 0) {
                pulseGroupTriggers.push_back({
                    {
                        .triggerObjectID = object->m_objectID,
                        .targetGroupID = effect.m_targetGroupID,
                        .opacity = effect.m_opacity,
                        .duration = effect.m_duration,
                    }
                });
            }
            else {
                hasUnresolvedPulseTrigger = true;
            }
        }
        else if (object->m_objectID == ObjectID::AlphaTrigger ||
            object->m_objectID == ObjectID::InvertColorTrigger) {
            groupTriggers.push_back({
                {
                    .triggerObjectID = object->m_objectID,
                    .targetGroupID = effect.m_targetGroupID,
                    .opacity = effect.m_opacity,
                    .duration = effect.m_duration,
                }
            });
        }
    }

    report.readable = true;
    for (auto const* object : selectedObjects) {
        if (!object || !knownObjects.contains(object)) {
            ++report.invalidReferences;
            continue;
        }

        ObjectColorInspection inspection;
        inspection.object = object;
        inspection.objectID = object->m_objectID;
        inspection.objectType = static_cast<int>(object->m_objectType);
        inspection.primary = snapshotColorSlot(object->m_baseColor);
        inspection.secondary = snapshotColorSlot(object->m_detailColor);
        inspection.opacityMod = object->m_opacityMod;
        inspection.secondaryOpacityMod = object->m_opacityMod2;
        inspection.customColorType = object->m_customColorType;
        inspection.customSpriteColor = object->m_customSpriteColor;
        inspection.baseUsesHSV = object->m_baseUsesHSV;
        inspection.detailUsesHSV = object->m_detailUsesHSV;
        inspection.maybeNotColorable = object->m_maybeNotColorable;
        inspection.solidColorBlock = object->m_isSolidColorBlock;
        inspection.customGlowColor = object->m_customGlowColor;
        inspection.glowColorUsesLightBackground = object->m_glowColorIsLBG;
        inspection.cannotColorGlow = object->m_cantColorGlow;
        inspection.hasCustomChild = object->m_hasCustomChild;
        inspection.hasAnimatedChild = object->m_hasAnimatedChild;
        inspection.particleUsesObjectColor = object->m_particleUseObjectColor;

        if (object->m_classType == GameObjectClassType::Animated ||
            inspection.hasAnimatedChild) {
            addClassification(inspection, ColorClassification::Animated);
        }

        if (inspection.primary.present) {
            addClassification(inspection, ColorClassification::PrimaryColor);
            classifyColorSlot(inspection.primary, inspection, channelTriggers);
        }
        else {
            addReason(inspection, "Primary color configuration is unavailable.");
        }

        if (inspection.secondary.present) {
            addClassification(inspection, ColorClassification::SecondaryColor);
            classifyColorSlot(inspection.secondary, inspection, channelTriggers);
        }
        else if (object->m_colorSprite) {
            addReason(inspection, "Secondary color sprite has no color configuration.");
        }

        if (inspection.baseUsesHSV || inspection.detailUsesHSV) {
            addClassification(inspection, ColorClassification::HSVAdjusted);
            if ((inspection.baseUsesHSV && !inspection.primary.present) ||
                (inspection.detailUsesHSV && !inspection.secondary.present)) {
                addReason(inspection, "HSV state exists without a matching color configuration.");
            }
        }

        readGroups(
            object->m_groups,
            object->m_groupCount,
            inspection.groupIDs,
            inspection,
            "object group references"
        );
        readGroups(
            object->m_colorGroups,
            object->m_colorGroupCount,
            inspection.colorGroupIDs,
            inspection,
            "color group references"
        );
        readGroups(
            object->m_opacityGroups,
            object->m_opacityGroupCount,
            inspection.opacityGroupIDs,
            inspection,
            "opacity group references"
        );

        if (inspection.colorGroupIDs.size() != 0) {
            addClassification(inspection, ColorClassification::TriggerDependent);
            addSpecialReason(inspection, "Uses color groups requiring special handling.");
        }
        if (inspection.opacityGroupIDs.size() != 0) {
            addClassification(inspection, ColorClassification::TriggerDependent);
            addSpecialReason(inspection, "Uses opacity groups requiring special handling.");
        }

        if (inspection.customColorType != 0 || inspection.customSpriteColor) {
            addSpecialReason(inspection, "Uses a custom sprite color configuration.");
        }
        if (object->m_baseOrDetailBlending) {
            addSpecialReason(inspection, "Uses base/detail color blending.");
        }
        if (inspection.maybeNotColorable) {
            addSpecialReason(inspection, "Uses a special or non-colorable object configuration.");
        }
        if (inspection.customGlowColor || inspection.glowColorUsesLightBackground) {
            addSpecialReason(inspection, "Uses a special glow color configuration.");
        }
        if (inspection.hasCustomChild || inspection.hasAnimatedChild) {
            addSpecialReason(inspection, "Uses custom or animated child sprites.");
        }
        if (inspection.particleUsesObjectColor) {
            addSpecialReason(inspection, "Uses object color for particle effects.");
        }
        if (object->m_classType != GameObjectClassType::Game) {
            addSpecialReason(
                inspection,
                "Uses a non-standard game object class (classType=" +
                    std::to_string(static_cast<int>(object->m_classType)) + ")."
            );
        }

        if (object->m_isTrigger || object->m_isColorTrigger ||
            isChannelColorTrigger(*object)) {
            addClassification(inspection, ColorClassification::TriggerDependent);
            addSpecialReason(inspection, "Selected object is a trigger.");
        }
        inspectSelectedTrigger(*object, inspection);
        applyGroupTriggers(inspection, groupTriggers);
        if (inspection.object) {
            for (auto const& pulseGroup : pulseGroupTriggers) {
                if (!hasGroup(*inspection.object, pulseGroup.snapshot.targetGroupID)) {
                    continue;
                }
                inspection.relatedGroupTriggers.push_back(pulseGroup.snapshot);
                addClassification(inspection, ColorClassification::TriggerDependent);
                addClassification(inspection, ColorClassification::Animated);
                addSpecialReason(
                    inspection,
                    "Color is affected by a group-targeted pulse trigger."
                );
            }
        }
        for (auto const& gradient : gradientTriggers) {
            if (object->m_objectID == gradient.triggerObjectID) {
                inspection.relatedGradientTriggers.push_back(gradient);
                addSpecialReason(inspection, "Selected object is a gradient trigger.");
                continue;
            }
            auto const affectsPrimary = inspection.primary.present &&
                std::find(
                    gradient.colorChannelIDs.begin(),
                    gradient.colorChannelIDs.end(),
                    inspection.primary.effectiveColorID
                ) != gradient.colorChannelIDs.end();
            auto const affectsSecondary = inspection.secondary.present &&
                std::find(
                    gradient.colorChannelIDs.begin(),
                    gradient.colorChannelIDs.end(),
                    inspection.secondary.effectiveColorID
                ) != gradient.colorChannelIDs.end();
            if (affectsPrimary || affectsSecondary) {
                inspection.relatedGradientTriggers.push_back(gradient);
                addClassification(inspection, ColorClassification::TriggerDependent);
                addSpecialReason(inspection, "Color channel is referenced by a gradient trigger.");
            }
        }
        if (hasUnresolvedPulseTrigger) {
            addClassification(inspection, ColorClassification::TriggerDependent);
            addClassification(inspection, ColorClassification::Animated);
            addSpecialReason(
                inspection,
                "Level contains a pulse trigger whose target semantics are unresolved."
            );
        }
        if (hasUnresolvedColorTrigger) {
            addClassification(inspection, ColorClassification::TriggerDependent);
            addSpecialReason(
                inspection,
                "Level contains a legacy or area tint trigger with unresolved targeting."
            );
        }

        if (inspection.primary.present || inspection.secondary.present) {
            bool const primaryDynamic =
                inspection.primary.present &&
                channelTriggers.contains(inspection.primary.effectiveColorID);
            bool const secondaryDynamic =
                inspection.secondary.present &&
                channelTriggers.contains(inspection.secondary.effectiveColorID);
            if (!primaryDynamic && !secondaryDynamic &&
                !hasClassification(inspection, ColorClassification::SpecialHandling) &&
                !hasClassification(inspection, ColorClassification::Unsupported)) {
                addClassification(inspection, ColorClassification::StaticColor);
            }
        }
        else {
            addReason(inspection, "No supported color configuration was found.");
        }

        inspection.safeForFutureSimplification =
            !hasClassification(inspection, ColorClassification::Unsupported) &&
            !hasClassification(inspection, ColorClassification::SpecialHandling);

        ++report.inspected;
        countInspection(report, inspection);
        report.objects.push_back(std::move(inspection));
    }

    return report;
}
