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
    static constexpr float kButtonMargin = 4.f;
    static constexpr float kButtonGap = 6.f;

    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) {
            return false;
        }

        if (!editorLayer) {
            log::error("EditorUI initialized without a level editor layer.");
            return true;
        }

        this->ensureSimplifyColorsButton();
        // Re-apply positioning once the rest of the editor UI finishes laying out.
        this->runAction(CCSequence::create(
            CCDelayTime::create(0.f),
            CCCallFunc::create(
                this,
                callfunc_selector(ColorSimplifierEditorUI::onRepositionSimplifyColorsButton)
            ),
            nullptr
        ));
        return true;
    }

    void onRepositionSimplifyColorsButton() {
        this->positionSimplifyColorsButton();
    }

    void ensureSimplifyColorsButton() {
        if (this->getChildByID("simplify-colors-menu"_spr)) {
            this->positionSimplifyColorsButton();
            return;
        }

        auto* buttonSprite = ButtonSprite::create(
            "SIMPLIFY COLORS",
            116,
            0,
            0.5f,
            true,
            "bigFont.fnt",
            "GJ_button_01.png",
            24.f
        );
        if (!buttonSprite) {
            log::error("Could not create the Simplify Colors button sprite.");
            return;
        }
        buttonSprite->setOpacity(255);

        auto* button = CCMenuItemSpriteExtra::create(
            buttonSprite,
            this,
            menu_selector(ColorSimplifierEditorUI::onSimplifyColors)
        );
        auto* buttonMenu = CCMenu::create();
        if (!button || !buttonMenu) {
            log::error("Could not create the Simplify Colors editor menu.");
            return;
        }

        button->setID("simplify-colors-button"_spr);
        button->setPosition({ 0.f, 0.f });
        button->setVisible(true);
        button->setEnabled(true);

        buttonMenu->setID("simplify-colors-menu"_spr);
        buttonMenu->setScale(1.f);
        buttonMenu->setVisible(true);
        buttonMenu->setEnabled(true);
        buttonMenu->setTouchEnabled(true);
        buttonMenu->addChild(button);

        int zOrder = 10;
        if (m_showUIMenu) {
            zOrder = std::max(zOrder, m_showUIMenu->getZOrder() + 1);
        }
        this->addChild(buttonMenu, zOrder);

        this->positionSimplifyColorsButton();
    }

    void positionSimplifyColorsButton() {
        auto* buttonMenu = static_cast<CCMenu*>(this->getChildByID("simplify-colors-menu"_spr));
        if (!buttonMenu) {
            return;
        }
        auto* button = static_cast<CCMenuItemSpriteExtra*>(
            buttonMenu->getChildByID("simplify-colors-button"_spr)
        );
        if (!button) {
            return;
        }

        auto editorSize = this->getContentSize();
        if (editorSize.width <= 0.f || editorSize.height <= 0.f) {
            editorSize = CCDirector::get()->getWinSize();
        }
        if (editorSize.width <= 0.f || editorSize.height <= 0.f) {
            log::error("Could not position Simplify Colors: editor dimensions are unavailable.");
            return;
        }

        auto const rawSize = button->getContentSize();
        float const halfW = std::max(rawSize.width * std::abs(button->getScaleX()), 1.f) * 0.5f;
        float const halfH = std::max(rawSize.height * std::abs(button->getScaleY()), 1.f) * 0.5f;
        float const minX = halfW + kButtonMargin;
        float const maxX = std::max(minX, editorSize.width - halfW - kButtonMargin);
        float const minY = halfH + kButtonMargin;
        float const maxY = std::max(minY, editorSize.height - halfH - kButtonMargin);

        // Reliable fallback: top-left toolbar area clear of the left-most eye icon.
        float buttonX = minX + 46.f;
        float buttonY = maxY - 6.f;
        char const* anchorSource = "fallback-top-left";

        auto tryAnchorTo = [&](CCNode* anchorNode, char const* label) -> bool {
            if (!anchorNode || !anchorNode->getParent()) {
                return false;
            }
            auto* anchorParent = anchorNode->getParent();
            auto const bounds = anchorNode->boundingBox();
            if (bounds.size.width <= 0.f || bounds.size.height <= 0.f) {
                return false;
            }
            auto const cornerMin = this->convertToNodeSpace(
                anchorParent->convertToWorldSpace(bounds.origin)
            );
            auto const cornerMax = this->convertToNodeSpace(
                anchorParent->convertToWorldSpace({
                    bounds.origin.x + bounds.size.width,
                    bounds.origin.y + bounds.size.height
                })
            );
            float const leftEdge = std::min(cornerMin.x, cornerMax.x);
            float const rightEdge = std::max(cornerMin.x, cornerMax.x);
            float const centerX = (leftEdge + rightEdge) * 0.5f;
            float const centerY = (cornerMin.y + cornerMax.y) * 0.5f;
            if (!std::isfinite(centerX) || !std::isfinite(centerY) ||
                !std::isfinite(leftEdge) || !std::isfinite(rightEdge)) {
                return false;
            }

            float candidateX = (centerX <= editorSize.width * 0.5f)
                ? (rightEdge + kButtonGap + halfW)
                : (leftEdge - kButtonGap - halfW);
            if (candidateX < minX || candidateX > maxX) {
                candidateX = (centerX <= editorSize.width * 0.5f)
                    ? (leftEdge - kButtonGap - halfW)
                    : (rightEdge + kButtonGap + halfW);
            }

            buttonX = candidateX;
            buttonY = centerY;
            anchorSource = label;
            return true;
        };

        if (!tryAnchorTo(m_hideUIBtn, "m_hideUIBtn")) {
            tryAnchorTo(m_showUIMenu, "m_showUIMenu");
        }

        if (!std::isfinite(buttonX) || !std::isfinite(buttonY)) {
            buttonX = minX + 46.f;
            buttonY = maxY - 6.f;
            anchorSource = "fallback-nonfinite";
        }

        // Always clamp inside the visible editor bounds instead of hiding the button.
        buttonX = std::clamp(buttonX, minX, maxX);
        buttonY = std::clamp(buttonY, minY, maxY);

        buttonMenu->setPosition({ buttonX, buttonY });
        buttonMenu->setVisible(true);
        buttonMenu->setEnabled(true);
        buttonMenu->setTouchEnabled(true);
        button->setVisible(true);
        button->setEnabled(true);

        log::info(
            "Simplify Colors button placed via {} at ({:.1f}, {:.1f}), size ({:.1f}x{:.1f}), zOrder={}.",
            anchorSource,
            buttonX,
            buttonY,
            halfW * 2.f,
            halfH * 2.f,
            buttonMenu->getZOrder()
        );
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
            // A popup wraps long text, so the skip reasons stay readable on a phone.
            FLAlertLayer::create("Simplify Colors v0.3.0", plan.summaryMessage, "OK")->show();
            return;
        }

        // Run unit tests quietly
        bool const testsPassed = ColorSimplifierManager::runAllUnitTests();
        if (!testsPassed) {
            log::warn("Color simplifier internal unit tests reported warnings.");
        }

        // Show preview dialog with Confirm / Cancel options
        geode::createQuickPopup(
            "Preview v0.3.0",
            plan.summaryMessage,
            "Cancel",
            "Confirm",
            [this,
             expectedLayer = m_editorLayer,
             initialObjects = selection.objects,
             expectedConverted = plan.convertedObjectCount,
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

                // 8 & 9. Re-run inspection and planning and verify channel 985 and counts still match
                auto currentPlan = ColorSimplifierManager::planSimplification(
                    currentSelection.objects,
                    currentLevelObjects,
                    m_editorLayer
                );
                if (!currentPlan.valid ||
                    currentPlan.masterChannelID != ColorSimplifierManager::kMasterChannelID ||
                    currentPlan.convertedObjectCount != expectedConverted ||
                    currentPlan.supportedPrimaryCount != expectedPrimary ||
                    currentPlan.supportedSecondaryCount != expectedSecondary ||
                    currentPlan.skippedSlotCount != expectedSkippedSlots ||
                    currentPlan.unsupportedObjectCount != expectedUnsupportedObjects) {
                    showSelectionFeedback("Error: Master channel 985 status or plan changed since preview. Aborted.", geode::NotificationIcon::Error);
                    return;
                }

                std::vector<GameObject*> mutableSelected;
                mutableSelected.reserve(currentSelection.objects.size());
                for (auto* obj : currentSelection.objects) {
                    mutableSelected.push_back(const_cast<GameObject*>(obj));
                }

                // 10. Execute on dedicated white master channel 985
                bool success = ColorSimplifierManager::executeSimplification(
                    this,
                    m_editorLayer,
                    mutableSelected,
                    currentLevelObjects,
                    ColorSimplifierManager::kMasterChannelID
                );

                if (success) {
                    showSelectionFeedback(
                        "Simplified " + std::to_string(expectedConverted) +
                        " object(s) (P:" + std::to_string(expectedPrimary) +
                        ", S:" + std::to_string(expectedSecondary) +
                        ") to white channel 985!",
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
