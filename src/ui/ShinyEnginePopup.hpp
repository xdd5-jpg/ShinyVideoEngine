#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include "core/engine.hpp"
#include <atomic>
#include <thread>
#include <vector>

class ShinyEnginePopup : public geode::Popup<> {
protected:
    bool setup() override;
    void onClose(cocos2d::CCObject* sender) override;

    void onPickFile(cocos2d::CCObject*);
    void onSelectTier(cocos2d::CCObject* sender);
    void onToggleSpawnClock(cocos2d::CCObject*);
    void onEstimate(cocos2d::CCObject*);
    void onConvert(cocos2d::CCObject*);
    void onCancel(cocos2d::CCObject*);
    void onResume(cocos2d::CCObject*);
    void onShowHistory(cocos2d::CCObject*);

    void refreshMediaAndEstimate();
    void updateTierUI();
    void appendHistory(const shiny::ConversionStats& stats, const std::string& inputPath);
    std::string resolveAndroidSafeExportPath(const std::string& levelName) const;

    shiny::EngineConfig m_config;
    shiny::MediaInfo m_mediaInfo;
    shiny::EstimationResult m_est;

    std::atomic<bool> m_cancelFlag{false};
    std::atomic<bool> m_isRunning{false};
    std::thread m_worker;
    geode::EventListener<geode::Task<geode::Result<std::filesystem::path>>> m_pickListener;

    cocos2d::CCLabelBMFont* m_fileLabel = nullptr;
    cocos2d::CCLabelBMFont* m_mediaMetaLabel = nullptr;
    cocos2d::CCLabelBMFont* m_tierDescLabel = nullptr;
    cocos2d::CCLabelBMFont* m_estimateLabel = nullptr;
    cocos2d::CCLabelBMFont* m_progressLabel = nullptr;
    cocos2d::CCLabelBMFont* m_statusLabel = nullptr;
    geode::TextInput* m_widthInput = nullptr;
    geode::TextInput* m_heightInput = nullptr;
    geode::TextInput* m_fpsInput = nullptr;
    geode::TextInput* m_budgetInput = nullptr;
    std::vector<CCMenuItemSpriteExtra*> m_tierButtons;

public:
    static ShinyEnginePopup* create();
    ~ShinyEnginePopup() override;
};
