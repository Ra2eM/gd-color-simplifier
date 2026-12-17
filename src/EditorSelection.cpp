#include "EditorSelection.hpp"

#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>

#include <unordered_set>

EditorSelectionSnapshot readEditorSelection(EditorUI* editorUI, LevelEditorLayer* editorLayer) {
    EditorSelectionSnapshot snapshot;
    if (!editorUI || !editorLayer || editorUI->m_editorLayer != editorLayer) {
        return snapshot;
    }

    std::vector<GameObject const*> candidates;
    if (editorUI->m_selectedObject) {
        candidates.push_back(editorUI->m_selectedObject);
    }
    else {
        auto* selectedObjects = editorUI->m_selectedObjects;
        if (!selectedObjects) {
            return snapshot;
        }

        auto const selectedCount = selectedObjects->count();
        candidates.reserve(selectedCount);
        for (unsigned int index = 0; index < selectedCount; ++index) {
            candidates.push_back(
                static_cast<GameObject const*>(selectedObjects->objectAtIndex(index))
            );
        }
    }

    snapshot.readable = true;
    if (candidates.empty()) {
        return snapshot;
    }

    auto* editorObjects = editorLayer->getAllObjects();
    if (!editorObjects) {
        snapshot.readable = false;
        return snapshot;
    }

    // Compare pointer identity before returning entries; never dereference unowned pointers.
    std::unordered_set<GameObject const*> validObjects;
    validObjects.reserve(editorObjects->count());
    for (unsigned int index = 0; index < editorObjects->count(); ++index) {
        auto* object = static_cast<GameObject const*>(editorObjects->objectAtIndex(index));
        if (object) {
            validObjects.insert(object);
        }
    }

    snapshot.objects.reserve(candidates.size());
    for (auto* candidate : candidates) {
        if (!candidate || !validObjects.contains(candidate)) {
            ++snapshot.invalidReferences;
            continue;
        }

        snapshot.objects.push_back(candidate);
    }

    return snapshot;
}
