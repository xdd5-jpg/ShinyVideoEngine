#include "ShinyEnginePopup.hpp"
#include "core/media_decoder.hpp"
#include <filesystem>
#include <fstream>

using namespace geode::prelude;
namespace fs = std::filesystem;

ShinyEnginePopup* ShinyEnginePopup::create() {
    auto ret = new ShinyEnginePopup();
    if (ret && ret->init()) {
        ret->autorelease();
        return ret;
    }
    CC_SAFE_DELETE(ret);
    return nullptr;
}

ShinyEnginePopup::~ShinyEnginePopup() {
    m_cancelFlag.store(true);
    if (m_worker.joinable()) m_worker.join();
}

void ShinyEnginePopup::onClose(CCObject* sender) {
    if (m_isRunning.load()) {
        m_cancelFlag.store(true);
    }
    Popup::onClose(sender);
}

bool ShinyEnginePopup::init() {
    if (!Popup::init(440.f, 290.f)) return false;
    this->setTitle("SHINY VIDEO ENGINE");

    auto win = m_mainLayer->getContentSize();
    m_config.quality = shiny::QualityTier::MEDIUM;
    m_config.useSpawnClock = Mod::get()->getSettingValue<bool>("use-spawn-clock");
    m_config.autoSplitIfOverBudget = Mod::get()->getSettingValue<bool>("auto-split-levels");
    m_config.checkpointDir = (Mod::get()->getSaveDir() / "checkpoints").string();

    // File selection row
    auto pickSpr = ButtonSprite::create("Import Media", "goldFont.fnt", "GJ_button_01.png", 0.7f);
    auto pickBtn = CCMenuItemSpriteExtra::create(pickSpr, this, menu_selector(ShinyEnginePopup::onPickFile));
    pickBtn->setPosition({75.f, win.height - 52.f});
    m_buttonMenu->addChild(pickBtn);

    m_fileLabel = CCLabelBMFont::create("No file selected (MP4 / GIF / PNG / BMP / Y4M)", "chatFont.fnt");
    m_fileLabel->setScale(0.62f);
    m_fileLabel->setAnchorPoint({0.f, 0.5f});
    m_fileLabel->setPosition({135.f, win.height - 46.f});
    m_mainLayer->addChild(m_fileLabel);

    m_mediaMetaLabel = CCLabelBMFont::create("Resolution: - | Duration: - | FPS: - | Frames: -", "chatFont.fnt");
    m_mediaMetaLabel->setScale(0.55f);
    m_mediaMetaLabel->setAnchorPoint({0.f, 0.5f});
    m_mediaMetaLabel->setPosition({135.f, win.height - 60.f});
    m_mainLayer->addChild(m_mediaMetaLabel);

    // 5 Quality Tier Selector: LOW / MEDIUM / HIGH / ULTRA / MAX
    const char* labels[5] = {"LOW", "MEDIUM", "HIGH", "ULTRA", "MAX"};
    for (int i = 0; i < 5; ++i) {
        const char* bg = (i == 4) ? "GJ_button_03.png" : "GJ_button_04.png";
        auto spr = ButtonSprite::create(labels[i], "bigFont.fnt", bg, 0.55f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ShinyEnginePopup::onSelectTier));
        btn->setTag(i);
        btn->setPosition({62.f + i * 79.f, win.height - 92.f});
        m_buttonMenu->addChild(btn);
        m_tierButtons.push_back(btn);
    }

    m_tierDescLabel = CCLabelBMFont::create("", "chatFont.fnt");
    m_tierDescLabel->setScale(0.54f);
    m_tierDescLabel->setPosition({win.width / 2.f, win.height - 115.f});
    m_mainLayer->addChild(m_tierDescLabel);

    // Parameters row: Width, Height, FPS, Budget
    auto makeInput = [&](const char* placeholder, float x, float y, float w) {
        auto inp = TextInput::create(w, placeholder);
        inp->setPosition({x, y});
        inp->setScale(0.75f);
        m_mainLayer->addChild(inp);
        return inp;
    };
    m_widthInput  = makeInput("W (auto)", 65.f,  win.height - 144.f, 80.f);
    m_heightInput = makeInput("H (auto)", 145.f, win.height - 144.f, 80.f);
    m_fpsInput    = makeInput("FPS (auto)", 235.f, win.height - 144.f, 95.f);
    m_budgetInput = makeInput("Budget", 345.f, win.height - 144.f, 110.f);

    m_estimateLabel = CCLabelBMFont::create("Est. Objects: - | Est. Triggers: - | Parts: -", "chatFont.fnt");
    m_estimateLabel->setScale(0.56f);
    m_estimateLabel->setPosition({win.width / 2.f, win.height - 172.f});
    m_mainLayer->addChild(m_estimateLabel);

    m_progressLabel = CCLabelBMFont::create("Progress: 0% (Idle)", "goldFont.fnt");
    m_progressLabel->setScale(0.55f);
    m_progressLabel->setPosition({win.width / 2.f, win.height - 196.f});
    m_mainLayer->addChild(m_progressLabel);

    m_statusLabel = CCLabelBMFont::create("Ready.", "chatFont.fnt");
    m_statusLabel->setScale(0.54f);
    m_statusLabel->setPosition({win.width / 2.f, win.height - 216.f});
    m_mainLayer->addChild(m_statusLabel);

    // Action buttons
    auto addActionBtn = [&](const char* text, const char* tex, float x, SEL_MenuHandler cb) {
        auto spr = ButtonSprite::create(text, "goldFont.fnt", tex, 0.72f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, cb);
        btn->setPosition({x, 34.f});
        m_buttonMenu->addChild(btn);
    };
    addActionBtn("Estimate", "GJ_button_04.png", 68.f,  menu_selector(ShinyEnginePopup::onEstimate));
    addActionBtn("Convert",  "GJ_button_01.png", 162.f, menu_selector(ShinyEnginePopup::onConvert));
    addActionBtn("Cancel",   "GJ_button_06.png", 252.f, menu_selector(ShinyEnginePopup::onCancel));
    addActionBtn("Resume",   "GJ_button_02.png", 332.f, menu_selector(ShinyEnginePopup::onResume));
    addActionBtn("History",  "GJ_button_05.png", 400.f, menu_selector(ShinyEnginePopup::onShowHistory));

    updateTierUI();
    return true;
}

