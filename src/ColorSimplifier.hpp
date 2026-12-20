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
    float s = 1.0f; // 0.0 - 2.0 (relative) or -1.0 - 1.0 (additive/absolute)
    float v = 1.0f; // 0.0 - 2.0 (relative) or -1.0 - 1.0 (additive/absolute)
    bool absoluteSaturation = false;
    bool absoluteBrightness = false;
};

struct SkippedObjectDiagnostic {
    int objectID = 0;
    int objectType = 0;
    int primaryColorID = 0;
    int secondaryColorID = 0;
    std::string inspectedSlot;
    std::optional<HSVColor> originalHSV;
    std::optional<RGBColor> originalRenderedRGB;
    std::optional<HSVColor> calculatedHSV;
    std::optional<RGBColor> resultingRenderedRGB;
    std::string rejectionCategory; // "unsupported-behavior" or "implementation-limitation"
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

struct Channel985Snapshot {
    bool exists = false;
    bool hasTriggerConflict = false;
    std::string triggerConflictDetail;
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t activeR = 255;
    std::uint8_t activeG = 255;
    std::uint8_t activeB = 255;
    float fromOpacity = 1.0f;
    float toOpacity = 1.0f;
    bool blending = false;
    int copyID = 0;
    int playerColor = 0;
};

struct MasterChannel985Status {
    bool valid = false;
    bool exists = false;
    bool needsInitialization = false;
    bool isConflict = false;
    bool hasTriggerConflict = false;
    bool isPureWhite = false;
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    float opacity = 1.0f;
    bool blending = false;
    int copyID = 0;
    int playerColor = 0;
    std::string conflictReason;
    std::string statusMessage;
};

struct ColorSimplificationPlan {
    bool valid = false;
    int masterChannelID = 985;
    RGBColor masterBaseRGB{1.0f, 1.0f, 1.0f};
    MasterChannel985Status masterStatus{};
    std::size_t convertedObjectCount = 0;
    std::size_t skippedObjectCount = 0;
    std::size_t supportedPrimaryCount = 0;
    std::size_t supportedSecondaryCount = 0;
    std::size_t unsupportedObjectCount = 0;
    std::size_t skippedSlotCount = 0;
    std::size_t exactRGBVerificationFailures = 0;
    std::size_t unsupportedCount = 0;
    std::vector<std::string> skipReasons;
    std::vector<SkippedObjectDiagnostic> skippedObjects;
    std::vector<SkipReasonSummary> groupedSkipReasons;
    std::string summaryMessage;
};

struct SlotModifier {
    HSVColor hsv{};
    bool usesHSV = true;
};

struct WhiteCompensationResult {
    std::optional<SlotModifier> modifier;
    std::optional<RGBColor> originalRenderedRGB;
    std::optional<HSVColor> attemptedHSV;
    std::optional<RGBColor> resultingRenderedRGB;
    std::string failureReason;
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
    bool* ownerUsesHSV = nullptr; // GameObject::m_baseUsesHSV or m_detailUsesHSV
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

class ColorSimplifierManager {
public:
    using ColorTransformFn = RGBColor (*)(RGBColor const&, HSVColor const&);

    // Dedicated fixed master channel owned by this mod (single source of truth).
    static constexpr int kMasterChannelID = 985;
    static constexpr std::uint8_t kMasterBaseByte = 255;
    static constexpr RGBColor kMasterBaseRGB{1.0f, 1.0f, 1.0f};

    // Core Mathematical Color Conversion & GD Transformation
    static HSVColor rgbToHSV(RGBColor const& rgb);
    static RGBColor hsvToRGB(HSVColor const& hsv);
    static float normalizeHue(float hue);
    static bool sameRenderedRGB(RGBColor const& a, RGBColor const& b);
    static bool isMasterChannel985(int colorID);
    static RGBColor applyGDHSV(RGBColor const& baseRGB, HSVColor const& modifier);

    // White-based HSV compensation (target: transformColor(WHITE, hsv) == originalRenderedRGB)
    static WhiteCompensationResult computeWhiteBasedCompensation(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceChannelRGB,
        ColorTransformFn transformFn
    );
    static WhiteCompensationResult computeWhiteBasedCompensation(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceChannelRGB
    );
    static std::optional<SlotModifier> computeWhiteBasedModifier(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceChannelRGB,
        ColorTransformFn transformFn
    );
    static std::optional<SlotModifier> computeWhiteBasedModifier(
        bool slotUsesHSV,
        HSVColor const& slotHSV,
        RGBColor const& sourceChannelRGB
    );

    // Fixed Master Channel 985 Validation, Inspection & Serialization Helpers
    static MasterChannel985Status evaluateMasterChannel985(Channel985Snapshot const& snapshot);
    static MasterChannel985Status inspectMasterChannel985(
        std::span<GameObject const* const> levelObjects,
        LevelEditorLayer* editorLayer
    );
    static std::string serializeChannel985Entry();
    static bool parseChannel985Entry(std::string const& entry, Channel985Snapshot& outSnapshot);
    static std::string serializeHSVString(HSVColor const& hsv);
    static bool parseHSVString(std::string const& text, HSVColor& outHSV);

    static std::vector<SkipReasonSummary> groupSkipDiagnostics(
        std::span<SkippedObjectDiagnostic const> entries
    );
    static ColorSimplificationPlan planPureSlots(
        std::span<PureSlotEvaluation const> evaluations,
        MasterChannel985Status const& masterStatus,
        ColorTransformFn transformFn
    );
    static bool executeSlotTransaction(
        std::span<ColorSlotRef const> snapshotTargets,
        std::span<ColorSlotMutation const> mutations
    );
    static std::optional<RGBColor> resolveChannelRGB(int colorID, LevelEditorLayer* editorLayer);

    // Planning & Execution (Always targeting dedicated white master channel 985)
    static ColorSimplificationPlan planSimplification(
        std::span<GameObject const* const> selectedObjects,
        std::span<GameObject const* const> levelObjects,
        LevelEditorLayer* editorLayer
    );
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
    static bool testRGBToHSVConversion();
    static bool testWhiteBasedPrimaryColors();
    static bool testWhiteBasedAchromaticColors();
    static bool testWhiteBasedMultipleColorsInOneBuild();
    static bool testWhiteBasedPrimaryAndSecondarySlots();
    static bool testWhiteBasedWithExistingObjectHSV();
    static bool testWhiteBasedBrightnessAndSaturationExtremes();
    static bool testNonReproducibleColorsSkipped();
    static bool testMasterChannel985ValidationAndConflict();
    static bool testChannel985SerializationAndLevelCopy();
    static bool testActualObjectSlotAssignmentAndHSVSync();
    static bool testDynamicAndTriggerDependentRejected();
    static bool testCopyToNewLevelWithoutSourceChannels();
    static bool testLargeSelectionDiagnosticsGrouping();
    static bool testTransactionSuccessAndRollback();
    static bool testTransactionRollback();
};
