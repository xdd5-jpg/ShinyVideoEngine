#include <Geode/Geode.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include "ui/ShinyEnginePopup.hpp"

using namespace geode::prelude;

class $modify(ShinyEditLevelLayer, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;

        auto menu = this->getChildByID("level-actions-menu");
        if (!menu) menu = this->getChildByID("folder-menu");
        if (!menu) {
            menu = CCMenu::create();
            menu->setPosition({45.f, 120.f});
            this->addChild(menu, 10);
        }

        auto spr = CircleButtonSprite::createWithSpriteFrameName(
            "GJ_playBtn2_001.png", 0.85f, CircleBaseColor::Cyan, CircleBaseSize::Small
        );
        auto btn = CCMenuItemSpriteExtra::create(
            spr, this, menu_selector(ShinyEditLevelLayer::onOpenShinyEngine)
        );
        btn->setID("shiny-video-engine-btn"_spr);
        menu->addChild(btn);
        menu->updateLayout();
        return true;
    }

    void onOpenShinyEngine(CCObject*) {
        ShinyEnginePopup::create()->show();
    }
};

class $modify(ShinyEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;

        if (auto menu = this->getChildByID("editor-buttons-menu")) {
            auto spr = ButtonSprite::create("SVE", "goldFont.fnt", "GJ_button_05.png", 0.7f);
            auto btn = CCMenuItemSpriteExtra::create(
                spr, this, menu_selector(ShinyEditorUI::onOpenShinyEngine)
            );
            btn->setID("shiny-video-engine-editor-btn"_spr);
            menu->addChild(btn);
            menu->updateLayout();
        }
        return true;
    }

    void onOpenShinyEngine(CCObject*) {
        ShinyEnginePopup::create()->show();
    }
};