void ShinyEnginePopup::updateTierUI() {
    auto prof = shiny::getTierProfile(m_config.quality);
    std::string desc = prof.displayName + " | " + std::to_string(prof.targetGridWidth) + "x" +
                       std::to_string(prof.targetGridHeight) + " | " +
                       std::to_string(static_cast<int>(prof.maxFps)) + " FPS | " +
                       std::to_string(prof.maxPaletteColors) + " colors";
    if (m_config.quality == shiny::QualityTier::MAX) {
        desc = "[FLAGSHIP] " + desc;
    }
    m_tierDescLabel->setString(desc.c_str());

    for (int i = 0; i < static_cast<int>(m_tierButtons.size()); ++i) {
        m_tierButtons[i]->setOpacity(i == static_cast<int>(m_config.quality) ? 255 : 155);
    }
}

void ShinyEnginePopup::onSelectTier(CCObject* sender) {
    int tag = sender->getTag();
    m_config.quality = static_cast<shiny::QualityTier>(std::clamp(tag, 0, 4));
    updateTierUI();
    refreshMediaAndEstimate();
}

void ShinyEnginePopup::onPickFile(CCObject*) {
    file::FilePickOptions opts;
#ifdef GEODE_IS_ANDROID
    opts.filters = {{ "Media Files (Android)", { "*.mp4", "*.mkv", "*.webm", "*.mov", "*.gif", "*.png", "*.bmp", "*.ppm", "*.y4m" } }};
#else
    opts.filters = {{ "Media Files", { "*.mp4", "*.mkv", "*.webm", "*.mov", "*.avi", "*.gif", "*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp", "*.ppm", "*.y4m" } }};
#endif
    async::spawn(
        file::pick(file::PickMode::OpenFile, opts),
        [this](Result<std::optional<std::filesystem::path>> result) {
            if (result.isErr()) {
                m_statusLabel->setString("File picker error.");
                return;
            }
            auto opt = result.unwrap();
            if (!opt) {
                m_statusLabel->setString("File selection cancelled.");
                return;
            }
            m_config.inputPath = opt.value().string();
            m_fileLabel->setString(fs::path(m_config.inputPath).filename().string().c_str());
            refreshMediaAndEstimate();
        }
    );
}

void ShinyEnginePopup::refreshMediaAndEstimate() {
    if (m_config.inputPath.empty()) return;

    auto parseIntOpt = [](TextInput* inp) -> int {
        if (!inp) return 0;
        std::string s = inp->getString();
        if (s.empty()) return 0;
        try { return std::max(0, std::stoi(s)); } catch (...) { return 0; }
    };
    m_config.customGridWidth = parseIntOpt(m_widthInput);
    m_config.customGridHeight = parseIntOpt(m_heightInput);
    if (m_fpsInput && !m_fpsInput->getString().empty()) {
        try { m_config.targetFps = std::stod(m_fpsInput->getString()); } catch (...) { m_config.targetFps = 0.0; }
    } else {
        m_config.targetFps = 0.0;
    }
    m_config.maxObjectsBudget = parseIntOpt(m_budgetInput);

    shiny::ShinyEngine engine;
    m_est = engine.estimate(m_config);
    if (!m_est.ok) {
        m_mediaMetaLabel->setString(("Probe error: " + m_est.error).c_str());
        return;
    }
    m_mediaInfo = m_est.media;

    char metaBuf[256];
    std::snprintf(metaBuf, sizeof(metaBuf), "%dx%d | %.1fs | %.1f FPS | %d frames",
                  m_mediaInfo.width, m_mediaInfo.height, m_mediaInfo.durationSec,
                  m_mediaInfo.sourceFps, m_mediaInfo.estimatedFrames);
    m_mediaMetaLabel->setString(metaBuf);

    char estBuf[256];
    std::snprintf(estBuf, sizeof(estBuf), "Grid %dx%d @ %.1f FPS | ~%d objs | ~%d triggers | %d part(s)",
                  m_est.gridWidth, m_est.gridHeight, m_est.outputFps,
                  m_est.estimatedVisualObjects, m_est.estimatedTriggerObjects, m_est.estimatedParts);
    m_estimateLabel->setString(estBuf);
}

