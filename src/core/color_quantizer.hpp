#pragma once

#include "types.hpp"
#include <vector>

namespace shiny {

struct LabColor {
    float L = 0.0f;
    float a = 0.0f;
    float b = 0.0f;
};

LabColor rgbToLab(uint8_t r, uint8_t g, uint8_t b);
float perceptualDistance(const ColorRGBA& c1, const ColorRGBA& c2, bool useLab = true);

std::vector<ColorRGBA> buildPalette(
    const std::vector<uint8_t>& rgbaPixels,
    int width,
    int height,
    int maxColors,
    QuantizeMode mode
);

void applyPaletteToFrame(
    FrameRGBA& frame,
    const std::vector<ColorRGBA>& palette,
    bool useLab,
    bool enableDither,
    bool preserveAlpha
);

// Encodes RGB into Geometry Dash HSV string (relative to pure white 255,255,255)
// Format: H a S a V a S_checked a V_checked
std::string rgbToGdHsv(uint8_t r, uint8_t g, uint8_t b);

} // namespace shiny
