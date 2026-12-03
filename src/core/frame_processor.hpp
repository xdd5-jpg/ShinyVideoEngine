#pragma once

#include "types.hpp"
#include <vector>

namespace shiny {

FrameRGBA resampleFrame(const FrameRGBA& src, int targetW, int targetH, ResampleMode mode);

// Returns average perceptual delta [0..100] and fraction of changed pixels [0..1]
struct FrameDiffStats {
    float meanDelta = 0.0f;
    float changedRatio = 0.0f;
    int changedPixels = 0;
};

FrameDiffStats compareFrames(
    const FrameRGBA& a,
    const FrameRGBA& b,
    float pixelThreshold,
    bool useLab
);

// Greedy 2D maximal rectangle merging on an RGBA frame.
// If mask != nullptr, only pixels where mask[y*w + x] != 0 are emitted.
std::vector<Rect2D> mergeRectangles(
    const FrameRGBA& frame,
    const std::vector<uint8_t>* mask,
    float colorTolerance,
    bool useLab,
    bool preserveAlpha
);

} // namespace shiny
