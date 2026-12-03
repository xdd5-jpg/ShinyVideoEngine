#include "frame_processor.hpp"
#include "color_quantizer.hpp"
#include <algorithm>
#include <cmath>

namespace shiny {

namespace {

inline double lanczosKernel(double x, double a = 3.0) {
    if (x == 0.0) return 1.0;
    if (std::abs(x) >= a) return 0.0;
    constexpr double pi = 3.14159265358979323846;
    double px = pi * x;
    return (a * std::sin(px) * std::sin(px / a)) / (px * px);
}

inline uint8_t clampU8(double v) {
    return static_cast<uint8_t>(std::clamp(std::round(v), 0.0, 255.0));
}

} // namespace

FrameRGBA resampleFrame(const FrameRGBA& src, int targetW, int targetH, ResampleMode mode) {
    FrameRGBA dst;
    dst.width = std::max(1, targetW);
    dst.height = std::max(1, targetH);
    dst.timestampSec = src.timestampSec;
    dst.durationSec = src.durationSec;
    dst.pixels.resize(static_cast<size_t>(dst.width) * dst.height * 4, 0);

    if (!src.valid()) return dst;
    if (src.width == dst.width && src.height == dst.height) {
        dst.pixels = src.pixels;
        return dst;
    }

    const double scaleX = static_cast<double>(src.width) / dst.width;
    const double scaleY = static_cast<double>(src.height) / dst.height;

    for (int dy = 0; dy < dst.height; ++dy) {
        for (int dx = 0; dx < dst.width; ++dx) {
            size_t outIdx = (static_cast<size_t>(dy) * dst.width + dx) * 4;

            if (mode == ResampleMode::NEAREST) {
                int sx = std::min(src.width - 1, static_cast<int>((dx + 0.5) * scaleX));
                int sy = std::min(src.height - 1, static_cast<int>((dy + 0.5) * scaleY));
                size_t inIdx = (static_cast<size_t>(sy) * src.width + sx) * 4;
                for (int c = 0; c < 4; ++c) dst.pixels[outIdx + c] = src.pixels[inIdx + c];
            } else if (mode == ResampleMode::BILINEAR) {
                double fx = (dx + 0.5) * scaleX - 0.5;
                double fy = (dy + 0.5) * scaleY - 0.5;
                int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, src.width - 1);
                int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, src.height - 1);
                int x1 = std::min(src.width - 1, x0 + 1);
                int y1 = std::min(src.height - 1, y0 + 1);
                double wx = std::clamp(fx - x0, 0.0, 1.0);
                double wy = std::clamp(fy - y0, 0.0, 1.0);

                for (int c = 0; c < 4; ++c) {
                    double v00 = src.pixels[(static_cast<size_t>(y0) * src.width + x0) * 4 + c];
                    double v10 = src.pixels[(static_cast<size_t>(y0) * src.width + x1) * 4 + c];
                    double v01 = src.pixels[(static_cast<size_t>(y1) * src.width + x0) * 4 + c];
                    double v11 = src.pixels[(static_cast<size_t>(y1) * src.width + x1) * 4 + c];
                    double top = v00 * (1.0 - wx) + v10 * wx;
                    double bot = v01 * (1.0 - wx) + v11 * wx;
                    dst.pixels[outIdx + c] = clampU8(top * (1.0 - wy) + bot * wy);
                }
            } else if (mode == ResampleMode::AREA_BOX) {
                int xStart = std::max(0, static_cast<int>(std::floor(dx * scaleX)));
                int xEnd   = std::min(src.width, static_cast<int>(std::ceil((dx + 1) * scaleX)));
                int yStart = std::max(0, static_cast<int>(std::floor(dy * scaleY)));
                int yEnd   = std::min(src.height, static_cast<int>(std::ceil((dy + 1) * scaleY)));
                if (xEnd <= xStart) xEnd = std::min(src.width, xStart + 1);
                if (yEnd <= yStart) yEnd = std::min(src.height, yStart + 1);

                double sum[4] = {0, 0, 0, 0};
                int cnt = 0;
                for (int sy = yStart; sy < yEnd; ++sy) {
                    for (int sx = xStart; sx < xEnd; ++sx) {
                        size_t inIdx = (static_cast<size_t>(sy) * src.width + sx) * 4;
                        for (int c = 0; c < 4; ++c) sum[c] += src.pixels[inIdx + c];
                        cnt++;
                    }
                }
                for (int c = 0; c < 4; ++c) dst.pixels[outIdx + c] = clampU8(sum[c] / std::max(1, cnt));
            } else { // LANCZOS3
                double cx = (dx + 0.5) * scaleX - 0.5;
                double cy = (dy + 0.5) * scaleY - 0.5;
                double supportX = std::max(3.0, 3.0 * scaleX);
                double supportY = std::max(3.0, 3.0 * scaleY);
                int x0 = std::max(0, static_cast<int>(std::floor(cx - supportX)));
                int x1 = std::min(src.width - 1, static_cast<int>(std::ceil(cx + supportX)));
                int y0 = std::max(0, static_cast<int>(std::floor(cy - supportY)));
                int y1 = std::min(src.height - 1, static_cast<int>(std::ceil(cy + supportY)));
                double invSX = std::min(1.0, 1.0 / scaleX);
                double invSY = std::min(1.0, 1.0 / scaleY);

                double sum[4] = {0, 0, 0, 0};
                double wSum = 0.0;
                for (int sy = y0; sy <= y1; ++sy) {
                    double wy = lanczosKernel((sy - cy) * invSY, 3.0);
                    if (wy == 0.0) continue;
                    for (int sx = x0; sx <= x1; ++sx) {
                        double wx = lanczosKernel((sx - cx) * invSX, 3.0);
                        double w = wx * wy;
                        if (w == 0.0) continue;
                        size_t inIdx = (static_cast<size_t>(sy) * src.width + sx) * 4;
                        for (int c = 0; c < 4; ++c) sum[c] += src.pixels[inIdx + c] * w;
                        wSum += w;
                    }
                }
                if (wSum > 1e-8) {
                    for (int c = 0; c < 4; ++c) dst.pixels[outIdx + c] = clampU8(sum[c] / wSum);
                }
            }
        }
    }
    return dst;
}

