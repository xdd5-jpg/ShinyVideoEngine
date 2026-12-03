#include "engine.hpp"
#include "color_quantizer.hpp"
#include "frame_processor.hpp"
#include "media_decoder.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace shiny {

namespace {

constexpr float GD_1X_SPEED_UNITS_PER_SEC = 311.58f;
constexpr float GD_TRIGGER_START_X = 15.0f;
constexpr int GD_MAX_GROUP_ID = 9850;
constexpr int SCREEN_ROOT_GROUP = 1;
constexpr int BASE_FRAME_GROUP_START = 10;
constexpr int DYNAMIC_CHANNEL_BASE = 200;
constexpr int DYNAMIC_CHANNEL_MAX = 989;

double chooseOutputFps(const MediaInfo& info, const TierProfile& prof, double requestedFps) {
    if (info.type == MediaType::IMAGE_STATIC || info.estimatedFrames <= 1) return 1.0;
    double srcFps = (info.sourceFps > 0.1) ? info.sourceFps : 24.0;
    if (requestedFps > 0.1) {
        return std::min({requestedFps, srcFps, prof.maxFps});
    }
    return std::min(srcFps, prof.maxFps);
}

struct CheckpointState {
    int nextSourceFrame = 0;
    int partIndex = 1;
    int encodedFrames = 0;
    int deduplicatedFrames = 0;
};

bool saveCheckpoint(const std::string& path, const CheckpointState& cp) {
    if (path.empty()) return false;
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << cp.nextSourceFrame << " " << cp.partIndex << " "
      << cp.encodedFrames << " " << cp.deduplicatedFrames << "\n";
    return f.good();
}

bool loadCheckpoint(const std::string& path, CheckpointState& cp) {
    if (path.empty() || !fs::exists(path)) return false;
    std::ifstream f(path);
    if (!f) return false;
    return static_cast<bool>(f >> cp.nextSourceFrame >> cp.partIndex >> cp.encodedFrames >> cp.deduplicatedFrames);
}

} // namespace

EstimationResult ShinyEngine::estimate(const EngineConfig& cfg) const {
    EstimationResult res;
    if (!probeMedia(cfg.inputPath, res.media, res.error)) {
        return res;
    }

    res.profile = getTierProfile(cfg.quality);
    if (cfg.maxObjectsBudget > 0) res.profile.maxObjectsBudget = cfg.maxObjectsBudget;
    if (cfg.maxTriggersBudget > 0) res.profile.maxTriggersBudget = cfg.maxTriggersBudget;

    if (cfg.customGridWidth > 0 && cfg.customGridHeight > 0) {
        res.gridWidth = cfg.customGridWidth;
        res.gridHeight = cfg.customGridHeight;
    } else {
        computeAspectGrid(res.media.width, res.media.height,
                          res.profile.targetGridWidth, res.profile.targetGridHeight,
                          res.gridWidth, res.gridHeight);
    }

    res.outputFps = chooseOutputFps(res.media, res.profile, cfg.targetFps);
    if (res.media.type == MediaType::IMAGE_STATIC || res.media.estimatedFrames <= 1) {
        res.estimatedOutputFrames = 1;
    } else {
        res.estimatedOutputFrames = std::max(1, static_cast<int>(std::round(res.media.durationSec * res.outputFps)));
    }

    int gridPixels = res.gridWidth * res.gridHeight;
    int baseRects = std::max(1, static_cast<int>(gridPixels * 0.25));
    int deltaRects = std::max(1, static_cast<int>(gridPixels * 0.08));
    res.estimatedVisualObjects = baseRects + std::max(0, res.estimatedOutputFrames - 1) * deltaRects;
    res.estimatedTriggerObjects = (res.estimatedOutputFrames <= 1) ? 0 : res.estimatedOutputFrames * 4;

    int totalEst = res.estimatedVisualObjects + res.estimatedTriggerObjects;
    if (totalEst > res.profile.maxObjectsBudget || res.estimatedOutputFrames > 4500) {
        res.exceedsSingleLevelBudget = true;
        int byObj = std::max(1, (totalEst + res.profile.maxObjectsBudget - 1) / res.profile.maxObjectsBudget);
        int byGrp = std::max(1, (res.estimatedOutputFrames + 4499) / 4500);
        res.estimatedParts = std::max(byObj, byGrp);
    }
    res.ok = true;
    return res;
}

