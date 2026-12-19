#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

class GameObject;

enum class ColorClassification : std::uint16_t {
    StaticColor = 1 << 0,
    PrimaryColor = 1 << 1,
    SecondaryColor = 1 << 2,
    ChannelDependent = 1 << 3,
    HSVAdjusted = 1 << 4,
    CopiedColor = 1 << 5,
    TriggerDependent = 1 << 6,
    SpecialHandling = 1 << 7,
    Unsupported = 1 << 8,
    Animated = 1 << 9,
};

struct HSVSnapshot {
    float hue = 0.f;
    float saturation = 1.f;
    float value = 1.f;
    bool absoluteSaturation = false;
    bool absoluteBrightness = false;
    bool adjusted = false;
};

struct RGBSnapshot {
    std::uint8_t red = 255;
    std::uint8_t green = 255;
    std::uint8_t blue = 255;
};

struct ColorSlotSnapshot {
    bool present = false;
    int colorID = 0;
    int defaultColorID = 0;
    int effectiveColorID = 0;
    float opacity = 1.f;
    float baseOpacity = 1.f;
    HSVSnapshot hsv;
    bool usesHSV = false;
    bool usesCustomBlend = false;
    RGBSnapshot customColor;
};

struct ColorCopyRelationship {
    int triggerObjectID = 0;
    int targetColorID = 0;
    int sourceColorID = 0;
    bool copiesOpacity = false;
    float targetOpacity = 1.f;
    float duration = 0.f;
};

struct TriggerColorSnapshot {
    bool present = false;
    int triggerObjectID = 0;
    int targetColorID = 0;
    int rawTargetID = 0;
    bool targetColorResolved = false;
    int sourceColorID = 0;
    bool copiesOpacity = false;
    float opacity = 1.f;
    RGBSnapshot targetColor;
    float duration = 0.f;
    float fadeInDuration = 0.f;
    float holdDuration = 0.f;
    float fadeOutDuration = 0.f;
    int pulseMode = 0;
    int pulseTargetType = 0;
    HSVSnapshot hsv;
    bool usesPlayerColor1 = false;
    bool usesPlayerColor2 = false;
    bool usesBlending = false;
    bool legacyHSV = false;
    bool pulseMainOnly = false;
    bool pulseDetailOnly = false;
    bool pulseExclusive = false;
    bool animated = false;
};

struct GroupTriggerSnapshot {
    int triggerObjectID = 0;
    int targetGroupID = 0;
    float opacity = 1.f;
    float duration = 0.f;
};

struct GradientTriggerSnapshot {
    int triggerObjectID = 0;
    int gradientID = 0;
    std::array<int, 4> colorChannelIDs{};
    int blendingLayer = 0;
    int blendingMode = 0;
    bool vertexMode = false;
    bool disabled = false;
    bool disabledAll = false;
    float previewOpacity = 1.f;
};

struct ObjectColorInspection {
    // Non-owning; valid only while the current editor callback is running.
    GameObject const* object = nullptr;
    int objectID = 0;
    int objectType = 0;
    std::uint16_t classificationFlags = 0;
    ColorSlotSnapshot primary;
    ColorSlotSnapshot secondary;
    TriggerColorSnapshot trigger;
    std::vector<TriggerColorSnapshot> relatedColorTriggers;
    std::vector<GroupTriggerSnapshot> relatedGroupTriggers;
    std::vector<GradientTriggerSnapshot> relatedGradientTriggers;
    std::vector<short> groupIDs;
    std::vector<short> colorGroupIDs;
    std::vector<short> opacityGroupIDs;
    std::vector<ColorCopyRelationship> copyRelationships;
    float opacityMod = 1.f;
    float secondaryOpacityMod = 1.f;
    short customColorType = 0;
    bool customSpriteColor = false;
    bool baseUsesHSV = false;
    bool detailUsesHSV = false;
    bool maybeNotColorable = false;
    bool solidColorBlock = false;
    bool customGlowColor = false;
    bool glowColorUsesLightBackground = false;
    bool cannotColorGlow = false;
    bool hasCustomChild = false;
    bool hasAnimatedChild = false;
    bool particleUsesObjectColor = false;
    bool safeForFutureSimplification = false;
    std::vector<std::string> reasons;
};

struct ObjectColorInspectionReport {
    bool readable = false;
    std::size_t totalSelected = 0;
    std::size_t inspected = 0;
    std::size_t invalidReferences = 0;
    std::size_t withPrimaryColor = 0;
    std::size_t withSecondaryColor = 0;
    std::size_t channelDependent = 0;
    std::size_t hsvAdjusted = 0;
    std::size_t requiresSpecialHandling = 0;
    std::size_t unsupported = 0;
    std::vector<ObjectColorInspection> objects;
};

ObjectColorInspectionReport inspectObjectColors(
    std::span<GameObject const* const> selectedObjects,
    std::span<GameObject const* const> levelObjects
);
