#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <span>

class GameObject;
class LevelEditorLayer;
class EditorUI;

struct ColorSimplificationPlan {
    bool valid = false;
    int masterChannelID = 0;
    std::size_t supportedPrimaryCount = 0;
    std::size_t supportedSecondaryCount = 0;
    std::size_t unsupportedCount = 0;
    std::vector<std::string> skipReasons;
    std::string summaryMessage;
};

struct ObjectColorSnapshotRecord {
    GameObject* object = nullptr;
    int primaryColorID = 0;
    int secondaryColorID = 0;
    float primaryOpacity = 1.f;
    float secondaryOpacity = 1.f;
    bool hasPrimary = false;
    bool hasSecondary = false;
    // HSV and blend states
    float primaryHue = 0.f;
    float primarySat = 1.f;
    float primaryVal = 1.f;
    bool primaryAbsSat = false;
    bool primaryAbsVal = false;
    bool primaryUsesHSV = false;
};

class ColorSimplifierManager {
public:
    static int findMasterColorChannel(std::span<GameObject const* const> levelObjects);
    static ColorSimplificationPlan planSimplification(
        std::span<GameObject const* const> selectedObjects,
        std::span<GameObject const* const> levelObjects
    );
    static bool executeSimplification(
        EditorUI* editorUI,
        LevelEditorLayer* editorLayer,
        std::span<GameObject*> selectedObjects,
        std::span<GameObject const* const> levelObjects,
        int masterChannelID
    );
    
    // Unit test helpers
    static bool testHueWrapping();
    static bool testAbsoluteSaturationClamp();
    static bool testMasterChannelDiscovery();
};