void ShinyEnginePopup::onEstimate(CCObject*) {
    refreshMediaAndEstimate();
}

std::string ShinyEnginePopup::resolveAndroidSafeExportPath(const std::string& levelName) const {
    fs::path exportDir = fs::path((Mod::get()->getSaveDir() / "exports").string());
#ifdef GEODE_IS_ANDROID
    fs::path androidPublic("/storage/emulated/0/Documents/ShinyVideoEngine");
    std::error_code androidEc;
    fs::create_directories(androidPublic, androidEc);
    if (!androidEc) exportDir = androidPublic;
#endif
    std::error_code ec;
    fs::create_directories(exportDir, ec);
    std::string safe = levelName;
    for (char& c : safe) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
    }
    return (exportDir / (safe + ".gmd")).string();
}

void ShinyEnginePopup::onConvert(CCObject*) {
    if (m_isRunning.load() || m_config.inputPath.empty()) return;
    m_config.resumeFromCheckpoint = false;
    refreshMediaAndEstimate();

    std::string stem = fs::path(m_config.inputPath).stem().string();
    m_config.levelName = "SVE_" + stem;
    m_config.outputGmdPath = resolveAndroidSafeExportPath(m_config.levelName);

    m_cancelFlag.store(false);
    m_isRunning.store(true);
    m_statusLabel->setString("Converting in background thread...");

    if (m_worker.joinable()) m_worker.join();
    auto cfgCopy = m_config;
    m_worker = std::thread([this, cfgCopy]() {
        shiny::ShinyEngine engine;
        auto stats = engine.convert(cfgCopy, m_cancelFlag, [this](const shiny::ProgressState& ps) {
            Loader::get()->queueInMainThread([this, ps]() {
                if (!m_progressLabel) return;
                char buf[192];
                std::snprintf(buf, sizeof(buf), "%.0f%% (%d/%d) | Chunk %d/%d | ETA %.1fs",
                              ps.percent(), ps.framesProcessed, ps.totalFrames,
                              ps.currentChunk, ps.totalChunks, ps.etaSec);
                m_progressLabel->setString(buf);
            });
        });

        Loader::get()->queueInMainThread([this, stats, cfgCopy]() {
            m_isRunning.store(false);
            if (stats.success) {
                appendHistory(stats, cfgCopy.inputPath);
                char buf[256];
                std::snprintf(buf, sizeof(buf), "Verified Export: %zu file(s), %d objs, %llu bytes",
                              stats.exportedFiles.size(), stats.totalObjects,
                              static_cast<unsigned long long>(stats.exportedBytes));
                m_statusLabel->setString(buf);
                m_progressLabel->setString("100% Complete (Verified)");
            } else {
                m_statusLabel->setString(("Failed: " + stats.errorMessage).c_str());
            }
        });
    });
}

void ShinyEnginePopup::onCancel(CCObject*) {
    m_cancelFlag.store(true);
    m_statusLabel->setString("Cancelling...");
}

void ShinyEnginePopup::onResume(CCObject*) {
    if (m_isRunning.load() || m_config.inputPath.empty()) return;
    m_config.resumeFromCheckpoint = true;
    onConvert(nullptr);
}

void ShinyEnginePopup::appendHistory(const shiny::ConversionStats& stats, const std::string& inputPath) {
    fs::path histFile = fs::path((Mod::get()->getSaveDir() / "history.log").string());
    std::ofstream f(histFile, std::ios::app);
    if (f) {
        f << fs::path(inputPath).filename().string()
          << " | " << shiny::tierName(m_config.quality)
          << " | " << stats.gridWidth << "x" << stats.gridHeight
          << " @ " << stats.outputFps << "fps"
          << " | objs=" << stats.totalObjects
          << " | bytes=" << stats.exportedBytes
          << " | out=" << (stats.exportedFiles.empty() ? "" : stats.exportedFiles[0]) << "\n";
    }
}

void ShinyEnginePopup::onShowHistory(CCObject*) {
    fs::path histFile = fs::path((Mod::get()->getSaveDir() / "history.log").string());
    std::ifstream f(histFile);
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (content.empty()) content = "No conversions recorded yet.";
    FLAlertLayer::create("Conversion History", content, "OK")->show();
}
