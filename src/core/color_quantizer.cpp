#include "color_quantizer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>
#include <unordered_map>

namespace shiny {

namespace {

inline float srgbToLinear(uint8_t c) {
    float v = static_cast<float>(c) / 255.0f;
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

inline float labF(float t) {
    constexpr float eps = 216.0f / 24389.0f;
    constexpr float kappa = 24389.0f / 27.0f;
    return (t > eps) ? std::cbrt(t) : (kappa * t + 16.0f) / 116.0f;
}

struct ColorBucket {
    std::vector<ColorRGBA> colors;
};

std::vector<ColorRGBA> medianCut(std::vector<ColorRGBA> samples, int maxColors) {
    if (samples.empty()) return {ColorRGBA{0, 0, 0, 255}};
    if (maxColors <= 1) {
        uint64_t sr = 0, sg = 0, sb = 0;
        for (const auto& c : samples) { sr += c.r; sg += c.g; sb += c.b; }
        size_t n = samples.size();
        return {ColorRGBA{
            static_cast<uint8_t>(sr / n),
            static_cast<uint8_t>(sg / n),
            static_cast<uint8_t>(sb / n),
            255
        }};
    }

    std::vector<ColorBucket> buckets;
    buckets.push_back(ColorBucket{std::move(samples)});

    while (static_cast<int>(buckets.size()) < maxColors) {
        int bestIdx = -1;
        int bestRange = -1;
        int bestChannel = 0;

        for (int i = 0; i < static_cast<int>(buckets.size()); ++i) {
            if (buckets[i].colors.size() < 2) continue;
            uint8_t minR = 255, maxR = 0, minG = 255, maxG = 0, minB = 255, maxB = 0;
            for (const auto& c : buckets[i].colors) {
                minR = std::min(minR, c.r); maxR = std::max(maxR, c.r);
                minG = std::min(minG, c.g); maxG = std::max(maxG, c.g);
                minB = std::min(minB, c.b); maxB = std::max(maxB, c.b);
            }
            int rRange = maxR - minR;
            int gRange = maxG - minG;
            int bRange = maxB - minB;
            int m = std::max({rRange, gRange, bRange});
            if (m > bestRange) {
                bestRange = m;
                bestIdx = i;
                bestChannel = (m == rRange) ? 0 : ((m == gRange) ? 1 : 2);
            }
        }

        if (bestIdx < 0 || bestRange <= 0) break;

        auto& vec = buckets[bestIdx].colors;
        size_t mid = vec.size() / 2;
        std::nth_element(vec.begin(), vec.begin() + mid, vec.end(),
            [bestChannel](const ColorRGBA& a, const ColorRGBA& b) {
                if (bestChannel == 0) return a.r < b.r;
                if (bestChannel == 1) return a.g < b.g;
                return a.b < b.b;
            });

        ColorBucket right;
        right.colors.assign(vec.begin() + mid, vec.end());
        vec.resize(mid);
        buckets.push_back(std::move(right));
    }

    std::vector<ColorRGBA> palette;
    palette.reserve(buckets.size());
    for (const auto& b : buckets) {
        if (b.colors.empty()) continue;
        uint64_t sr = 0, sg = 0, sb = 0;
        for (const auto& c : b.colors) { sr += c.r; sg += c.g; sb += c.b; }
        size_t n = b.colors.size();
        palette.push_back(ColorRGBA{
            static_cast<uint8_t>(sr / n),
            static_cast<uint8_t>(sg / n),
            static_cast<uint8_t>(sb / n),
            255
        });
    }
    return palette;
}

void refineKMeans(
    std::vector<ColorRGBA>& palette,
    const std::vector<ColorRGBA>& samples,
    bool useLab,
    int iterations
) {
    if (palette.empty() || samples.empty()) return;
    const size_t k = palette.size();
    std::vector<LabColor> palLab;
    std::vector<LabColor> sampLab;
    if (useLab) {
        palLab.resize(k);
        for (size_t i = 0; i < k; ++i) palLab[i] = rgbToLab(palette[i].r, palette[i].g, palette[i].b);
        sampLab.resize(samples.size());
        for (size_t i = 0; i < samples.size(); ++i) sampLab[i] = rgbToLab(samples[i].r, samples[i].g, samples[i].b);
    }

    std::vector<double> sumR(k), sumG(k), sumB(k);
    std::vector<int> counts(k);

    for (int it = 0; it < iterations; ++it) {
        std::fill(sumR.begin(), sumR.end(), 0.0);
        std::fill(sumG.begin(), sumG.end(), 0.0);
        std::fill(sumB.begin(), sumB.end(), 0.0);
        std::fill(counts.begin(), counts.end(), 0);

        for (size_t s = 0; s < samples.size(); ++s) {
            size_t best = 0;
            float bestDist = std::numeric_limits<float>::max();
            for (size_t c = 0; c < k; ++c) {
                float d = 0.0f;
                if (useLab) {
                    float dL = sampLab[s].L - palLab[c].L;
                    float da = sampLab[s].a - palLab[c].a;
                    float db = sampLab[s].b - palLab[c].b;
                    d = dL * dL + da * da + db * db;
                } else {
                    float dr = static_cast<float>(samples[s].r) - palette[c].r;
                    float dg = static_cast<float>(samples[s].g) - palette[c].g;
                    float db = static_cast<float>(samples[s].b) - palette[c].b;
                    d = 0.299f * dr * dr + 0.587f * dg * dg + 0.114f * db * db;
                }
                if (d < bestDist) {
                    bestDist = d;
                    best = c;
                }
            }
            sumR[best] += samples[s].r;
            sumG[best] += samples[s].g;
            sumB[best] += samples[s].b;
            counts[best]++;
        }

        for (size_t c = 0; c < k; ++c) {
            if (counts[c] > 0) {
                palette[c].r = static_cast<uint8_t>(std::clamp(std::round(sumR[c] / counts[c]), 0.0, 255.0));
                palette[c].g = static_cast<uint8_t>(std::clamp(std::round(sumG[c] / counts[c]), 0.0, 255.0));
                palette[c].b = static_cast<uint8_t>(std::clamp(std::round(sumB[c] / counts[c]), 0.0, 255.0));
                if (useLab) palLab[c] = rgbToLab(palette[c].r, palette[c].g, palette[c].b);
            }
        }
    }
}

} // namespace

LabColor rgbToLab(uint8_t r, uint8_t g, uint8_t b) {
    float lr = srgbToLinear(r);
    float lg = srgbToLinear(g);
    float lb = srgbToLinear(b);

    float X = (0.4124564f * lr + 0.3575761f * lg + 0.1804375f * lb) / 0.95047f;
    float Y = (0.2126729f * lr + 0.7151522f * lg + 0.0721750f * lb) / 1.00000f;
    float Z = (0.0193339f * lr + 0.1191920f * lg + 0.9503041f * lb) / 1.08883f;

    float fx = labF(X);
    float fy = labF(Y);
    float fz = labF(Z);

    return LabColor{
        116.0f * fy - 16.0f,
        500.0f * (fx - fy),
        200.0f * (fy - fz)
    };
}

float perceptualDistance(const ColorRGBA& c1, const ColorRGBA& c2, bool useLab) {
    if (c1.a < 16 && c2.a < 16) return 0.0f;
    if (std::abs(static_cast<int>(c1.a) - static_cast<int>(c2.a)) > 96) return 100.0f;
    if (useLab) {
        LabColor l1 = rgbToLab(c1.r, c1.g, c1.b);
        LabColor l2 = rgbToLab(c2.r, c2.g, c2.b);
        float dL = l1.L - l2.L;
        float da = l1.a - l2.a;
        float db = l1.b - l2.b;
        return std::sqrt(dL * dL + da * da + db * db);
    }
    float dr = static_cast<float>(c1.r) - c2.r;
    float dg = static_cast<float>(c1.g) - c2.g;
    float db = static_cast<float>(c1.b) - c2.b;
    return std::sqrt(0.299f * dr * dr + 0.587f * dg * dg + 0.114f * db * db) * 0.4f;
}

std::vector<ColorRGBA> buildPalette(
    const std::vector<uint8_t>& rgbaPixels,
    int width,
    int height,
    int maxColors,
    QuantizeMode mode
) {
    const int total = width * height;
    if (total <= 0 || rgbaPixels.size() < static_cast<size_t>(total) * 4) {
        return {ColorRGBA{0, 0, 0, 255}};
    }

    if (mode == QuantizeMode::UNIFORM_POSTERIZE) {
        // Uniform 3-bit/level cube quantization
        int levels = std::max(2, static_cast<int>(std::cbrt(maxColors)));
        std::vector<ColorRGBA> pal;
        for (int r = 0; r < levels; ++r) {
            for (int g = 0; g < levels; ++g) {
                for (int b = 0; b < levels; ++b) {
                    if (static_cast<int>(pal.size()) >= maxColors) break;
                    pal.push_back(ColorRGBA{
                        static_cast<uint8_t>((r * 255) / (levels - 1)),
                        static_cast<uint8_t>((g * 255) / (levels - 1)),
                        static_cast<uint8_t>((b * 255) / (levels - 1)),
                        255
                    });
                }
            }
        }
        return pal;
    }

    std::vector<ColorRGBA> samples;
    int step = std::max(1, total / 4096);
    samples.reserve(total / step + 1);
    for (int i = 0; i < total; i += step) {
        uint8_t a = rgbaPixels[i * 4 + 3];
        if (a < 16) continue;
        samples.push_back(ColorRGBA{
            rgbaPixels[i * 4 + 0],
            rgbaPixels[i * 4 + 1],
            rgbaPixels[i * 4 + 2],
            255
        });
    }

    auto palette = medianCut(std::move(samples), maxColors);
    if (mode == QuantizeMode::MEDIAN_CUT_KMEANS_RGB || mode == QuantizeMode::CIELAB_KMEANS_PERCEPTUAL) {
        std::vector<ColorRGBA> kSamples;
        int kStep = std::max(1, total / 2048);
        for (int i = 0; i < total; i += kStep) {
            if (rgbaPixels[i * 4 + 3] < 16) continue;
            kSamples.push_back(ColorRGBA{rgbaPixels[i * 4], rgbaPixels[i * 4 + 1], rgbaPixels[i * 4 + 2], 255});
        }
        refineKMeans(palette, kSamples, mode == QuantizeMode::CIELAB_KMEANS_PERCEPTUAL,
                     mode == QuantizeMode::CIELAB_KMEANS_PERCEPTUAL ? 6 : 4);
    }
    return palette;
}

void applyPaletteToFrame(
    FrameRGBA& frame,
    const std::vector<ColorRGBA>& palette,
    bool useLab,
    bool enableDither,
    bool preserveAlpha
) {
    if (!frame.valid() || palette.empty()) return;
    const int w = frame.width;
    const int h = frame.height;

    std::vector<LabColor> palLab;
    if (useLab) {
        palLab.resize(palette.size());
        for (size_t i = 0; i < palette.size(); ++i) {
            palLab[i] = rgbToLab(palette[i].r, palette[i].g, palette[i].b);
        }
    }

    std::vector<float> buf(static_cast<size_t>(w) * h * 3);
    for (int i = 0; i < w * h; ++i) {
        buf[i * 3 + 0] = frame.pixels[i * 4 + 0];
        buf[i * 3 + 1] = frame.pixels[i * 4 + 1];
        buf[i * 3 + 2] = frame.pixels[i * 4 + 2];
    }

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx4 = (static_cast<size_t>(y) * w + x) * 4;
            size_t idx3 = (static_cast<size_t>(y) * w + x) * 3;
            uint8_t a = frame.pixels[idx4 + 3];
            if (preserveAlpha && a < 24) {
                frame.pixels[idx4 + 0] = 0;
                frame.pixels[idx4 + 1] = 0;
                frame.pixels[idx4 + 2] = 0;
                frame.pixels[idx4 + 3] = 0;
                continue;
            }

            uint8_t r = static_cast<uint8_t>(std::clamp(std::round(buf[idx3 + 0]), 0.0f, 255.0f));
            uint8_t g = static_cast<uint8_t>(std::clamp(std::round(buf[idx3 + 1]), 0.0f, 255.0f));
            uint8_t b = static_cast<uint8_t>(std::clamp(std::round(buf[idx3 + 2]), 0.0f, 255.0f));

            size_t best = 0;
            float bestDist = std::numeric_limits<float>::max();
            if (useLab) {
                LabColor target = rgbToLab(r, g, b);
                for (size_t p = 0; p < palette.size(); ++p) {
                    float dL = target.L - palLab[p].L;
                    float da = target.a - palLab[p].a;
                    float db = target.b - palLab[p].b;
                    float d = dL * dL + da * da + db * db;
                    if (d < bestDist) { bestDist = d; best = p; }
                }
            } else {
                for (size_t p = 0; p < palette.size(); ++p) {
                    float dr = static_cast<float>(r) - palette[p].r;
                    float dg = static_cast<float>(g) - palette[p].g;
                    float db = static_cast<float>(b) - palette[p].b;
                    float d = 0.299f * dr * dr + 0.587f * dg * dg + 0.114f * db * db;
                    if (d < bestDist) { bestDist = d; best = p; }
                }
            }

            const ColorRGBA chosen = palette[best];
            frame.pixels[idx4 + 0] = chosen.r;
            frame.pixels[idx4 + 1] = chosen.g;
            frame.pixels[idx4 + 2] = chosen.b;
            frame.pixels[idx4 + 3] = preserveAlpha ? a : 255;

            if (enableDither) {
                // Damped Floyd-Steinberg (0.65 factor to avoid temporal flicker)
                float er = (static_cast<float>(r) - chosen.r) * 0.65f;
                float eg = (static_cast<float>(g) - chosen.g) * 0.65f;
                float eb = (static_cast<float>(b) - chosen.b) * 0.65f;
                auto addErr = [&](int nx, int ny, float wgt) {
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) return;
                    size_t n3 = (static_cast<size_t>(ny) * w + nx) * 3;
                    buf[n3 + 0] = std::clamp(buf[n3 + 0] + er * wgt, 0.0f, 255.0f);
                    buf[n3 + 1] = std::clamp(buf[n3 + 1] + eg * wgt, 0.0f, 255.0f);
                    buf[n3 + 2] = std::clamp(buf[n3 + 2] + eb * wgt, 0.0f, 255.0f);
                };
                addErr(x + 1, y,     7.0f / 16.0f);
                addErr(x - 1, y + 1, 3.0f / 16.0f);
                addErr(x,     y + 1, 5.0f / 16.0f);
                addErr(x + 1, y + 1, 1.0f / 16.0f);
            }
        }
    }
}

