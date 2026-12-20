#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <span>
#include <optional>

class GameObject;
class LevelEditorLayer;
class EditorUI;
struct ObjectColorInspectionReport;

struct RGBColor {
    float r = 1.0f; // 0.0 - 1.0
    float g = 1.0f;
    float b = 1.0f;
};

struct HSVColor {
    float h = 0.0f; // -180.0 to 180.0
    float s = 1.0f; // 0.0 - 2.0 (Geode range)
    float v = 1.0f; // 0.0 - 2.0 (Geode range)
    bool absoluteSaturation = false;
    bool absoluteBrightness = false;
};

struct ColorSimplificationPlan {
    bool valid = false;
    int masterChannelID = 0;
    std::size_t supportedPrimaryCount = 0;
    std::size_t supportedSecondaryCount = 0;
    std::size_t unsupportedObjectCount = 0;
    std::size_t skippedSlotCount = 0;
    std::size_t unsupportedCount = 0;
    std::vector<std::string> skipReasons;
    std::string summaryMessage;
};

struct SlotModifier {
    HSVColor hsv{};
    bool usesHSV = true;
};

struct ColorSlotRef {
    int* colorID = nullptr;
    float* opacity = nullptr;
    float* h = nullptr;
    float* s = nullptr;
    float* v = nullptr;
    bool* absSat = nullptr;
    bool* absVal = nullptr;
    bool* usesHSV = nullptr;
};

struct ColorSlotMutation {
    ColorSlotRef target{};
    int newColorID = 0;
    HSVColor newHSV{};
    bool newUsesHSV = true;
};

struct PureSlotEvaluation {
    bool isSafeObject = false;
    bool isTrigger = false;
    bool hasPrimary = false;
    int primaryColorID = 0;
    bool primaryUsesHSV = false;
    HSVColor primaryHSV{};
    std::optional<RGBColor> primarySourceRGB;
    bool hasSecondary = false;
    int secondaryColorID = 0;
    bool secondaryUsesHSV = false;
    HSVColor secondaryHSV{};
    std::optional<RGBColor> secondarySourceRGB;
};

struct ObjectColorSnapshotRecord {
    GameObject* object = nullptr;
    int primaryColorID = 0;
    int secondaryColorID = 0;
    float primaryOpacity = 1.f;
    float secondaryOpacity = 1.f;
    bool hasPrimary = false;
    bool hasSecondary = false;
    float primaryHue = 0.f;
    float primarySat = 1.f;
    float primaryVal = 1.f;
    bool primaryAbsSat = false;
    bool primaryAbsVal = false;
    bool primaryUsesHSV = false;
    float secondaryHue = 0.f;
    float secondarySat = 1.f;
    float secondaryVal = 1.f;
    bool secondaryAbsSat = false;
    bool secondaryAbsVal = false;
    bool secondaryUsesHSV = false;
};

class ColorSimplifierManager {
public:
    using ColorTransformFn = RGBColor (*)(RGBColor const&, HSVColor const&);

    // Core Mathematical Color Conversion & GD Transformation
    static HSVColor rgbToHSV(RGBColor const& rgb);
    static RGBColor hsvToRGB(HSVColor const& hsv);
    static float normalizeHue(float hue);
    static bool sameRenderedRGB(RGBColor const& a, RGBColor const& b);
    static bool isValidMasterChannelID(int colorID);
    static RGBColor applyGDHSV(RGBColor const& baseRGB, HSVColor const& modifier);
    static HSVColor calculatePreservedHSV(
        HSVColor const& originalHSV,
        RGBColor const& originalChannelRGB,
        RGBColor const& masterChannelRGB
    );
    static std::optional<SlotModifier> computePreservedModifier(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceRGB,
        RGBColor const& masterRGB,
        ColorTransformFn transformFn
    );
    static std::optional<SlotModifier> computePreservedModifier(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceRGB,
        RGBColor const& masterRGB
    );
    static ColorSimplificationPlan planPureSlots(
        std::span<PureSlotEvaluation const> evaluations,
        int masterChannelID,
        std::optional<RGBColor> masterRGB,
        ColorTransformFn transformFn
    );
    static bool executeSlotTransaction(
        std::span<ColorSlotRef const> snapshotTargets,
        std::span<ColorSlotMutation const> mutations
    );
    static std::optional<RGBColor> resolveChannelRGB(int colorID, LevelEditorLayer* editorLayer);

    // Master Channel Discovery & Planning (No obsolete overload)
    static int findMasterColorChannel(
        ObjectColorInspectionReport const& report,
        LevelEditorLayer* editorLayer
    );
    static ColorSimplificationPlan planSimplification(
        std::span<GameObject const* const> selectedObjects,
        std::span<GameObject const* const> levelObjects,
        LevelEditorLayer* editorLayer
    );

    // Transaction & Rollback Execution with Inspection Enforcement
    static bool executeSimplification(
        EditorUI* editorUI,
        LevelEditorLayer* editorLayer,
        std::span<GameObject*> selectedObjects,
        std::span<GameObject const* const> levelObjects,
        int masterChannelID
    );

    // Comprehensive Production Unit Tests
    static bool runAllUnitTests();
    static bool testHueWrapping();
    static bool testAchromaticHandling();
    static bool testAbsoluteSaturationClamp();
    static bool testRGBToHSVConversion();
    static bool testHSVCompensationAdditive();
    static bool testHSVCompensationRelative();
    static bool testHSVCompensationOverride();
    static bool testHSVDisabledAndEnabledSlots();
    static bool testNonReproducibleColorsSkipped();
    static bool testMasterChannelValidation();
    static bool testPrimarySecondaryAndUnsupportedCounts();
    static bool testTransactionRollback();
};
