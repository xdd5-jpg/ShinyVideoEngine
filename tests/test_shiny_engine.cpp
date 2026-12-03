#include "core/engine.hpp"
#include "core/gd_level.hpp"
#include "core/media_decoder.hpp"
#include "core/color_quantizer.hpp"
#include "core/frame_processor.hpp"
#include <cstdlib>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
#include <zlib.h>

namespace fs = std::filesystem;


#define SHINY_CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "CHECK FAILED (" << __FILE__ << ":" << __LINE__ << "): " #cond << "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace {

void writeBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writePngChunk(std::vector<uint8_t>& out, const char* type4, const std::vector<uint8_t>& data) {
    writeBE32(out, static_cast<uint32_t>(data.size()));
    size_t typePos = out.size();
    out.insert(out.end(), type4, type4 + 4);
    out.insert(out.end(), data.begin(), data.end());
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, &out[typePos], static_cast<uInt>(4 + data.size()));
    writeBE32(out, static_cast<uint32_t>(crc));
}

// Self-contained programmatic PNG writer (valid RGBA PNG with zlib IDAT)
void writeSyntheticPNG(const std::string& path, int w, int h) {
    std::vector<uint8_t> rawScan(static_cast<size_t>(h) * (1 + w * 4), 0);
    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * (1 + w * 4);
        rawScan[row] = 0; // filter None
        for (int x = 0; x < w; ++x) {
            size_t p = row + 1 + x * 4;
            bool box = (x >= 8 && x < 30 && y >= 6 && y < 28);
            bool circle = ((x - 45) * (x - 45) + (y - 18) * (y - 18) <= 121);
            if (box) {
                rawScan[p] = 255; rawScan[p + 1] = 80; rawScan[p + 2] = 40; rawScan[p + 3] = 255;
            } else if (circle) {
                rawScan[p] = 40; rawScan[p + 1] = 220; rawScan[p + 2] = 180; rawScan[p + 3] = 180;
            } else {
                rawScan[p] = 10; rawScan[p + 1] = 20; rawScan[p + 2] = 40; rawScan[p + 3] = 255;
            }
        }
    }

    std::vector<uint8_t> idat(compressBound(static_cast<uLong>(rawScan.size())) + 64);
    uLongf idatLen = static_cast<uLongf>(idat.size());
    int rc = compress2(idat.data(), &idatLen, rawScan.data(), static_cast<uLong>(rawScan.size()), Z_DEFAULT_COMPRESSION);
    SHINY_CHECK(rc == Z_OK);
    idat.resize(idatLen);

    std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<uint8_t> ihdr;
    writeBE32(ihdr, static_cast<uint32_t>(w));
    writeBE32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    writePngChunk(png, "IHDR", ihdr);
    writePngChunk(png, "IDAT", idat);
    writePngChunk(png, "IEND", {});

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
}

