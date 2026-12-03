#pragma once

#include "types.hpp"
#include <string>
#include <vector>

namespace shiny {

struct GDObject {
    int id = 211;
    float x = 0.0f;
    float y = 0.0f;
    int colorChannel = 1004;
    bool useHsv = false;
    std::string hsv;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    int zLayer = 5;
    int zOrder = 1;
    bool dontFade = true;
    bool dontEnter = true;
    std::vector<int> groups;

    // Trigger fields
    int targetGroup = 0;
    bool activateGroup = true;
    float duration = 0.0f;
    float spawnDelay = 0.0f;
    bool spawnTriggered = false;
    bool multiTrigger = false;
    int targetColorChannel = 0;
    uint8_t trigR = 255, trigG = 255, trigB = 255;
    float opacity = 1.0f;

    // Move Trigger (901) fields
    float moveX = 0.0f;
    float moveY = 0.0f;
    bool lockToPlayerX = false;
    bool lockToPlayerY = false;

    std::string serialize() const;
};

struct GDLevel {
    std::string name = "Shiny Video";
    std::string creator = "ShinyVideoEngine";
    std::vector<ColorRGBA> paletteChannels;
    std::vector<ColorRGBA> dynamicTileChannels; // Dedicated channels 101..900 for MAX Color Trigger 899
    std::vector<GDObject> objects;

    std::string buildLevelString() const;
};

struct GmdValidationReport {
    bool valid = false;
    uint64_t fileBytes = 0;
    size_t decompressedBytes = 0;
    int totalObjects = 0;
    int visualObjects = 0;
    int triggerObjects = 0;
    int toggleTriggers = 0;
    int spawnTriggers = 0;
    int colorTriggers = 0;
    int moveTriggers = 0;
    int maxGroupId = 0;
    int maxColorChannel = 0;
    bool hasScreenLockTrigger = false;
    bool hasValidHeader = false;
    std::string levelName;
    std::string error;
};

std::string base64UrlEncode(const std::vector<uint8_t>& data);
bool base64UrlDecode(const std::string& input, std::vector<uint8_t>& out);
bool gzipCompress(const std::string& input, std::vector<uint8_t>& out);
bool gzipDecompress(const std::vector<uint8_t>& input, std::string& out);

bool exportGmdVerified(
    const GDLevel& level,
    const std::string& outputPath,
    GmdValidationReport& outReport,
    std::string& outError
);

bool importAndValidateGmd(
    const std::string& gmdPath,
    GmdValidationReport& outReport,
    GDLevel* outParsedLevel = nullptr
);

} // namespace shiny
