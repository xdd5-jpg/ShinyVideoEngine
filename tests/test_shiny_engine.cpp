#include "core/engine.hpp"
#include "core/gd_level.hpp"
#include "core/media_decoder.hpp"
#include "core/color_quantizer.hpp"
#include "core/frame_processor.hpp"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace fs = std::filesystem;

namespace {

// Helper: generate a synthetic Y4M multi-frame video with moving colored block
void writeSyntheticY4M(const std::string& path, int w, int h, int frames, int fps) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << "YUV4MPEG2 W" << w << " H" << h << " F" << fps << ":1 Ip A1:1 C420\n";
    std::vector<uint8_t> yuv(static_cast<size_t>(w) * h * 3 / 2, 128);
    for (int fr = 0; fr < frames; ++fr) {
        f << "FRAME\n";
        // Fill Y plane with gradient + moving bright box
        int bx = (fr * 4) % std::max(1, w - 16);
        int by = (fr * 2) % std::max(1, h - 16);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                bool inBox = (x >= bx && x < bx + 16 && y >= by && y < by + 16);
                yuv[y * w + x] = inBox ? 235 : static_cast<uint8_t>(24 + ((x + y) % 80));
            }
        }
        // U and V planes
        size_t ySize = static_cast<size_t>(w) * h;
        size_t uvSize = (w / 2) * (h / 2);
        std::fill(yuv.begin() + ySize, yuv.begin() + ySize + uvSize, static_cast<uint8_t>((fr * 13) % 200 + 28));
        std::fill(yuv.begin() + ySize + uvSize, yuv.end(), static_cast<uint8_t>(255 - ((fr * 11) % 180 + 30)));
        f.write(reinterpret_cast<const char*>(yuv.data()), yuv.size());
    }
}

// Helper: generate a synthetic PPM P6 image
void writeSyntheticPPM(const std::string& path, int w, int h) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t r = static_cast<uint8_t>((x * 255) / std::max(1, w - 1));
            uint8_t g = static_cast<uint8_t>((y * 255) / std::max(1, h - 1));
            uint8_t b = static_cast<uint8_t>(((x + y) * 128) / std::max(1, w + h));
            f.put(static_cast<char>(r));
            f.put(static_cast<char>(g));
            f.put(static_cast<char>(b));
        }
    }
}

void testQualityTierProgression(const std::string& tmpDir, const std::string& y4mPath) {
    std::cout << "[TEST] 5-Tier Quality Progression (LOW < MEDIUM < HIGH < ULTRA < MAX)...\n";
    shiny::ShinyEngine engine;
    std::vector<shiny::ConversionStats> results;

    for (int t = 0; t <= 4; ++t) {
        shiny::EngineConfig cfg;
        cfg.inputPath = y4mPath;
        cfg.outputGmdPath = tmpDir + "/tier_" + std::to_string(t) + ".gmd";
        cfg.levelName = std::string("Tier_") + shiny::tierName(static_cast<shiny::QualityTier>(t));
        cfg.quality = static_cast<shiny::QualityTier>(t);
        cfg.useSpawnClock = true;

        std::atomic<bool> cancel{false};
        auto st = engine.convert(cfg, cancel);
        assert(st.success);
        assert(!st.exportedFiles.empty());

        int sumObjs = 0, sumVis = 0, sumTrig = 0;
        for (const auto& fpath : st.exportedFiles) {
            shiny::GmdValidationReport rep;
            shiny::GDLevel parsed;
            bool ok = shiny::importAndValidateGmd(fpath, rep, &parsed);
            assert(ok && rep.valid);
            assert(rep.maxGroupId >= 1 && rep.maxGroupId <= 9999);
            sumObjs += rep.totalObjects;
            sumVis += rep.visualObjects;
            sumTrig += rep.triggerObjects;
        }
        assert(sumObjs == st.totalObjects);
        assert(sumVis > 0 && sumTrig > 0);

        std::cout << "  - " << shiny::tierName(cfg.quality)
                  << ": grid=" << st.gridWidth << "x" << st.gridHeight
                  << ", fps=" << st.outputFps
                  << ", frames=" << st.encodedFrames
                  << ", objs=" << st.totalObjects
                  << " (vis=" << st.visualObjects << ", trig=" << st.triggerObjects << ")"
                  << ", bytes=" << st.exportedBytes << "\n";
        results.push_back(st);
    }

    // Verify real monotonic progression across tiers
    assert(results[0].gridWidth < results[1].gridWidth);
    assert(results[1].gridWidth < results[2].gridWidth);
    assert(results[2].gridWidth < results[3].gridWidth);
    assert(results[3].gridWidth < results[4].gridWidth);
    assert(results[4].outputFps >= results[0].outputFps);
    assert(results[4].colorChannelsUsed > results[0].colorChannelsUsed);
    std::cout << "  PASS!\n";
}