FrameDiffStats compareFrames(
    const FrameRGBA& a,
    const FrameRGBA& b,
    float pixelThreshold,
    bool useLab
) {
    FrameDiffStats stats;
    if (!a.valid() || !b.valid() || a.width != b.width || a.height != b.height) {
        stats.meanDelta = 100.0f;
        stats.changedRatio = 1.0f;
        stats.changedPixels = std::max(0, b.width * b.height);
        return stats;
    }

    const int total = a.width * a.height;
    double sumDelta = 0.0;
    for (int i = 0; i < total; ++i) {
        ColorRGBA ca{a.pixels[i * 4], a.pixels[i * 4 + 1], a.pixels[i * 4 + 2], a.pixels[i * 4 + 3]};
        ColorRGBA cb{b.pixels[i * 4], b.pixels[i * 4 + 1], b.pixels[i * 4 + 2], b.pixels[i * 4 + 3]};
        float d = perceptualDistance(ca, cb, useLab);
        sumDelta += d;
        if (d > pixelThreshold) stats.changedPixels++;
    }
    stats.meanDelta = static_cast<float>(sumDelta / std::max(1, total));
    stats.changedRatio = static_cast<float>(stats.changedPixels) / std::max(1, total);
    return stats;
}

std::vector<Rect2D> mergeRectangles(
    const FrameRGBA& frame,
    const std::vector<uint8_t>* mask,
    float colorTolerance,
    bool useLab,
    bool preserveAlpha
) {
    std::vector<Rect2D> rects;
    if (!frame.valid()) return rects;

    const int w = frame.width;
    const int h = frame.height;
    std::vector<uint8_t> visited(static_cast<size_t>(w) * h, 0);

    auto getColor = [&](int x, int y) -> ColorRGBA {
        size_t i = (static_cast<size_t>(y) * w + x) * 4;
        return ColorRGBA{frame.pixels[i], frame.pixels[i + 1], frame.pixels[i + 2], frame.pixels[i + 3]};
    };

    auto isEligible = [&](int x, int y) -> bool {
        size_t idx = static_cast<size_t>(y) * w + x;
        if (visited[idx]) return false;
        if (mask && (*mask)[idx] == 0) return false;
        if (preserveAlpha && frame.pixels[idx * 4 + 3] < 24) return false;
        return true;
    };

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!isEligible(x, y)) continue;
            ColorRGBA seed = getColor(x, y);

            // Expand width greedily
            int rw = 1;
            while (x + rw < w && isEligible(x + rw, y)) {
                ColorRGBA c = getColor(x + rw, y);
                if (perceptualDistance(seed, c, useLab) > colorTolerance) break;
                rw++;
            }

            // Expand height while all pixels in row match seed
            int rh = 1;
            while (y + rh < h) {
                bool rowOk = true;
                for (int kx = 0; kx < rw; ++kx) {
                    if (!isEligible(x + kx, y + rh) ||
                        perceptualDistance(seed, getColor(x + kx, y + rh), useLab) > colorTolerance) {
                        rowOk = false;
                        break;
                    }
                }
                if (!rowOk) break;
                rh++;
            }

            // Average color across merged rectangle for smoother appearance
            uint64_t sr = 0, sg = 0, sb = 0, sa = 0;
            for (int ky = 0; ky < rh; ++ky) {
                for (int kx = 0; kx < rw; ++kx) {
                    visited[static_cast<size_t>(y + ky) * w + (x + kx)] = 1;
                    ColorRGBA c = getColor(x + kx, y + ky);
                    sr += c.r; sg += c.g; sb += c.b; sa += c.a;
                }
            }
            uint64_t cnt = static_cast<uint64_t>(rw) * rh;
            Rect2D r;
            r.x = x;
            r.y = y;
            r.w = rw;
            r.h = rh;
            r.color = ColorRGBA{
                static_cast<uint8_t>(sr / cnt),
                static_cast<uint8_t>(sg / cnt),
                static_cast<uint8_t>(sb / cnt),
                static_cast<uint8_t>(sa / cnt)
            };
            rects.push_back(r);
        }
    }
    return rects;
}

} // namespace shiny