// Self-contained programmatic Animated GIF89a writer (uncompressed-symbol LZW stream)
void writeSyntheticAnimatedGIF(const std::string& path, int w, int h, int frameCount) {
    std::vector<uint8_t> gif;
    auto pushStr = [&](const char* s) { while (*s) gif.push_back(static_cast<uint8_t>(*s++)); };
    auto pushLE16 = [&](uint16_t v) { gif.push_back(v & 0xFF); gif.push_back((v >> 8) & 0xFF); };

    pushStr("GIF89a");
    pushLE16(static_cast<uint16_t>(w));
    pushLE16(static_cast<uint16_t>(h));
    gif.push_back(0x91); // GCT flag=1, color res=1, size=2^(1+1)=4 colors
    gif.push_back(0);    // bg index
    gif.push_back(0);    // aspect

    // 4-color Global Color Table: 0=bg, 1=red, 2=cyan, 3=yellow
    uint8_t gct[12] = {20, 24, 38,  255, 70, 50,  40, 210, 230,  250, 210, 40};
    gif.insert(gif.end(), gct, gct + 12);

    for (int fr = 0; fr < frameCount; ++fr) {
        // Graphic Control Extension
        gif.push_back(0x21); gif.push_back(0xF9); gif.push_back(4);
        gif.push_back(0x04); // disposal=1 (do not dispose)
        pushLE16(static_cast<uint16_t>(8 + (fr % 3) * 4)); // 80ms, 120ms, 160ms
        gif.push_back(0); // trans index
        gif.push_back(0); // block terminator

        // Image Descriptor
        gif.push_back(0x2C);
        pushLE16(0); pushLE16(0);
        pushLE16(static_cast<uint16_t>(w));
        pushLE16(static_cast<uint16_t>(h));
        gif.push_back(0); // no LCT

        // LZW min code size = 2 (clear=4, EOI=5)
        gif.push_back(2);
        // Emit clear code + raw 3-bit symbols (re-clearing every 2 symbols so code table stays 3-bit)
        std::vector<uint8_t> lzwBytes;
        uint32_t bitBuf = 0;
        int bitCnt = 0;
        auto pushCode = [&](int code) {
            bitBuf |= (static_cast<uint32_t>(code) << bitCnt);
            bitCnt += 3;
            while (bitCnt >= 8) {
                lzwBytes.push_back(static_cast<uint8_t>(bitBuf & 0xFF));
                bitBuf >>= 8;
                bitCnt -= 8;
            }
        };
        pushCode(4); // Clear
        int bx = (fr * 4) % std::max(1, w - 12);
        int countSinceClear = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t sym = 0;
                if (x >= bx && x < bx + 12 && y >= 6 && y < 24) {
                    sym = static_cast<uint8_t>(1 + (fr % 3));
                }
                pushCode(sym);
                if (++countSinceClear >= 2) {
                    pushCode(4); // Clear before code width grows to 4 bits
                    countSinceClear = 0;
                }
            }
        }
        pushCode(5); // EOI
        if (bitCnt > 0) lzwBytes.push_back(static_cast<uint8_t>(bitBuf & 0xFF));

        for (size_t i = 0; i < lzwBytes.size(); i += 250) {
            uint8_t sub = static_cast<uint8_t>(std::min<size_t>(250, lzwBytes.size() - i));
            gif.push_back(sub);
            gif.insert(gif.end(), lzwBytes.begin() + i, lzwBytes.begin() + i + sub);
        }
        gif.push_back(0); // block terminator
    }
    gif.push_back(0x3B); // Trailer

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(gif.data()), static_cast<std::streamsize>(gif.size()));
}