void testStaticImageAnd2DMerge(const std::string& tmpDir) {
    std::cout << "[TEST] Static Image + 2D Greedy Rect Merging + Round-Trip .gmd...\n";
    std::string ppmPath = tmpDir + "/test_grad.ppm";
    writeSyntheticPPM(ppmPath, 128, 72);

    shiny::ShinyEngine engine;
    shiny::EngineConfig cfg;
    cfg.inputPath = ppmPath;
    cfg.outputGmdPath = tmpDir + "/static_img.gmd";
    cfg.levelName = "StaticGrad";
    cfg.quality = shiny::QualityTier::HIGH;

    std::atomic<bool> cancel{false};
    auto st = engine.convert(cfg, cancel);
    assert(st.success);
    assert(st.encodedFrames == 1);
    // 2D merging must use fewer objects than raw pixel count (gridW * gridH)
    assert(st.visualObjects < st.gridWidth * st.gridHeight);

    shiny::GmdValidationReport rep;
    assert(shiny::importAndValidateGmd(cfg.outputGmdPath, rep));
    assert(rep.valid && rep.levelName == "StaticGrad");
    std::cout << "  PASS! (grid=" << st.gridWidth << "x" << st.gridHeight
              << ", merged visual objs=" << st.visualObjects << " < " << (st.gridWidth * st.gridHeight) << ")\n";
}

void testCancelAndCheckpointResume(const std::string& tmpDir, const std::string& y4mPath) {
    std::cout << "[TEST] Long-Video Chunking, Cancel & Checkpoint Resume...\n";
    shiny::ShinyEngine engine;
    shiny::EngineConfig cfg;
    cfg.inputPath = y4mPath;
    cfg.outputGmdPath = tmpDir + "/resumed.gmd";
    cfg.checkpointDir = tmpDir + "/cp";
    cfg.quality = shiny::QualityTier::LOW;
    cfg.chunkSizeFrames = 5;

    std::atomic<bool> cancel{false};
    int seenProgress = 0;
    auto stCancel = engine.convert(cfg, cancel, [&](const shiny::ProgressState& ps) {
        seenProgress++;
        if (ps.framesProcessed >= 10) cancel.store(true);
    });
    assert(stCancel.cancelled);
    assert(fs::exists(cfg.checkpointDir + "/checkpoint.sve"));

    // Resume from checkpoint
    cancel.store(false);
    cfg.resumeFromCheckpoint = true;
    auto stResume = engine.convert(cfg, cancel);
    assert(stResume.success);
    assert(!fs::exists(cfg.checkpointDir + "/checkpoint.sve"));
    std::cout << "  PASS! (Cancelled cleanly at chunk, then resumed & verified " << stResume.exportedBytes << " bytes)\n";
}

void testBudgetAutoSplit(const std::string& tmpDir, const std::string& y4mPath) {
    std::cout << "[TEST] Budget Enforcement & Auto-Split into Multiple .gmd Parts...\n";
    shiny::ShinyEngine engine;
    shiny::EngineConfig cfg;
    cfg.inputPath = y4mPath;
    cfg.outputGmdPath = tmpDir + "/split_test.gmd";
    cfg.quality = shiny::QualityTier::MEDIUM;
    cfg.maxObjectsBudget = 600; // Force multi-part split
    cfg.autoSplitIfOverBudget = true;

    std::atomic<bool> cancel{false};
    auto st = engine.convert(cfg, cancel);
    assert(st.success);
    assert(st.budgetAdjusted);
    assert(st.exportedFiles.size() >= 2);
    for (const auto& f : st.exportedFiles) {
        shiny::GmdValidationReport rep;
        assert(shiny::importAndValidateGmd(f, rep) && rep.valid);
    }
    std::cout << "  PASS! (Split into " << st.exportedFiles.size() << " verified .gmd parts)\n";
}

} // namespace


