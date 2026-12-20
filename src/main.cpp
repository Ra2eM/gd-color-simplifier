#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/binding/FLAlertLayer.hpp>
#include <Geode/ui/Popup.hpp>

#include "EditorSelection.hpp"
#include "ObjectColorInspector.hpp"
#include "ColorSimplifier.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {

void showSelectionFeedback(
    std::string const& message,
    geode::NotificationIcon icon,
    float duration = geode::NOTIFICATION_DEFAULT_TIME
) {
    auto* notification = geode::Notification::create(message.c_str(), icon, duration);
    if (!notification) {
        geode::log::error("Could not create editor selection notification.");
        return;
    }

    notification->show();
}

}

class $modify(ColorSimplifierEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) {
            return false;
        }

        if (!editorLayer || editorLayer != LevelEditorLayer::get()) {
            log::error("EditorUI initialized without the active level editor layer.");
            return true;
        }

        auto* uiToggleMenu = m_showUIMenu;
        if (!uiToggleMenu) {
            log::error("Could not add Simplify Colors: the editor UI toggle menu is unavailable.");
            return true;
        }

        auto* buttonParent = uiToggleMenu->getParent();
        if (!buttonParent) {
            log::error("Could not add Simplify Colors: the editor UI toggle has no parent.");
            return true;
        }

        auto* toggleButton = m_hideUIBtn;
        if (!toggleButton || !toggleButton->getParent()) {
            log::error("Could not add Simplify Colors: the editor UI toggle button is unavailable.");
            return true;
        }

        auto* buttonSprite = ButtonSprite::create(
            "Simplify Colors",
            150,
            0,
            0.7f,
            true,
            "bigFont.fnt",
            "GJ_button_01.png",
            30.f
        );
        if (!buttonSprite) {
            log::error("Could not create the Simplify Colors button sprite.");
            return true;
        }

        auto* button = CCMenuItemSpriteExtra::create(
            buttonSprite,
            this,
            menu_selector(ColorSimplifierEditorUI::onSimplifyColors)
        );
        auto* buttonMenu = CCMenu::create();
        if (!button || !buttonMenu) {
            log::error("Could not create the Simplify Colors editor menu.");
            return true;
        }

        button->setID("simplify-colors-button"_spr);
        buttonMenu->addChild(button);
        buttonMenu->setID("simplify-colors-menu"_spr);

        auto* toggleParent = toggleButton->getParent();
        auto const toggleBounds = toggleButton->boundingBox();
        auto const anchorPosition = buttonParent->convertToNodeSpace(
            toggleParent->convertToWorldSpace(toggleButton->getPosition())
        );
        auto const anchorMin = buttonParent->convertToNodeSpace(
            toggleParent->convertToWorldSpace(toggleBounds.origin)
        );
        auto const anchorMax = buttonParent->convertToNodeSpace(
            toggleParent->convertToWorldSpace({
                toggleBounds.origin.x + toggleBounds.size.width,
                toggleBounds.origin.y + toggleBounds.size.height
            })
        );
        auto const anchorSize = CCSize{
            std::abs(anchorMax.x - anchorMin.x),
            std::abs(anchorMax.y - anchorMin.y)
        };
        auto const buttonSize = button->getContentSize();
        auto const parentSize = buttonParent->getContentSize();
        constexpr float margin = 8.f;
        constexpr float gap = 6.f;

        if (anchorSize.width <= 0.f || buttonSize.width <= 0.f || buttonSize.height <= 0.f ||
            parentSize.width <= 0.f || parentSize.height <= 0.f) {
            log::error("Could not position Simplify Colors: editor UI dimensions are unavailable.");
            return true;
        }

        auto const side = anchorPosition.x >= parentSize.width / 2.f ? -1.f : 1.f;
        auto const offset = anchorSize.width / 2.f + buttonSize.width / 2.f + gap;
        auto buttonX = anchorPosition.x + side * offset;
        auto const minX = buttonSize.width / 2.f + margin;
        auto const maxX = parentSize.width - minX;

        if (buttonX < minX || buttonX > maxX) {
            buttonX = anchorPosition.x - side * offset;
        }

        if (buttonX < minX || buttonX > maxX ||
            anchorPosition.y < buttonSize.height / 2.f + margin ||
            anchorPosition.y > parentSize.height - buttonSize.height / 2.f - margin) {
            log::error("Could not position Simplify Colors beside the editor UI toggle.");
            return true;
        }

        buttonMenu->setPosition({ buttonX, anchorPosition.y });
        buttonParent->addChild(buttonMenu, uiToggleMenu->getZOrder() + 1);
        return true;
    }

    void onSimplifyColors(CCObject*) {
        if (!m_editorLayer || m_editorLayer != LevelEditorLayer::get()) {
            showSelectionFeedback(
                "Could not read the editor selection.",
                geode::NotificationIcon::Error
            );
            return;
        }

        auto const selection = readEditorSelection(this, m_editorLayer);
        if (!selection.readable) {
            showSelectionFeedback(
                "Could not read the editor selection.",
                geode::NotificationIcon::Error
            );
            return;
        }

        if (selection.objects.empty()) {
            if (selection.invalidReferences != 0) {
                showSelectionFeedback(
                    "Could not read the selected objects.",
                    geode::NotificationIcon::Error
                );
                return;
            }

            showSelectionFeedback(
                "No objects selected.",
                geode::NotificationIcon::Warning
            );
            return;
        }

        auto* editorObjects = m_editorLayer->getAllObjects();
        if (!editorObjects) {
            showSelectionFeedback(
                "Could not inspect the editor objects.",
                geode::NotificationIcon::Error
            );
            return;
        }

        std::vector<GameObject const*> levelObjects;
        levelObjects.reserve(editorObjects->count());
        for (unsigned int index = 0; index < editorObjects->count(); ++index) {
            levelObjects.push_back(
                static_cast<GameObject const*>(editorObjects->objectAtIndex(index))
            );
        }

        // Plan simplification and find master channel
        auto plan = ColorSimplifierManager::planSimplification(selection.objects, levelObjects, m_editorLayer);
        if (!plan.valid) {
            showSelectionFeedback(plan.summaryMessage, geode::NotificationIcon::Error);
            return;
        }

        // Run unit tests quietly
        bool const testsPassed = ColorSimplifierManager::runAllUnitTests();
        if (!testsPassed) {
            log::warn("Color simplifier internal unit tests reported warnings.");
        }

        // Show preview dialog with Confirm / Cancel options
        geode::createQuickPopup(
            "Simplify Colors Preview",
            plan.summaryMessage,
            "Cancel",
            "Confirm",
            [this,
             expectedLayer = m_editorLayer,
             initialObjects = selection.objects,
             masterChannel = plan.masterChannelID,
             expectedPrimary = plan.supportedPrimaryCount,
             expectedSecondary = plan.supportedSecondaryCount,
             expectedSkippedSlots = plan.skippedSlotCount,
             expectedUnsupportedObjects = plan.unsupportedObjectCount](FLAlertLayer*, bool confirmed) {
                if (!confirmed) {
                    showSelectionFeedback("Color simplification cancelled.", geode::NotificationIcon::Info);
                    return;
                }

                // 1 & 2. Confirm editor and active layer still exist
                auto* activeLayer = LevelEditorLayer::get();
                if (!activeLayer || activeLayer != expectedLayer || m_editorLayer != activeLayer) {
                    showSelectionFeedback("Error: Active level editor layer changed or unavailable.", geode::NotificationIcon::Error);
                    return;
                }

                // 3 & 4 & 5. Re-read current selection and require zero invalid references
                auto const currentSelection = readEditorSelection(this, m_editorLayer);
                if (!currentSelection.readable || currentSelection.invalidReferences > 0) {
                    showSelectionFeedback("Error: Selection became invalid or unreadable.", geode::NotificationIcon::Error);
                    return;
                }

                // 6 & 7. Compare selected-object sets
                if (!std::is_permutation(
                        currentSelection.objects.begin(),
                        currentSelection.objects.end(),
                        initialObjects.begin(),
                        initialObjects.end()
                    )) {
                    showSelectionFeedback(
                        "Error: Selection changed since preview. Aborted.",
                        geode::NotificationIcon::Error
                    );
                    return;
                }

                auto* currentEditorObjects = m_editorLayer->getAllObjects();
                if (!currentEditorObjects) {
                    showSelectionFeedback("Error: Level editor objects unavailable.", geode::NotificationIcon::Error);
                    return;
                }

                std::vector<GameObject const*> currentLevelObjects;
                currentLevelObjects.reserve(currentEditorObjects->count());
                for (unsigned int index = 0; index < currentEditorObjects->count(); ++index) {
                    currentLevelObjects.push_back(
                        static_cast<GameObject const*>(currentEditorObjects->objectAtIndex(index))
                    );
                }

                // 8 & 9. Re-run inspection and planning and verify master channel and counts still match
                auto currentPlan = ColorSimplifierManager::planSimplification(
                    currentSelection.objects,
                    currentLevelObjects,
                    m_editorLayer
                );
                if (!currentPlan.valid ||
                    currentPlan.masterChannelID != masterChannel ||
                    currentPlan.supportedPrimaryCount != expectedPrimary ||
                    currentPlan.supportedSecondaryCount != expectedSecondary ||
                    currentPlan.skippedSlotCount != expectedSkippedSlots ||
                    currentPlan.unsupportedObjectCount != expectedUnsupportedObjects) {
                    showSelectionFeedback("Error: Master channel or plan changed since preview. Aborted.", geode::NotificationIcon::Error);
                    return;
                }

                std::vector<GameObject*> mutableSelected;
                mutableSelected.reserve(currentSelection.objects.size());
                for (auto* obj : currentSelection.objects) {
                    mutableSelected.push_back(const_cast<GameObject*>(obj));
                }

                // 10. Execute
                bool success = ColorSimplifierManager::executeSimplification(
                    this,
                    m_editorLayer,
                    mutableSelected,
                    currentLevelObjects,
                    masterChannel
                );

                if (success) {
                    showSelectionFeedback(
                        "Colors successfully simplified to channel " + std::to_string(masterChannel) + "!",
                        geode::NotificationIcon::Success
                    );
                } else {
                    showSelectionFeedback(
                        "Color simplification failed. Changes rolled back.",
                        geode::NotificationIcon::Error
                    );
                }
            }
        );
    }
};
