#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <atomic>

namespace shiny {

enum class QualityTier : uint8_t {
    LOW = 0,
    MEDIUM = 1,
    HIGH = 2,
    ULTRA = 3,
    MAX = 4
};

inline const char* tierName(QualityTier t) {
    switch (t) {
        case QualityTier::LOW:    return "LOW";
        case QualityTier::MEDIUM: return "MEDIUM";
        case QualityTier::HIGH:   return "HIGH";
        case QualityTier::ULTRA:  return "ULTRA";
        case QualityTier::MAX:    return "MAX";
    }
    return "MEDIUM";
}

enum class MediaType : uint8_t {
    UNKNOWN = 0,
    IMAGE_STATIC,
    GIF_ANIMATED,
    VIDEO_STREAM,
    IMAGE_SEQUENCE
};

enum class ResampleMode : uint8_t {
    NEAREST = 0,
    BILINEAR,
    AREA_BOX,
    LANCZOS3
};

enum class QuantizeMode : uint8_t {
    UNIFORM_POSTERIZE = 0,
    MEDIAN_CUT,
    MEDIAN_CUT_KMEANS_RGB,
    CIELAB_KMEANS_PERCEPTUAL
};

struct ColorRGBA {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    bool operator==(const ColorRGBA& o) const {
        return r == o.r && g == o.g && b == o.b && a == o.a;
    }
};

struct FrameRGBA {
    int width = 0;
    int height = 0;
    double timestampSec = 0.0;
    double durationSec = 0.0;
    std::vector<uint8_t> pixels; // width * height * 4 (RGBA)

    bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * height * 4;
    }
};

struct MediaInfo {
    std::string path;
    MediaType type = MediaType::UNKNOWN;
    int width = 0;
    int height = 0;
    double durationSec = 0.0;
    double sourceFps = 0.0;
    int estimatedFrames = 0;
    bool hasAlpha = false;
    std::string formatLabel;
};

struct Rect2D {
    int x = 0;
    int y = 0;
    int w = 1;
    int h = 1;
    ColorRGBA color{};
    uint16_t colorChannel = 1004;
};

struct TierProfile {
    QualityTier tier = QualityTier::MEDIUM;
    std::string displayName;
    std::string description;
    int targetGridWidth = 48;
    int targetGridHeight = 27;
    double maxFps = 15.0;
    int maxPaletteColors = 32;
    int maxObjectsBudget = 40000;
    int maxTriggersBudget = 8000;
    int chunkFrames = 60;
    int tileSize = 8; // Spatial tile size for zero-overdraw delta replacement
    ResampleMode resample = ResampleMode::AREA_BOX;
    QuantizeMode quantize = QuantizeMode::MEDIAN_CUT;
    float deltaThreshold = 12.0f; // perceptual threshold for frame diff
    float mergeTolerance = 6.0f;  // color tolerance for 2D rect merging
    bool enableFrameDedup = true;
    bool enableTemporalDelta = true;
    bool enableStaticRegionCache = false;
    bool enableColorChannelReuse = false;
    bool enablePerceptualDither = false;
    bool enableMotionAdaptiveFps = false;
    bool preserveAlpha = false;
};

struct EngineConfig {
    std::string inputPath;
    std::string outputGmdPath;
    std::string levelName = "Shiny Video";
    std::string creatorName = "ShinyVideoEngine";
    std::string checkpointDir;

    QualityTier quality = QualityTier::MEDIUM;
    int customGridWidth = 0;   // 0 = auto from quality preset + aspect ratio
    int customGridHeight = 0;  // 0 = auto
    double targetFps = 0.0;    // 0.0 = auto-detect optimal FPS
    int maxObjectsBudget = 0;  // 0 = use preset budget
    int maxTriggersBudget = 0; // 0 = use preset budget
    float screenWorldWidth = 360.0f; // GD world units (12 blocks * 30)
    float originX = 120.0f;
    float originY = 90.0f;
    bool useSpawnClock = true;        // true = Spawn trigger delays (works stationary or moving)
    bool lockScreenToPlayer = true;   // true = Move trigger 901 locks Group 1 to Player X
    bool autoSplitIfOverBudget = true;
    bool resumeFromCheckpoint = false;
    int chunkSizeFrames = 0;          // 0 = use preset
};

struct ProgressState {
    int framesProcessed = 0;
    int totalFrames = 0;
    int currentChunk = 0;
    int totalChunks = 0;
    double elapsedSec = 0.0;
    double etaSec = 0.0;
    std::string stage = "Idle";
    float percent() const {
        if (totalFrames <= 0) return 0.0f;
        float p = 100.0f * static_cast<float>(framesProcessed) / static_cast<float>(totalFrames);
        return p > 100.0f ? 100.0f : p;
    }
};

struct ConversionStats {
    bool success = false;
    bool cancelled = false;
    std::string errorMessage;
    std::vector<std::string> exportedFiles;

    int gridWidth = 0;
    int gridHeight = 0;
    double sourceFps = 0.0;
    double outputFps = 0.0;
    int sourceFrames = 0;
    int encodedFrames = 0;
    int deduplicatedFrames = 0;
    int totalObjects = 0;
    int visualObjects = 0;
    int triggerObjects = 0;
    int colorMutationsUsed = 0; // Color Trigger 899 in-place updates (MAX/ULTRA)
    int groupsUsed = 0;
    int colorChannelsUsed = 0;
    uint64_t exportedBytes = 0;
    double elapsedSec = 0.0;
    bool budgetAdjusted = false;
    std::string adjustmentNote;
};

using ProgressCallback = std::function<void(const ProgressState&)>;

} // namespace shiny