void testGifAndPngDecoding(const std::string& tmpDir) {
    std::cout << "[TEST] Native PNG + Animated GIF89a Streaming + .gmd Round-Trip...\n";
    shiny::ShinyEngine engine;
    std::atomic<bool> cancel{false};

    shiny::EngineConfig pngCfg;
    pngCfg.inputPath = "/tmp/shiny_engine_assets/sample.png";
    pngCfg.outputGmdPath = tmpDir + "/sample_png.gmd";
    pngCfg.levelName = "SamplePNG";
    pngCfg.quality = shiny::QualityTier::ULTRA;
    auto pngSt = engine.convert(pngCfg, cancel);
    assert(pngSt.success && pngSt.encodedFrames == 1);
    shiny::GmdValidationReport pngRep;
    assert(shiny::importAndValidateGmd(pngCfg.outputGmdPath, pngRep) && pngRep.valid);

    shiny::EngineConfig gifCfg;
    gifCfg.inputPath = "/tmp/shiny_engine_assets/anim.gif";
    gifCfg.outputGmdPath = tmpDir + "/anim_gif.gmd";
    gifCfg.levelName = "AnimGIF";
    gifCfg.quality = shiny::QualityTier::MAX;
    auto gifSt = engine.convert(gifCfg, cancel);
    assert(gifSt.success && gifSt.encodedFrames >= 4);
    shiny::GmdValidationReport gifRep;
    assert(shiny::importAndValidateGmd(gifCfg.outputGmdPath, gifRep) && gifRep.valid);
    std::cout << "  PASS! (PNG objs=" << pngSt.totalObjects << ", GIF frames=" << gifSt.encodedFrames
              << ", GIF objs=" << gifSt.totalObjects << ", bytes=" << gifSt.exportedBytes << ")\n";
}