ConversionStats ShinyEngine::convert(
    const EngineConfig& cfg,
    std::atomic<bool>& cancelFlag,
    const ProgressCallback& progressCb
) {
    auto tStart = std::chrono::steady_clock::now();
    ConversionStats stats;

    std::string err;
    auto stream = openMediaStream(cfg.inputPath, cfg.targetFps > 0 ? cfg.targetFps : 24.0, err);
    if (!stream) {
        stats.errorMessage = err;
        return stats;
    }

    MediaInfo media = stream->info();
    TierProfile prof = getTierProfile(cfg.quality);
    if (cfg.maxObjectsBudget > 0) prof.maxObjectsBudget = cfg.maxObjectsBudget;
    if (cfg.maxTriggersBudget > 0) prof.maxTriggersBudget = cfg.maxTriggersBudget;
    if (cfg.chunkSizeFrames > 0) prof.chunkFrames = cfg.chunkSizeFrames;

    int gridW = 0, gridH = 0;
    if (cfg.customGridWidth > 0 && cfg.customGridHeight > 0) {
        gridW = cfg.customGridWidth;
        gridH = cfg.customGridHeight;
    } else {
        computeAspectGrid(media.width, media.height, prof.targetGridWidth, prof.targetGridHeight, gridW, gridH);
    }

    double outFps = chooseOutputFps(media, prof, cfg.targetFps);
    const bool useLab = (prof.quantize == QuantizeMode::CIELAB_KMEANS_PERCEPTUAL);

    stats.gridWidth = gridW;
    stats.gridHeight = gridH;
    stats.sourceFps = media.sourceFps;
    stats.outputFps = outFps;
    stats.sourceFrames = media.estimatedFrames;

    std::string cpFile;
    if (!cfg.checkpointDir.empty()) {
        std::error_code ec;
        fs::create_directories(cfg.checkpointDir, ec);
        cpFile = (fs::path(cfg.checkpointDir) / "checkpoint.sve").string();
    }

    CheckpointState cp;
    if (cfg.resumeFromCheckpoint && !cpFile.empty() && loadCheckpoint(cpFile, cp)) {
        stream->seekToFrame(cp.nextSourceFrame);
        stats.encodedFrames = cp.encodedFrames;
        stats.deduplicatedFrames = cp.deduplicatedFrames;
    }

    const float pixelWorldSize = cfg.screenWorldWidth / static_cast<float>(gridW);
    const float unitScale = pixelWorldSize / 30.0f;
    const float screenWorldHeight = pixelWorldSize * static_cast<float>(gridH);

    // Tile grid for zero-overdraw temporal replacement
    const int tileSz = std::max(2, prof.tileSize);
    const int tilesX = (gridW + tileSz - 1) / tileSz;
    const int tilesY = (gridH + tileSz - 1) / tileSz;
    const int numTiles = tilesX * tilesY;
    std::vector<int> tileActiveGroup(numTiles, 0);
    std::vector<int> tileColorChannel(numTiles, 0);
    std::vector<int> tileGeoW(numTiles, 0);
    std::vector<int> tileGeoH(numTiles, 0);

    auto buildPartPath = [&](int partIdx) -> std::string {
        if (partIdx == 1) return cfg.outputGmdPath;
        fs::path p(cfg.outputGmdPath);
        return (p.parent_path() / (p.stem().string() + "_part" + std::to_string(partIdx) + p.extension().string())).string();
    };

    GDLevel level;
    auto initLevelPart = [&](int partIdx) {
        level = GDLevel{};
        level.name = (partIdx > 1) ? (cfg.levelName + " (Part " + std::to_string(partIdx) + ")") : cfg.levelName;
        level.creator = cfg.creatorName;
        std::fill(tileActiveGroup.begin(), tileActiveGroup.end(), 0);
        std::fill(tileColorChannel.begin(), tileColorChannel.end(), 0);
        std::fill(tileGeoW.begin(), tileGeoW.end(), 0);
        std::fill(tileGeoH.begin(), tileGeoH.end(), 0);

        if (cfg.lockScreenToPlayer && media.estimatedFrames > 1) {
            GDObject mv;
            mv.id = 901; // Move Trigger: lock Screen Root Group (Group 1) to Player X
            mv.x = GD_TRIGGER_START_X;
            mv.y = -105.0f;
            mv.targetGroup = SCREEN_ROOT_GROUP;
            mv.duration = 999.0f;
            mv.lockToPlayerX = true;
            level.objects.push_back(std::move(mv));
        }
    };
    initLevelPart(cp.partIndex);

    int nextGroupId = BASE_FRAME_GROUP_START;
    int nextDynChan = DYNAMIC_CHANNEL_BASE;
    int partVisualObjs = 0;
    int partTriggerObjs = (cfg.lockScreenToPlayer && media.estimatedFrames > 1) ? 1 : 0;
    int partEncodedFrames = 0;

    std::vector<ColorRGBA> globalPalette;
    FrameRGBA prevQuantized;
    double nextSampleTime = (cp.nextSourceFrame > 0 && outFps > 0.0) ? (cp.nextSourceFrame / std::max(1.0, media.sourceFps)) : 0.0;
    const double sampleStep = (outFps > 0.0) ? (1.0 / outFps) : 1.0;

    int srcIdx = cp.nextSourceFrame;
    int totalChunks = std::max(1, (media.estimatedFrames + prof.chunkFrames - 1) / prof.chunkFrames);

    auto flushLevelPart = [&](int partIdx) -> bool {
        if (level.objects.empty()) return true;
        std::string outPath = buildPartPath(partIdx);
        GmdValidationReport rep;
        std::string expErr;
        if (!exportGmdVerified(level, outPath, rep, expErr)) {
            stats.errorMessage = expErr;
            return false;
        }
        stats.exportedFiles.push_back(outPath);
        stats.exportedBytes += rep.fileBytes;
        stats.totalObjects += rep.totalObjects;
        stats.visualObjects += rep.visualObjects;
        stats.triggerObjects += rep.triggerObjects;
        stats.groupsUsed = std::max(stats.groupsUsed, rep.maxGroupId);
        return true;
    };

    auto emitRectToLevel = [&](const Rect2D& r, int tileGrp, int dynChannel) {
        GDObject obj;
        obj.id = 211;
        obj.x = cfg.originX + (static_cast<float>(r.x) + r.w * 0.5f) * pixelWorldSize;
        obj.y = cfg.originY + screenWorldHeight - (static_cast<float>(r.y) + r.h * 0.5f) * pixelWorldSize;
        obj.scaleX = r.w * unitScale;
        obj.scaleY = r.h * unitScale;
        if (dynChannel >= DYNAMIC_CHANNEL_BASE) {
            obj.colorChannel = dynChannel;
            obj.useHsv = false;
        } else {
            obj.colorChannel = 199; // Pure Red base so GD HSV (H/S/V) renders full 24-bit RGB
            obj.useHsv = true;
            obj.hsv = rgbToGdHsv(r.color.r, r.color.g, r.color.b);
        }
        obj.zLayer = 5;
        obj.zOrder = 1;
        obj.groups.push_back(SCREEN_ROOT_GROUP);
        if (tileGrp > 0) obj.groups.push_back(tileGrp);
        level.objects.push_back(std::move(obj));
        partVisualObjs++;
    };

    FrameRGBA rawFrame;
    while (stream->nextFrame(rawFrame)) {
        if (cancelFlag.load()) {
            stats.cancelled = true;
            stats.errorMessage = "Conversion cancelled by user";
            saveCheckpoint(cpFile, cp);
            return stats;
        }

        if (media.type != MediaType::IMAGE_STATIC && media.estimatedFrames > 1 && outFps + 1e-3 < std::max(1.0, media.sourceFps)) {
            if (rawFrame.timestampSec + 1e-5 < nextSampleTime && srcIdx > 0) {
                srcIdx++;
                if (srcIdx % prof.chunkFrames == 0) {
                    cp.nextSourceFrame = srcIdx;
                    cp.encodedFrames = stats.encodedFrames;
                    cp.deduplicatedFrames = stats.deduplicatedFrames;
                    saveCheckpoint(cpFile, cp);
                    if (progressCb) {
                        ProgressState ps;
                        ps.framesProcessed = srcIdx;
                        ps.totalFrames = std::max(srcIdx, media.estimatedFrames);
                        ps.currentChunk = (srcIdx / std::max(1, prof.chunkFrames)) + 1;
                        ps.totalChunks = totalChunks;
                        ps.stage = "Encoding (" + std::string(tierName(cfg.quality)) + ")";
                        progressCb(ps);
                    }
                }
                continue;
            }
            nextSampleTime += sampleStep;
        }

        FrameRGBA scaled = resampleFrame(rawFrame, gridW, gridH, prof.resample);
        if (globalPalette.empty()) {
            globalPalette = buildPalette(scaled.pixels, gridW, gridH, prof.maxPaletteColors, prof.quantize);
            level.paletteChannels = globalPalette;
            stats.colorChannelsUsed = static_cast<int>(globalPalette.size());
        } else if (prof.tier >= QualityTier::HIGH && (partEncodedFrames % 30 == 0)) {
            auto scenePal = buildPalette(scaled.pixels, gridW, gridH, prof.maxPaletteColors, prof.quantize);
            if (!scenePal.empty()) globalPalette = std::move(scenePal);
        }

        applyPaletteToFrame(scaled, globalPalette, useLab, prof.enablePerceptualDither, prof.preserveAlpha);

        if (prof.enableFrameDedup && prevQuantized.valid()) {
            FrameDiffStats diff = compareFrames(prevQuantized, scaled, prof.deltaThreshold, useLab);
            bool skipFrame = false;
            if (prof.tier >= QualityTier::ULTRA) {
                // ULTRA/MAX: never drop frames with localized pixel changes (e.g. 60fps counters, text, small motion)
                skipFrame = (diff.changedPixels == 0 && diff.meanDelta < 0.15f);
            } else {
                skipFrame = (diff.changedPixels == 0 || (diff.changedRatio < 0.001f && diff.meanDelta < prof.deltaThreshold * 0.10f));
            }
            if (skipFrame) {
                stats.deduplicatedFrames++;
                srcIdx++;
                continue;
            }
        }

        // Budget & Group ID safety check before encoding this frame
        int estTileOverhead = numTiles * 2 + 16;
        if ((partVisualObjs + partTriggerObjs >= prof.maxObjectsBudget ||
             partTriggerObjs >= prof.maxTriggersBudget ||
             nextGroupId + estTileOverhead >= GD_MAX_GROUP_ID) && partEncodedFrames > 0) {
            if (cfg.autoSplitIfOverBudget) {
                if (!flushLevelPart(cp.partIndex)) return stats;
                cp.partIndex++;
                initLevelPart(cp.partIndex);
                level.paletteChannels = globalPalette;
                nextGroupId = BASE_FRAME_GROUP_START;
                nextDynChan = DYNAMIC_CHANNEL_BASE;
                partVisualObjs = 0;
                partTriggerObjs = (cfg.lockScreenToPlayer && media.estimatedFrames > 1) ? 1 : 0;
                partEncodedFrames = 0;
                prevQuantized = FrameRGBA{};
                stats.budgetAdjusted = true;
                stats.adjustmentNote = "Split into multiple .gmd parts to stay within GD object/group limits.";
            } else {
                stats.budgetAdjusted = true;
                stats.adjustmentNote = "Stopped early to respect strict single-level object/trigger budget.";
                break;
            }
        }

        const bool isFirstFrameInPart = !prevQuantized.valid();
        int frameBatchTrigGroup = (media.estimatedFrames > 1 && !isFirstFrameInPart) ? nextGroupId++ : 0;
        bool frameEmittedTriggers = false;
        const float trigX = cfg.useSpawnClock ? GD_TRIGGER_START_X
                                              : std::max(GD_TRIGGER_START_X, static_cast<float>(rawFrame.timestampSec * GD_1X_SPEED_UNITS_PER_SEC));

        for (int ty = 0; ty < tilesY; ++ty) {
            for (int tx = 0; tx < tilesX; ++tx) {
                int tIdx = ty * tilesX + tx;
                int x0 = tx * tileSz;
                int y0 = ty * tileSz;
                int x1 = std::min(gridW, x0 + tileSz);
                int y1 = std::min(gridH, y0 + tileSz);
                int tw = x1 - x0;
                int th = y1 - y0;

                // Check if tile changed compared to prevQuantized
                if (!isFirstFrameInPart && prof.enableTemporalDelta) {
                    int changed = 0;
                    double sumD = 0.0;
                    for (int py = y0; py < y1; ++py) {
                        for (int px = x0; px < x1; ++px) {
                            size_t i4 = (static_cast<size_t>(py) * gridW + px) * 4;
                            ColorRGBA ca{prevQuantized.pixels[i4], prevQuantized.pixels[i4 + 1], prevQuantized.pixels[i4 + 2], prevQuantized.pixels[i4 + 3]};
                            ColorRGBA cb{scaled.pixels[i4], scaled.pixels[i4 + 1], scaled.pixels[i4 + 2], scaled.pixels[i4 + 3]};
                            float d = perceptualDistance(ca, cb, useLab);
                            sumD += d;
                            if (d > prof.deltaThreshold) changed++;
                        }
                    }
                    double meanD = sumD / std::max(1, tw * th);
                    if (changed == 0 && meanD <= prof.deltaThreshold * 0.25) {
                        continue; // Static tile: 0 objects, 0 triggers!
                    }
                }

                // Extract & merge rectangles strictly within this tile
                std::vector<uint8_t> tileMask(static_cast<size_t>(gridW) * gridH, 0);
                for (int py = y0; py < y1; ++py) {
                    for (int px = x0; px < x1; ++px) {
                        tileMask[static_cast<size_t>(py) * gridW + px] = 1;
                    }
                }
                auto rects = mergeRectangles(scaled, &tileMask, prof.mergeTolerance, useLab, prof.preserveAlpha);

                // MAX/ULTRA Color-Channel In-Place Mutation (Color Trigger 899)
                if (!isFirstFrameInPart && prof.enableColorChannelReuse &&
                    tileColorChannel[tIdx] >= DYNAMIC_CHANNEL_BASE &&
                    rects.size() == 1 && rects[0].w == tileGeoW[tIdx] && rects[0].h == tileGeoH[tIdx] &&
                    rects[0].w == tw && rects[0].h == th) {
                    GDObject colTrig;
                    colTrig.id = 899;
                    colTrig.x = trigX;
                    colTrig.y = -45.0f;
                    colTrig.targetColorChannel = tileColorChannel[tIdx];
                    colTrig.trigR = rects[0].color.r;
                    colTrig.trigG = rects[0].color.g;
                    colTrig.trigB = rects[0].color.b;
                    colTrig.duration = 0.0f;
                    colTrig.opacity = 1.0f;
                    colTrig.spawnTriggered = cfg.useSpawnClock;
                    colTrig.multiTrigger = true;
                    if (cfg.useSpawnClock) colTrig.groups.push_back(frameBatchTrigGroup);
                    level.objects.push_back(std::move(colTrig));
                    partTriggerObjs++;
                    stats.colorMutationsUsed++;
                    frameEmittedTriggers = true;
                    continue;
                }

                // Toggle OFF previous tile group (Zero Overdraw!)
                if (!isFirstFrameInPart && tileActiveGroup[tIdx] > 0) {
                    GDObject togOff;
                    togOff.id = 1049;
                    togOff.x = trigX;
                    togOff.y = -30.0f;
                    togOff.targetGroup = tileActiveGroup[tIdx];
                    togOff.activateGroup = false;
                    togOff.spawnTriggered = cfg.useSpawnClock;
                    if (cfg.useSpawnClock) togOff.groups.push_back(frameBatchTrigGroup);
                    level.objects.push_back(std::move(togOff));
                    partTriggerObjs++;
                    frameEmittedTriggers = true;
                    tileActiveGroup[tIdx] = 0;
                    tileColorChannel[tIdx] = 0;
                }

                if (!rects.empty()) {
                    int newTileGrp = nextGroupId++;
                    int dynChan = 0;
                    if (prof.enableColorChannelReuse && rects.size() == 1 &&
                        rects[0].w == tw && rects[0].h == th && nextDynChan <= DYNAMIC_CHANNEL_MAX) {
                        dynChan = nextDynChan++;
                        level.dynamicTileChannels.push_back(rects[0].color);
                        tileColorChannel[tIdx] = dynChan;
                        tileGeoW[tIdx] = tw;
                        tileGeoH[tIdx] = th;
                    }

                    for (const auto& r : rects) {
                        emitRectToLevel(r, newTileGrp, dynChan);
                    }
                    tileActiveGroup[tIdx] = newTileGrp;

                    if (!isFirstFrameInPart && media.estimatedFrames > 1) {
                        // Hide new tile at start (X=15)
                        GDObject initOff;
                        initOff.id = 1049;
                        initOff.x = GD_TRIGGER_START_X;
                        initOff.y = -15.0f;
                        initOff.targetGroup = newTileGrp;
                        initOff.activateGroup = false;
                        level.objects.push_back(std::move(initOff));
                        partTriggerObjs++;

                        // Reveal at frame timestamp
                        GDObject togOn;
                        togOn.id = 1049;
                        togOn.x = trigX;
                        togOn.y = -60.0f;
                        togOn.targetGroup = newTileGrp;
                        togOn.activateGroup = true;
                        togOn.spawnTriggered = cfg.useSpawnClock;
                        if (cfg.useSpawnClock) togOn.groups.push_back(frameBatchTrigGroup);
                        level.objects.push_back(std::move(togOn));
                        partTriggerObjs++;
                        frameEmittedTriggers = true;
                    }
                }
            }
        }

        // One Spawn Trigger (1268) fires all Toggle/Color triggers for this frame!
        if (cfg.useSpawnClock && frameEmittedTriggers && frameBatchTrigGroup > 0) {
            GDObject sp;
            sp.id = 1268;
            sp.x = GD_TRIGGER_START_X;
            sp.y = -75.0f;
            sp.targetGroup = frameBatchTrigGroup;
            sp.spawnDelay = static_cast<float>(rawFrame.timestampSec);
            level.objects.push_back(std::move(sp));
            partTriggerObjs++;
        }

        prevQuantized = std::move(scaled);
        partEncodedFrames++;
        stats.encodedFrames++;
        srcIdx++;

        if ((srcIdx % prof.chunkFrames == 0) || srcIdx == media.estimatedFrames) {
            cp.nextSourceFrame = srcIdx;
            cp.encodedFrames = stats.encodedFrames;
            cp.deduplicatedFrames = stats.deduplicatedFrames;
            saveCheckpoint(cpFile, cp);

            if (progressCb) {
                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(now - tStart).count();
                double rate = (elapsed > 0.05 && srcIdx > 0) ? (srcIdx / elapsed) : 1.0;
                double eta = (media.estimatedFrames > srcIdx) ? ((media.estimatedFrames - srcIdx) / rate) : 0.0;
                ProgressState ps;
                ps.framesProcessed = srcIdx;
                ps.totalFrames = std::max(srcIdx, media.estimatedFrames);
                ps.currentChunk = (srcIdx / std::max(1, prof.chunkFrames)) + 1;
                ps.totalChunks = totalChunks;
                ps.elapsedSec = elapsed;
                ps.etaSec = eta;
                ps.stage = "Encoding (" + std::string(tierName(cfg.quality)) + ")";
                progressCb(ps);
            }
        }
    }

    if (stats.encodedFrames == 0) {
        stats.errorMessage = "No frames were decoded from input media";
        return stats;
    }

    if (progressCb) {
        ProgressState ps;
        ps.framesProcessed = media.estimatedFrames;
        ps.totalFrames = media.estimatedFrames;
        ps.currentChunk = totalChunks;
        ps.totalChunks = totalChunks;
        ps.stage = "Exporting & Validating .gmd";
        progressCb(ps);
    }

    if (!flushLevelPart(cp.partIndex)) return stats;

    if (!cpFile.empty()) {
        std::error_code ec;
        fs::remove(cpFile, ec);
    }

    auto tEnd = std::chrono::steady_clock::now();
    stats.elapsedSec = std::chrono::duration<double>(tEnd - tStart).count();
    stats.success = true;
    return stats;
}

} // namespace shiny
