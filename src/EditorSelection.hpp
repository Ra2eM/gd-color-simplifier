#pragma once

#include <cstddef>
#include <vector>

class EditorUI;
class GameObject;
class LevelEditorLayer;

struct EditorSelectionSnapshot {
    bool readable = false;
    std::vector<GameObject const*> objects;
    std::size_t invalidReferences = 0;
};

EditorSelectionSnapshot readEditorSelection(EditorUI* editorUI, LevelEditorLayer* editorLayer);