void writeSyntheticY4M(const std::string& path, int w, int h, int frames, int fps) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << "YUV4MPEG2 W" << w << " H" << h << " F" << fps << ":1 Ip A1:1 C420\n";
    std::vector<uint8_t> yuv(static_cast<size_t>(w) * h * 3 / 2, 128);
    for (int fr = 0; fr < frames; ++fr) {
        f << "FRAME\n";
        int bx = (fr * 4) % std::max(1, w - 16);
        int by = (fr * 2) % std::max(1, h - 16);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                bool inBox = (x >= bx && x < bx + 16 && y >= by && y < by + 16);
                yuv[y * w + x] = inBox ? 235 : static_cast<uint8_t>(24 + ((x + y) % 80));
            }
        }
        size_t ySize = static_cast<size_t>(w) * h;
        size_t uvSize = (w / 2) * (h / 2);
        std::fill(yuv.begin() + ySize, yuv.begin() + ySize + uvSize, static_cast<uint8_t>((fr * 13) % 200 + 28));
        std::fill(yuv.begin() + ySize + uvSize, yuv.end(), static_cast<uint8_t>(255 - ((fr * 11) % 180 + 30)));
        f.write(reinterpret_cast<const char*>(yuv.data()), yuv.size());
    }
}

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
    SHINY_CHECK(st.success && st.encodedFrames == 1);
    SHINY_CHECK(st.visualObjects < st.gridWidth * st.gridHeight);

    shiny::GmdValidationReport rep;
    SHINY_CHECK(shiny::importAndValidateGmd(cfg.outputGmdPath, rep) && rep.valid && rep.hasValidHeader);
    std::cout << "  PASS! (grid=" << st.gridWidth << "x" << st.gridHeight
              << ", merged visual objs=" << st.visualObjects << " < " << (st.gridWidth * st.gridHeight) << ")\n";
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
        SHINY_CHECK(st.success && !st.exportedFiles.empty());

        int sumObjs = 0, sumVis = 0, sumTrig = 0;
        for (const auto& fpath : st.exportedFiles) {
            shiny::GmdValidationReport rep;
            shiny::GDLevel parsed;
            bool ok = shiny::importAndValidateGmd(fpath, rep, &parsed);
            SHINY_CHECK(ok && rep.valid && rep.hasValidHeader);
            SHINY_CHECK(rep.maxGroupId >= 1 && rep.maxGroupId <= 9999);
            sumObjs += rep.totalObjects;
            sumVis += rep.visualObjects;
            sumTrig += rep.triggerObjects;
        }
        SHINY_CHECK(sumObjs == st.totalObjects);
        SHINY_CHECK(sumVis > 0 && sumTrig > 0);

        std::cout << "  - " << shiny::tierName(cfg.quality)
                  << ": grid=" << st.gridWidth << "x" << st.gridHeight
                  << ", fps=" << st.outputFps
                  << ", frames=" << st.encodedFrames
                  << ", objs=" << st.totalObjects
                  << " (vis=" << st.visualObjects << ", trig=" << st.triggerObjects << ")"
                  << ", bytes=" << st.exportedBytes << "\n";
        results.push_back(st);
    }

    SHINY_CHECK(results[0].gridWidth < results[1].gridWidth);
    SHINY_CHECK(results[1].gridWidth < results[2].gridWidth);
    SHINY_CHECK(results[2].gridWidth < results[3].gridWidth);
    SHINY_CHECK(results[3].gridWidth < results[4].gridWidth);
    SHINY_CHECK(results[4].outputFps >= results[0].outputFps);
    SHINY_CHECK(results[4].colorChannelsUsed > results[0].colorChannelsUsed);
    std::cout << "  PASS!\n";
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
    auto stCancel = engine.convert(cfg, cancel, [&](const shiny::ProgressState& ps) {
        if (ps.framesProcessed >= 10) cancel.store(true);
    });
    SHINY_CHECK(stCancel.cancelled);
    SHINY_CHECK(fs::exists(cfg.checkpointDir + "/checkpoint.sve"));

    cancel.store(false);
    cfg.resumeFromCheckpoint = true;
    auto stResume = engine.convert(cfg, cancel);
    SHINY_CHECK(stResume.success);
    SHINY_CHECK(!fs::exists(cfg.checkpointDir + "/checkpoint.sve"));
    std::cout << "  PASS! (Cancelled cleanly at chunk, then resumed & verified " << stResume.exportedBytes << " bytes)\n";
}

void testBudgetAutoSplit(const std::string& tmpDir, const std::string& y4mPath) {
    std::cout << "[TEST] Budget Enforcement & Auto-Split into Multiple .gmd Parts...\n";
    shiny::ShinyEngine engine;
    shiny::EngineConfig cfg;
    cfg.inputPath = y4mPath;
    cfg.outputGmdPath = tmpDir + "/split_test.gmd";
    cfg.quality = shiny::QualityTier::MEDIUM;
    cfg.maxObjectsBudget = 600;
    cfg.autoSplitIfOverBudget = true;

    std::atomic<bool> cancel{false};
    auto st = engine.convert(cfg, cancel);
    SHINY_CHECK(st.success && st.budgetAdjusted && st.exportedFiles.size() >= 2);
    for (const auto& f : st.exportedFiles) {
        shiny::GmdValidationReport rep;
        SHINY_CHECK(shiny::importAndValidateGmd(f, rep) && rep.valid);
    }
    std::cout << "  PASS! (Split into " << st.exportedFiles.size() << " verified .gmd parts)\n";
}