std::string rgbToGdHsv(uint8_t r, uint8_t g, uint8_t b) {
    float rf = r / 255.0f;
    float gf = g / 255.0f;
    float bf = b / 255.0f;
    float maxC = std::max({rf, gf, bf});
    float minC = std::min({rf, gf, bf});
    float delta = maxC - minC;

    float h = 0.0f;
    if (delta > 1e-5f) {
        if (maxC == rf) {
            h = 60.0f * std::fmod(((gf - bf) / delta), 6.0f);
        } else if (maxC == gf) {
            h = 60.0f * (((bf - rf) / delta) + 2.0f);
        } else {
            h = 60.0f * (((rf - gf) / delta) + 4.0f);
        }
        if (h < 0.0f) h += 360.0f;
    }
    // GD HSV relative to pure red (0 deg) or white:
    // On a pure red base (255,0,0), H shifts hue [-180..180], S [0..2], V [0..2]
    // With S-checked=1, V-checked=1: S and V are absolute multipliers (0..1)
    float s = (maxC > 1e-5f) ? (delta / maxC) : 0.0f;
    float v = maxC;
    if (h > 180.0f) h -= 360.0f;

    char out[64];
    std::snprintf(out, sizeof(out), "%.1fa%.2fa%.2fa1a1", h, s, v);
    return std::string(out);
}

} // namespace shiny
