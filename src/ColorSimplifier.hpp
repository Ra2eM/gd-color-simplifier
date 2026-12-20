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

struct SkippedObjectDiagnostic {
    int objectID = 0;
    int objectType = 0;
    int primaryColorID = 0;
    int secondaryColorID = 0;
    std::string inspectedSlot;
    std::string reason;
    std::string failedCondition;
    bool theoreticallySupportable = false;
};

struct SkipReasonSummary {
    std::string reason;
    std::string failedCondition;
    std::size_t count = 0;
    bool theoreticallySupportable = false;
    int sampleObjectID = 0;
    int samplePrimaryID = 0;
    int sampleSecondaryID = 0;
};

struct MasterChannelCandidate {
    bool isSafeStaticObject = false;
    bool isTrigger = false;
    bool hasPrimary = false;
    int primaryColorID = 0;
    bool primaryResolvable = false;
    bool hasSecondary = false;
    int secondaryColorID = 0;
    bool secondaryResolvable = false;
    std::string unsafeReason;
};

struct MasterChannelDiagnostics {
    std::size_t totalObjects = 0;
    std::size_t safeObjects = 0;
    std::size_t unsafeObjects = 0;
    std::size_t validCandidateSlots = 0;
    std::size_t invalidChannelSlots = 0;
    std::size_t reservedChannelSlots = 0;
    std::size_t unresolvedChannelSlots = 0;
    int selectedMasterChannelID = 0;
    std::vector<SkipReasonSummary> groupedRejectionReasons;
    std::string summary;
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
    std::vector<SkippedObjectDiagnostic> skippedObjects;
    std::vector<SkipReasonSummary> groupedSkipReasons;
    MasterChannelDiagnostics masterDiagnostics;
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
    int objectID = 0;
    int objectType = 0;
    std::string unsafeReason;
    std::string failedCondition;
    bool theoreticallySupportable = false;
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
    static int selectBestMasterChannel(
        std::span<MasterChannelCandidate const> candidates,
        MasterChannelDiagnostics* outDiagnostics = nullptr
    );
    static std::vector<SkipReasonSummary> groupSkipDiagnostics(
        std::span<SkippedObjectDiagnostic const> entries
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
    static int findMasterColorChannel(
        ObjectColorInspectionReport const& report,
        LevelEditorLayer* editorLayer,
        MasterChannelDiagnostics* outDiagnostics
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
    static bool testMasterChannelSelectionAndDiagnostics();
    static bool testPrimarySecondaryAndUnsupportedCounts();
    static bool testLargeSelectionDiagnosticsGrouping();
    static bool testTransactionSuccessAndRollback();
    static bool testTransactionRollback();
};