void testNativePngAndAnimatedGif(const std::string& tmpDir) {
    std::cout << "[TEST] Self-Contained Native PNG + Animated GIF89a + .gmd Round-Trip...\n";
    std::string pngPath = tmpDir + "/gen_sample.png";
    std::string gifPath = tmpDir + "/gen_anim.gif";
    writeSyntheticPNG(pngPath, 64, 36);
    writeSyntheticAnimatedGIF(gifPath, 48, 32, 8);

    shiny::ShinyEngine engine;
    std::atomic<bool> cancel{false};

    shiny::EngineConfig pngCfg;
    pngCfg.inputPath = pngPath;
    pngCfg.outputGmdPath = tmpDir + "/gen_png.gmd";
    pngCfg.levelName = "GenPNG";
    pngCfg.quality = shiny::QualityTier::ULTRA;
    auto pngSt = engine.convert(pngCfg, cancel);
    SHINY_CHECK(pngSt.success && pngSt.encodedFrames == 1);
    shiny::GmdValidationReport pngRep;
    SHINY_CHECK(shiny::importAndValidateGmd(pngCfg.outputGmdPath, pngRep) && pngRep.valid);

    shiny::EngineConfig gifCfg;
    gifCfg.inputPath = gifPath;
    gifCfg.outputGmdPath = tmpDir + "/gen_gif.gmd";
    gifCfg.levelName = "GenGIF";
    gifCfg.quality = shiny::QualityTier::MAX;
    auto gifSt = engine.convert(gifCfg, cancel);
    SHINY_CHECK(gifSt.success && gifSt.encodedFrames == 8);
    shiny::GmdValidationReport gifRep;
    SHINY_CHECK(shiny::importAndValidateGmd(gifCfg.outputGmdPath, gifRep) && gifRep.valid);
    std::cout << "  PASS! (PNG objs=" << pngSt.totalObjects << ", GIF frames=" << gifSt.encodedFrames
              << ", GIF objs=" << gifSt.totalObjects << ", bytes=" << gifSt.exportedBytes << ")\n";
}

