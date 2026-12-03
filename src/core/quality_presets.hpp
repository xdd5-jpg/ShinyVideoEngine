#pragma once

#include "types.hpp"
#include <algorithm>
#include <cmath>

namespace shiny {

inline TierProfile getTierProfile(QualityTier tier) {
    TierProfile p;
    p.tier = tier;
    switch (tier) {
        case QualityTier::LOW:
            p.displayName = "LOW (Efficiency)";
            p.description = "Low RAM & minimal objects; nearest resample, posterized palette, frame dedup, 12 FPS cap.";
            p.targetGridWidth = 32;
            p.targetGridHeight = 18;
            p.maxFps = 12.0;
            p.maxPaletteColors = 16;
            p.maxObjectsBudget = 12000;
            p.maxTriggersBudget = 3000;
            p.chunkFrames = 30;
            p.tileSize = 16;
            p.resample = ResampleMode::NEAREST;
            p.quantize = QuantizeMode::UNIFORM_POSTERIZE;
            p.deltaThreshold = 22.0f;
            p.mergeTolerance = 14.0f;
            p.enableFrameDedup = true;
            p.enableTemporalDelta = true;
            p.enableStaticRegionCache = false;
            p.enableColorChannelReuse = false;
            p.enablePerceptualDither = false;
            p.enableMotionAdaptiveFps = false;
            p.preserveAlpha = false;
            break;

        case QualityTier::MEDIUM:
            p.displayName = "MEDIUM (Balanced)";
            p.description = "Bilinear resample, Median-Cut palette, tile-delta zero-overdraw, up to 18 FPS.";
            p.targetGridWidth = 48;
            p.targetGridHeight = 27;
            p.maxFps = 18.0;
            p.maxPaletteColors = 32;
            p.maxObjectsBudget = 32000;
            p.maxTriggersBudget = 7500;
            p.chunkFrames = 45;
            p.tileSize = 12;
            p.resample = ResampleMode::BILINEAR;
            p.quantize = QuantizeMode::MEDIAN_CUT;
            p.deltaThreshold = 14.0f;
            p.mergeTolerance = 8.0f;
            p.enableFrameDedup = true;
            p.enableTemporalDelta = true;
            p.enableStaticRegionCache = true;
            p.enableColorChannelReuse = false;
            p.enablePerceptualDither = false;
            p.enableMotionAdaptiveFps = false;
            p.preserveAlpha = true;
            break;

        case QualityTier::HIGH:
            p.displayName = "HIGH (Detailed)";
            p.description = "Area-box resample, K-means RGB palette, 8x8 tile-delta cache, motion-adaptive 24 FPS.";
            p.targetGridWidth = 64;
            p.targetGridHeight = 36;
            p.maxFps = 24.0;
            p.maxPaletteColors = 64;
            p.maxObjectsBudget = 60000;
            p.maxTriggersBudget = 14000;
            p.chunkFrames = 60;
            p.tileSize = 8;
            p.resample = ResampleMode::AREA_BOX;
            p.quantize = QuantizeMode::MEDIAN_CUT_KMEANS_RGB;
            p.deltaThreshold = 9.0f;
            p.mergeTolerance = 4.5f;
            p.enableFrameDedup = true;
            p.enableTemporalDelta = true;
            p.enableStaticRegionCache = true;
            p.enableColorChannelReuse = true;
            p.enablePerceptualDither = false;
            p.enableMotionAdaptiveFps = true;
            p.preserveAlpha = true;
            break;

        case QualityTier::ULTRA:
            p.displayName = "ULTRA (Advanced)";
            p.description = "Lanczos-3, CIELAB perceptual K-means, damped dithering, 6x6 tile-delta + color mutation, 30 FPS.";
            p.targetGridWidth = 84;
            p.targetGridHeight = 48;
            p.maxFps = 30.0;
            p.maxPaletteColors = 96;
            p.maxObjectsBudget = 95000;
            p.maxTriggersBudget = 22000;
            p.chunkFrames = 60;
            p.tileSize = 6;
            p.resample = ResampleMode::LANCZOS3;
            p.quantize = QuantizeMode::CIELAB_KMEANS_PERCEPTUAL;
            p.deltaThreshold = 5.5f;
            p.mergeTolerance = 2.5f;
            p.enableFrameDedup = true;
            p.enableTemporalDelta = true;
            p.enableStaticRegionCache = true;
            p.enableColorChannelReuse = true;
            p.enablePerceptualDither = true;
            p.enableMotionAdaptiveFps = true;
            p.preserveAlpha = true;
            break;

        case QualityTier::MAX:
            p.displayName = "MAX (Flagship Engine)";
            p.description = "Lanczos-3 + CIELAB K-means + damped dithering + 4x4 zero-overdraw tile-delta + Color Trigger 899 mutation, up to 60 FPS.";
            p.targetGridWidth = 112;
            p.targetGridHeight = 63;
            p.maxFps = 60.0;
            p.maxPaletteColors = 160;
            p.maxObjectsBudget = 140000;
            p.maxTriggersBudget = 35000;
            p.chunkFrames = 48;
            p.tileSize = 4;
            p.resample = ResampleMode::LANCZOS3;
            p.quantize = QuantizeMode::CIELAB_KMEANS_PERCEPTUAL;
            p.deltaThreshold = 3.2f;
            p.mergeTolerance = 1.2f;
            p.enableFrameDedup = true;
            p.enableTemporalDelta = true;
            p.enableStaticRegionCache = true;
            p.enableColorChannelReuse = true;
            p.enablePerceptualDither = true;
            p.enableMotionAdaptiveFps = true;
            p.preserveAlpha = true;
            break;
    }
    return p;
}

inline void computeAspectGrid(int srcW, int srcH, int maxW, int maxH, int& outW, int& outH) {
    if (srcW <= 0 || srcH <= 0) {
        outW = maxW;
        outH = maxH;
        return;
    }
    double aspect = static_cast<double>(srcW) / static_cast<double>(srcH);
    double targetAspect = static_cast<double>(maxW) / static_cast<double>(maxH);
    if (aspect >= targetAspect) {
        outW = maxW;
        outH = std::max(1, static_cast<int>(std::round(maxW / aspect)));
    } else {
        outH = maxH;
        outW = std::max(1, static_cast<int>(std::round(maxH * aspect)));
    }
}

} // namespace shiny