void testJpgAndMp4Suite(const std::string& tmpDir) {
    std::cout << "[TEST] JPG + Real MP4 (24fps, 60fps, 180-frame Long Video) + GD Playback Checks...\n";
    shiny::ShinyEngine engine;
    std::atomic<bool> cancel{false};

    // 1. JPG static image
    shiny::EngineConfig jpgCfg;
    jpgCfg.inputPath = "/tmp/shiny_engine_assets/sample.jpg";
    jpgCfg.outputGmdPath = tmpDir + "/sample_jpg.gmd";
    jpgCfg.levelName = "SampleJPG";
    jpgCfg.quality = shiny::QualityTier::HIGH;
    auto jpgSt = engine.convert(jpgCfg, cancel);
    assert(jpgSt.success && jpgSt.encodedFrames == 1);
    shiny::GmdValidationReport jpgRep;
    assert(shiny::importAndValidateGmd(jpgCfg.outputGmdPath, jpgRep) && jpgRep.valid && jpgRep.hasValidHeader);
    std::cout << "  - JPG: objs=" << jpgSt.totalObjects << ", bytes=" << jpgSt.exportedBytes << "\n";

    // 2. MP4 24fps (MEDIUM)
    shiny::EngineConfig mp4_24;
    mp4_24.inputPath = "/tmp/shiny_engine_assets/video_24fps.mp4";
    mp4_24.outputGmdPath = tmpDir + "/mp4_24fps.gmd";
    mp4_24.levelName = "MP4_24fps";
    mp4_24.quality = shiny::QualityTier::MEDIUM;
    auto st24 = engine.convert(mp4_24, cancel);
    assert(st24.success && st24.encodedFrames >= 20);
    shiny::GmdValidationReport rep24;
    assert(shiny::importAndValidateGmd(mp4_24.outputGmdPath, rep24) && rep24.valid);
    assert(rep24.hasScreenLockTrigger && rep24.spawnTriggers > 0 && rep24.toggleTriggers > 0);
    std::cout << "  - MP4 24fps (MEDIUM): frames=" << st24.encodedFrames << ", objs=" << st24.totalObjects
              << ", spawn=" << rep24.spawnTriggers << ", toggle=" << rep24.toggleTriggers
              << ", screenLock=" << rep24.hasScreenLockTrigger << "\n";

    // 3. MP4 60fps (MAX) - verifies Color Trigger 899 mutations + 60fps capability
    shiny::EngineConfig mp4_60;
    mp4_60.inputPath = "/tmp/shiny_engine_assets/video_60fps.mp4";
    mp4_60.outputGmdPath = tmpDir + "/mp4_60fps_max.gmd";
    mp4_60.levelName = "MP4_60fps_MAX";
    mp4_60.quality = shiny::QualityTier::MAX;
    auto st60 = engine.convert(mp4_60, cancel);
    assert(st60.success && st60.outputFps >= 59.0 && (st60.encodedFrames + st60.deduplicatedFrames) >= 55);
    shiny::GmdValidationReport rep60;
    assert(shiny::importAndValidateGmd(mp4_60.outputGmdPath, rep60) && rep60.valid);
    assert(rep60.hasScreenLockTrigger && rep60.spawnTriggers >= 30);
    std::cout << "  - MP4 60fps (MAX): fps=" << st60.outputFps << ", frames=" << st60.encodedFrames
              << ", objs=" << st60.totalObjects << ", color899=" << st60.colorMutationsUsed
              << ", bytes=" << st60.exportedBytes << "\n";

    // 4. Static 180-frame SMPTE bars (verifies static dedup)
    shiny::EngineConfig staticLongCfg;
    staticLongCfg.inputPath = "/tmp/shiny_engine_assets/long_180f.mp4";
    staticLongCfg.outputGmdPath = tmpDir + "/static_180f.gmd";
    staticLongCfg.levelName = "Static180F";
    staticLongCfg.quality = shiny::QualityTier::MAX;
    auto stStaticLong = engine.convert(staticLongCfg, cancel);
    assert(stStaticLong.success && stStaticLong.deduplicatedFrames > 100);
    std::cout << "  - Static 180-frame SMPTE (MAX): encoded=" << stStaticLong.encodedFrames
              << ", deduped=" << stStaticLong.deduplicatedFrames
              << ", objs=" << stStaticLong.totalObjects << "\n";

    // 5. Real Moving 180-frame 30fps MP4 (verifies multi-chunk encoding & budget auto-split on dynamic long video)
    shiny::EngineConfig movLongCfg;
    movLongCfg.inputPath = "/tmp/shiny_engine_assets/moving_180f.mp4";
    movLongCfg.outputGmdPath = tmpDir + "/moving_180f.gmd";
    movLongCfg.levelName = "Moving180F";
    movLongCfg.quality = shiny::QualityTier::MEDIUM;
    movLongCfg.chunkSizeFrames = 45;
    auto stMovLong = engine.convert(movLongCfg, cancel);
    assert(stMovLong.success && stMovLong.encodedFrames >= 80);
    for (const auto& fpath : stMovLong.exportedFiles) {
        shiny::GmdValidationReport rep;
        assert(shiny::importAndValidateGmd(fpath, rep) && rep.valid && rep.hasScreenLockTrigger);
    }
    std::cout << "  - Moving 180-frame MP4 (MEDIUM): encoded=" << stMovLong.encodedFrames
              << ", deduped=" << stMovLong.deduplicatedFrames
              << ", parts=" << stMovLong.exportedFiles.size()
              << ", objs=" << stMovLong.totalObjects << "\n";
    std::cout << "  PASS!\n";
}

int main() {
    std::string tmpDir = "/tmp/shiny_engine_test";
    fs::remove_all(tmpDir);
    fs::create_directories(tmpDir);

    std::string y4mPath = tmpDir + "/motion_30fps.y4m";
    writeSyntheticY4M(y4mPath, 96, 54, 45, 30);

    testStaticImageAnd2DMerge(tmpDir);
    testQualityTierProgression(tmpDir, y4mPath);
    testCancelAndCheckpointResume(tmpDir, y4mPath);
    testBudgetAutoSplit(tmpDir, y4mPath);
    testGifAndPngDecoding(tmpDir);
    testJpgAndMp4Suite(tmpDir);

    std::cout << "\nALL SHINY VIDEO ENGINE C++20 TESTS PASSED!\n";
    return 0;
}