void testFfmpegJpgAndMp4IfAvailable(const std::string& tmpDir) {
    if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) {
        std::cout << "[SKIP] ffmpeg not on PATH; skipping JPG/MP4 pipe tests.\n";
        return;
    }
    std::cout << "[TEST] Generated JPG + MP4 (24fps, 60fps, Moving 180-frame) + GD Playback Checks...\n";

    std::string jpgPath = tmpDir + "/gen_sample.jpg";
    std::string mp4_24  = tmpDir + "/gen_24fps.mp4";
    std::string mp4_60  = tmpDir + "/gen_60fps.mp4";
    std::string mp4_180 = tmpDir + "/gen_moving_180f.mp4";

    int ff_rc_1 = std::system(("ffmpeg -y -v error -f lavfi -i \"testsrc2=size=128x72:duration=0.1\" -frames:v 1 \"" + jpgPath + "\"").c_str()); SHINY_CHECK(ff_rc_1 == 0);
    int ff_rc_2 = std::system(("ffmpeg -y -v error -f lavfi -i \"testsrc2=size=320x180:rate=24:duration=1.5\" -pix_fmt yuv420p \"" + mp4_24 + "\"").c_str()); SHINY_CHECK(ff_rc_2 == 0);
    int ff_rc_3 = std::system(("ffmpeg -y -v error -f lavfi -i \"testsrc=size=320x180:rate=60:duration=1.0\" -pix_fmt yuv420p \"" + mp4_60 + "\"").c_str()); SHINY_CHECK(ff_rc_3 == 0);
    int ff_rc_4 = std::system(("ffmpeg -y -v error -f lavfi -i \"testsrc2=size=160x90:rate=30:duration=6.0\" -pix_fmt yuv420p \"" + mp4_180 + "\"").c_str()); SHINY_CHECK(ff_rc_4 == 0);

    shiny::ShinyEngine engine;
    std::atomic<bool> cancel{false};

    shiny::EngineConfig jpgCfg;
    jpgCfg.inputPath = jpgPath;
    jpgCfg.outputGmdPath = tmpDir + "/gen_jpg.gmd";
    jpgCfg.levelName = "GenJPG";
    jpgCfg.quality = shiny::QualityTier::HIGH;
    auto jpgSt = engine.convert(jpgCfg, cancel);
    SHINY_CHECK(jpgSt.success && jpgSt.encodedFrames == 1);
    std::cout << "  - JPG: objs=" << jpgSt.totalObjects << ", bytes=" << jpgSt.exportedBytes << "\n";

    shiny::EngineConfig cfg24;
    cfg24.inputPath = mp4_24;
    cfg24.outputGmdPath = tmpDir + "/gen_24fps.gmd";
    cfg24.levelName = "MP4_24fps";
    cfg24.quality = shiny::QualityTier::MEDIUM;
    auto st24 = engine.convert(cfg24, cancel);
    SHINY_CHECK(st24.success && st24.encodedFrames >= 20);
    shiny::GmdValidationReport rep24;
    SHINY_CHECK(shiny::importAndValidateGmd(cfg24.outputGmdPath, rep24) && rep24.valid && rep24.hasScreenLockTrigger);
    std::cout << "  - MP4 24fps (MEDIUM): frames=" << st24.encodedFrames << ", objs=" << st24.totalObjects
              << ", spawn=" << rep24.spawnTriggers << ", toggle=" << rep24.toggleTriggers << "\n";

    shiny::EngineConfig cfg60;
    cfg60.inputPath = mp4_60;
    cfg60.outputGmdPath = tmpDir + "/gen_60fps_max.gmd";
    cfg60.levelName = "MP4_60fps_MAX";
    cfg60.quality = shiny::QualityTier::MAX;
    auto st60 = engine.convert(cfg60, cancel);
    SHINY_CHECK(st60.success && st60.outputFps >= 59.0 && st60.encodedFrames == 60);
    std::cout << "  - MP4 60fps (MAX): fps=" << st60.outputFps << ", frames=" << st60.encodedFrames
              << ", objs=" << st60.totalObjects << ", bytes=" << st60.exportedBytes << "\n";

    shiny::EngineConfig cfg180;
    cfg180.inputPath = mp4_180;
    cfg180.outputGmdPath = tmpDir + "/gen_moving_180f.gmd";
    cfg180.levelName = "Moving180F";
    cfg180.quality = shiny::QualityTier::MEDIUM;
    cfg180.chunkSizeFrames = 45;
    auto st180 = engine.convert(cfg180, cancel);
    SHINY_CHECK(st180.success && st180.encodedFrames == 108);
    std::cout << "  - Moving 180-frame MP4 (MEDIUM): encoded=" << st180.encodedFrames
              << ", parts=" << st180.exportedFiles.size() << ", objs=" << st180.totalObjects << "\n";
    std::cout << "  PASS!\n";
}

} // namespace

int main() {
    fs::path tmpPath = fs::temp_directory_path() / "shiny_engine_repro_tests";
    fs::remove_all(tmpPath);
    fs::create_directories(tmpPath);
    std::string tmpDir = tmpPath.string();

    std::string y4mPath = tmpDir + "/motion_30fps.y4m";
    writeSyntheticY4M(y4mPath, 96, 54, 45, 30);

    testStaticImageAnd2DMerge(tmpDir);
    testQualityTierProgression(tmpDir, y4mPath);
    testCancelAndCheckpointResume(tmpDir, y4mPath);
    testBudgetAutoSplit(tmpDir, y4mPath);
    testNativePngAndAnimatedGif(tmpDir);
    testFfmpegJpgAndMp4IfAvailable(tmpDir);

    std::cout << "\nALL SHINY VIDEO ENGINE REPRODUCIBLE TESTS PASSED!\n";
    return 0;
}
