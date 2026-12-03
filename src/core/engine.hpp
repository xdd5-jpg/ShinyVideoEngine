#pragma once

#include "types.hpp"
#include "quality_presets.hpp"
#include "gd_level.hpp"
#include <atomic>
#include <string>
#include <vector>

namespace shiny {

struct EstimationResult {
    bool ok = false;
    std::string error;
    MediaInfo media;
    TierProfile profile;
    int gridWidth = 0;
    int gridHeight = 0;
    double outputFps = 0.0;
    int estimatedOutputFrames = 0;
    int estimatedVisualObjects = 0;
    int estimatedTriggerObjects = 0;
    bool exceedsSingleLevelBudget = false;
    int estimatedParts = 1;
};

class ShinyEngine {
public:
    ShinyEngine() = default;

    // Fast pre-flight analysis & estimation without full decode
    EstimationResult estimate(const EngineConfig& cfg) const;

    // Runs full chunked conversion + verified .gmd export
    ConversionStats convert(
        const EngineConfig& cfg,
        std::atomic<bool>& cancelFlag,
        const ProgressCallback& progressCb = nullptr
    );
};

} // namespace shiny
