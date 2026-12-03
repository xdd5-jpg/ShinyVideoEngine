#include "media_decoder.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <zlib.h>


#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wincodec.h>
#include <propvarutil.h>
#endif

#ifdef __ANDROID__
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace shiny {

namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |
           (static_cast<uint32_t>(p[3]));
}

uint16_t readLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

// ============================================================================
// Lightweight Native PNG Decoder (zlib-backed, supports RGB/RGBA/Gray/Indexed)
// ============================================================================
bool decodePNG(const std::vector<uint8_t>& raw, FrameRGBA& out, std::string& err) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (raw.size() < 33 || std::memcmp(raw.data(), sig, 8) != 0) {
        err = "Invalid PNG signature";
        return false;
    }

    int width = 0, height = 0;
    uint8_t bitDepth = 0, colorType = 0, interlace = 0;
    std::vector<uint8_t> palette;
    std::vector<uint8_t> trns;
    std::vector<uint8_t> idat;

    size_t pos = 8;
    while (pos + 12 <= raw.size()) {
        uint32_t len = readBE32(&raw[pos]);
        const char* type = reinterpret_cast<const char*>(&raw[pos + 4]);
        pos += 8;
        if (pos + len + 4 > raw.size()) break;

        if (std::memcmp(type, "IHDR", 4) == 0 && len >= 13) {
            width = static_cast<int>(readBE32(&raw[pos]));
            height = static_cast<int>(readBE32(&raw[pos + 4]));
            bitDepth = raw[pos + 8];
            colorType = raw[pos + 9];
            interlace = raw[pos + 12];
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(raw.begin() + pos, raw.begin() + pos + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(raw.begin() + pos, raw.begin() + pos + len);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), raw.begin() + pos, raw.begin() + pos + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += len + 4;
    }

    if (width <= 0 || height <= 0 || bitDepth != 8 || interlace != 0) {
        err = "Unsupported PNG parameters (requires 8-bit non-interlaced)";
        return false;
    }

    int bpp = 1;
    switch (colorType) {
        case 0: bpp = 1; break; // Gray
        case 2: bpp = 3; break; // RGB
        case 3: bpp = 1; break; // Indexed
        case 4: bpp = 2; break; // Gray+A
        case 6: bpp = 4; break; // RGBA
        default: err = "Unsupported PNG color type"; return false;
    }

    size_t stride = static_cast<size_t>(width) * bpp;
    size_t expectedRaw = static_cast<size_t>(height) * (stride + 1);
    std::vector<uint8_t> inflated(expectedRaw);

    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) { err = "zlib inflateInit failed"; return false; }
    zs.next_in = idat.data();
    zs.avail_in = static_cast<uInt>(idat.size());
    zs.next_out = inflated.data();
    zs.avail_out = static_cast<uInt>(inflated.size());
    int zret = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (zret != Z_STREAM_END && zret != Z_OK) {
        err = "PNG zlib inflate failed";
        return false;
    }

    auto paeth = [](int a, int b, int c) -> uint8_t {
        int p = a + b - c;
        int pa = std::abs(p - a);
        int pb = std::abs(p - b);
        int pc = std::abs(p - c);
        if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
        if (pb <= pc) return static_cast<uint8_t>(b);
        return static_cast<uint8_t>(c);
    };

    std::vector<uint8_t> recon(static_cast<size_t>(height) * stride, 0);
    for (int y = 0; y < height; ++y) {
        uint8_t filter = inflated[static_cast<size_t>(y) * (stride + 1)];
        const uint8_t* srcRow = &inflated[static_cast<size_t>(y) * (stride + 1) + 1];
        uint8_t* dstRow = &recon[static_cast<size_t>(y) * stride];
        const uint8_t* prevRow = (y > 0) ? &recon[static_cast<size_t>(y - 1) * stride] : nullptr;

        for (size_t x = 0; x < stride; ++x) {
            uint8_t a = (x >= static_cast<size_t>(bpp)) ? dstRow[x - bpp] : 0;
            uint8_t b = prevRow ? prevRow[x] : 0;
            uint8_t c = (prevRow && x >= static_cast<size_t>(bpp)) ? prevRow[x - bpp] : 0;
            uint8_t val = srcRow[x];
            switch (filter) {
                case 0: dstRow[x] = val; break;
                case 1: dstRow[x] = static_cast<uint8_t>(val + a); break;
                case 2: dstRow[x] = static_cast<uint8_t>(val + b); break;
                case 3: dstRow[x] = static_cast<uint8_t>(val + ((static_cast<int>(a) + b) / 2)); break;
                case 4: dstRow[x] = static_cast<uint8_t>(val + paeth(a, b, c)); break;
                default: err = "Invalid PNG filter"; return false;
            }
        }
    }

    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<size_t>(width) * height * 4);
    for (int i = 0; i < width * height; ++i) {
        uint8_t r = 0, g = 0, b = 0, a = 255;
        if (colorType == 6) {
            r = recon[i * 4]; g = recon[i * 4 + 1]; b = recon[i * 4 + 2]; a = recon[i * 4 + 3];
        } else if (colorType == 2) {
            r = recon[i * 3]; g = recon[i * 3 + 1]; b = recon[i * 3 + 2];
        } else if (colorType == 0) {
            r = g = b = recon[i];
        } else if (colorType == 4) {
            r = g = b = recon[i * 2]; a = recon[i * 2 + 1];
        } else if (colorType == 3) {
            uint8_t idx = recon[i];
            if (static_cast<size_t>(idx) * 3 + 2 < palette.size()) {
                r = palette[idx * 3]; g = palette[idx * 3 + 1]; b = palette[idx * 3 + 2];
            }
            if (idx < trns.size()) a = trns[idx];
        }
        out.pixels[i * 4 + 0] = r;
        out.pixels[i * 4 + 1] = g;
        out.pixels[i * 4 + 2] = b;
        out.pixels[i * 4 + 3] = a;
    }
    return true;
}

// ============================================================================
// Native BMP (24/32-bit) & PPM (P6) Decoders
// ============================================================================
bool decodeBMP(const std::vector<uint8_t>& raw, FrameRGBA& out, std::string& err) {
    if (raw.size() < 54 || raw[0] != 'B' || raw[1] != 'M') {
        err = "Invalid BMP header";
        return false;
    }
    uint32_t dataOffset = readLE32(&raw[10]);
    int32_t w = static_cast<int32_t>(readLE32(&raw[18]));
    int32_t hSigned = static_cast<int32_t>(readLE32(&raw[22]));
    uint16_t bpp = readLE16(&raw[28]);
    if (w <= 0 || hSigned == 0 || (bpp != 24 && bpp != 32)) {
        err = "Unsupported BMP format (only 24/32-bit uncompressed)";
        return false;
    }
    bool topDown = hSigned < 0;
    int h = std::abs(hSigned);
    size_t rowStride = ((static_cast<size_t>(w) * bpp + 31) / 32) * 4;
    if (dataOffset + rowStride * h > raw.size()) {
        err = "Truncated BMP data";
        return false;
    }

    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        int srcY = topDown ? y : (h - 1 - y);
        const uint8_t* row = &raw[dataOffset + static_cast<size_t>(srcY) * rowStride];
        for (int x = 0; x < w; ++x) {
            size_t dst = (static_cast<size_t>(y) * w + x) * 4;
            int bytes = bpp / 8;
            out.pixels[dst + 0] = row[x * bytes + 2];
            out.pixels[dst + 1] = row[x * bytes + 1];
            out.pixels[dst + 2] = row[x * bytes + 0];
            out.pixels[dst + 3] = (bpp == 32) ? row[x * bytes + 3] : 255;
        }
    }
    return true;
}

bool decodePPM(const std::vector<uint8_t>& raw, FrameRGBA& out, std::string& err) {
    if (raw.size() < 10 || raw[0] != 'P' || raw[1] != '6') {
        err = "Invalid PPM P6 header";
        return false;
    }
    size_t pos = 2;
    auto skipWS = [&]() {
        while (pos < raw.size()) {
            if (raw[pos] == '#') {
                while (pos < raw.size() && raw[pos] != '\n') pos++;
            } else if (std::isspace(raw[pos])) {
                pos++;
            } else break;
        }
    };
    auto readInt = [&]() -> int {
        skipWS();
        int val = 0;
        while (pos < raw.size() && std::isdigit(raw[pos])) {
            val = val * 10 + (raw[pos] - '0');
            pos++;
        }
        return val;
    };
    int w = readInt();
    int h = readInt();
    int maxv = readInt();
    if (pos < raw.size() && std::isspace(raw[pos])) pos++;
    if (w <= 0 || h <= 0 || maxv != 255 || pos + static_cast<size_t>(w) * h * 3 > raw.size()) {
        err = "Invalid PPM dimensions or truncated data";
        return false;
    }
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * h * 4);
    for (int i = 0; i < w * h; ++i) {
        out.pixels[i * 4 + 0] = raw[pos + i * 3 + 0];
        out.pixels[i * 4 + 1] = raw[pos + i * 3 + 1];
        out.pixels[i * 4 + 2] = raw[pos + i * 3 + 2];
        out.pixels[i * 4 + 3] = 255;
    }
    return true;
}

bool decodeStaticImage(const std::string& path, FrameRGBA& out, std::string& err) {
    std::vector<uint8_t> raw;
    if (!readFileBytes(path, raw)) {
        err = "Cannot read file: " + path;
        return false;
    }
    if (raw.size() >= 8 && raw[0] == 137 && raw[1] == 80 && raw[2] == 78 && raw[3] == 71) {
        return decodePNG(raw, out, err);
    }
    if (raw.size() >= 2 && raw[0] == 'B' && raw[1] == 'M') {
        return decodeBMP(raw, out, err);
    }
    if (raw.size() >= 2 && raw[0] == 'P' && raw[1] == '6') {
        return decodePPM(raw, out, err);
    }
    err = "Unsupported image format in standalone core (PNG/BMP/PPM supported natively)";
    return false;
}

// ============================================================================
// Streaming Animated GIF87a / GIF89a Decoder (LZW + Disposal + Delays)
// ============================================================================
class GifStream : public IMediaStream {
public:
    bool open(const std::string& path, double fallbackFps, std::string& err) {
        if (!readFileBytes(path, data_)) {
            err = "Cannot open GIF: " + path;
            return false;
        }
        if (data_.size() < 14 ||
            (std::memcmp(data_.data(), "GIF87a", 6) != 0 &&
             std::memcmp(data_.data(), "GIF89a", 6) != 0)) {
            err = "Invalid GIF header";
            return false;
        }
        width_ = readLE16(&data_[6]);
        height_ = readLE16(&data_[8]);
        uint8_t packed = data_[10];
        bgIndex_ = data_[11];
        size_t pos = 13;
        if (packed & 0x80) {
            int gctSize = 1 << ((packed & 0x07) + 1);
            if (pos + static_cast<size_t>(gctSize) * 3 > data_.size()) {
                err = "Truncated GIF global color table";
                return false;
            }
            gct_.assign(data_.begin() + pos, data_.begin() + pos + gctSize * 3);
            pos += gctSize * 3;
        }
        dataStartPos_ = pos;
        fallbackDelay_ = (fallbackFps > 0.0) ? (1.0 / fallbackFps) : 0.1;

        // Fast pre-scan of frame offsets & total duration (without decoding pixels!)
        scanFrames();
        seekToFrame(0);
        return !frames_.empty();
    }

    MediaInfo info() const override {
        MediaInfo m;
        m.type = (frames_.size() > 1) ? MediaType::GIF_ANIMATED : MediaType::IMAGE_STATIC;
        m.width = width_;
        m.height = height_;
        m.estimatedFrames = static_cast<int>(frames_.size());
        m.durationSec = totalDuration_;
        m.sourceFps = (totalDuration_ > 0.0) ? (frames_.size() / totalDuration_) : 10.0;
        m.hasAlpha = hasAlpha_;
        m.formatLabel = "GIF";
        return m;
    }

    bool seekToFrame(int frameIndex) override {
        if (frameIndex != 0) {
            // Sequential replay from 0 for accurate disposal state
            resetCanvas();
            FrameRGBA dummy;
            for (int i = 0; i < frameIndex; ++i) {
                if (!nextFrame(dummy)) return false;
            }
            return true;
        }
        resetCanvas();
        return true;
    }

    int currentFrameIndex() const override { return curFrame_; }

    bool nextFrame(FrameRGBA& outFrame) override {
        if (curFrame_ >= static_cast<int>(frames_.size())) return false;
        const FrameMeta& meta = frames_[curFrame_];

        // Save canvas before drawing if disposal == 3 (restore to previous)
        std::vector<uint8_t> prevBackup;
        if (meta.disposal == 3) {
            prevBackup = canvas_;
        }

        size_t pos = meta.imageBlockOffset;
        // Skip 0x2C
        pos++;
        int left = readLE16(&data_[pos]);
        int top = readLE16(&data_[pos + 2]);
        int fw = readLE16(&data_[pos + 4]);
        int fh = readLE16(&data_[pos + 6]);
        uint8_t packed = data_[pos + 8];
        pos += 9;

        const std::vector<uint8_t>* colorTable = &gct_;
        std::vector<uint8_t> lct;
        if (packed & 0x80) {
            int lctSize = 1 << ((packed & 0x07) + 1);
            lct.assign(data_.begin() + pos, data_.begin() + pos + lctSize * 3);
            colorTable = &lct;
            pos += lctSize * 3;
        }
        bool interlaced = (packed & 0x40) != 0;

        uint8_t minCodeSize = data_[pos++];
        std::vector<uint8_t> compressed;
        while (pos < data_.size()) {
            uint8_t subLen = data_[pos++];
            if (subLen == 0) break;
            if (pos + subLen > data_.size()) break;
            compressed.insert(compressed.end(), data_.begin() + pos, data_.begin() + pos + subLen);
            pos += subLen;
        }

        std::vector<uint8_t> indices;
        decodeLZW(compressed, minCodeSize, static_cast<size_t>(fw) * fh, indices);

        // Composite onto canvas
        auto plotRow = [&](int iy, int srcRow) {
            int cy = top + iy;
            if (cy < 0 || cy >= height_) return;
            for (int ix = 0; ix < fw; ++ix) {
                int cx = left + ix;
                if (cx < 0 || cx >= width_) continue;
                uint8_t cidx = indices[static_cast<size_t>(srcRow) * fw + ix];
                if (meta.hasTrans && cidx == meta.transIdx) continue;
                if (static_cast<size_t>(cidx) * 3 + 2 < colorTable->size()) {
                    size_t dst = (static_cast<size_t>(cy) * width_ + cx) * 4;
                    canvas_[dst + 0] = (*colorTable)[cidx * 3 + 0];
                    canvas_[dst + 1] = (*colorTable)[cidx * 3 + 1];
                    canvas_[dst + 2] = (*colorTable)[cidx * 3 + 2];
                    canvas_[dst + 3] = 255;
                }
            }
        };

        if (!interlaced) {
            for (int y = 0; y < fh; ++y) plotRow(y, y);
        } else {
            static const int starts[4] = {0, 4, 2, 1};
            static const int steps[4]  = {8, 8, 4, 2};
            int srcRow = 0;
            for (int pass = 0; pass < 4; ++pass) {
                for (int y = starts[pass]; y < fh && srcRow < fh; y += steps[pass]) {
                    plotRow(y, srcRow++);
                }
            }
        }

        outFrame.width = width_;
        outFrame.height = height_;
        outFrame.timestampSec = meta.timestamp;
        outFrame.durationSec = meta.delaySec;
        outFrame.pixels = canvas_;

        // Apply disposal for next frame
        if (meta.disposal == 2) {
            for (int y = top; y < top + fh && y < height_; ++y) {
                for (int x = left; x < left + fw && x < width_; ++x) {
                    if (x < 0 || y < 0) continue;
                    size_t dst = (static_cast<size_t>(y) * width_ + x) * 4;
                    canvas_[dst + 0] = 0;
                    canvas_[dst + 1] = 0;
                    canvas_[dst + 2] = 0;
                    canvas_[dst + 3] = 0;
                }
            }
        } else if (meta.disposal == 3 && !prevBackup.empty()) {
            canvas_ = std::move(prevBackup);
        }

        curFrame_++;
        return true;
    }

private:
    struct FrameMeta {
        size_t imageBlockOffset = 0;
        double delaySec = 0.1;
        double timestamp = 0.0;
        uint8_t disposal = 0;
        bool hasTrans = false;
        uint8_t transIdx = 0;
    };

    void resetCanvas() {
        canvas_.assign(static_cast<size_t>(width_) * height_ * 4, 0);
        curFrame_ = 0;
    }

    void scanFrames() {
        size_t pos = dataStartPos_;
        uint8_t curDisposal = 0;
        bool curHasTrans = false;
        uint8_t curTransIdx = 0;
        double curDelay = fallbackDelay_;
        double t = 0.0;

        while (pos < data_.size()) {
            uint8_t b = data_[pos];
            if (b == 0x3B) break; // Trailer
            if (b == 0x21) { // Extension
                if (pos + 2 >= data_.size()) break;
                uint8_t label = data_[pos + 1];
                pos += 2;
                if (label == 0xF9 && pos + 5 < data_.size()) { // GCE
                    uint8_t blkSize = data_[pos];
                    if (blkSize == 4) {
                        uint8_t packed = data_[pos + 1];
                        curDisposal = (packed >> 2) & 0x07;
                        curHasTrans = (packed & 0x01) != 0;
                        if (curHasTrans) hasAlpha_ = true;
                        uint16_t delayCs = readLE16(&data_[pos + 2]);
                        curDelay = (delayCs > 0) ? (delayCs * 0.01) : fallbackDelay_;
                        if (curDelay < 0.02) curDelay = 0.02;
                        curTransIdx = data_[pos + 4];
                    }
                    pos += blkSize + 1;
                    while (pos < data_.size() && data_[pos] != 0) pos += data_[pos] + 1;
                    pos++;
                } else {
                    while (pos < data_.size() && data_[pos] != 0) pos += data_[pos] + 1;
                    pos++;
                }
            } else if (b == 0x2C) { // Image descriptor
                FrameMeta fm;
                fm.imageBlockOffset = pos;
                fm.delaySec = curDelay;
                fm.timestamp = t;
                fm.disposal = curDisposal;
                fm.hasTrans = curHasTrans;
                fm.transIdx = curTransIdx;
                frames_.push_back(fm);
                t += curDelay;

                if (pos + 10 >= data_.size()) break;
                uint8_t packed = data_[pos + 9];
                pos += 10;
                if (packed & 0x80) {
                    int lctSize = 1 << ((packed & 0x07) + 1);
                    pos += lctSize * 3;
                }
                if (pos >= data_.size()) break;
                pos++; // LZW min code size
                while (pos < data_.size() && data_[pos] != 0) pos += data_[pos] + 1;
                pos++;

                curDisposal = 0;
                curHasTrans = false;
                curDelay = fallbackDelay_;
            } else {
                pos++;
            }
        }
        totalDuration_ = t;
    }

    static void decodeLZW(
        const std::vector<uint8_t>& in,
        uint8_t minCodeSize,
        size_t expectedPixels,
        std::vector<uint8_t>& out
    ) {
        out.clear();
        out.reserve(expectedPixels);
        if (minCodeSize < 2 || minCodeSize > 11) return;

        const int clearCode = 1 << minCodeSize;
        const int eoiCode = clearCode + 1;
        int codeSize = minCodeSize + 1;
        int nextCode = eoiCode + 1;

        std::vector<int> prefix(4096, -1);
        std::vector<uint8_t> suffix(4096, 0);
        for (int i = 0; i < clearCode; ++i) suffix[i] = static_cast<uint8_t>(i);

        size_t bitPos = 0;
        const size_t totalBits = in.size() * 8;
        auto readCode = [&]() -> int {
            if (bitPos + codeSize > totalBits) return -1;
            int code = 0;
            for (int i = 0; i < codeSize; ++i) {
                size_t bp = bitPos + i;
                if (in[bp >> 3] & (1 << (bp & 7))) code |= (1 << i);
            }
            bitPos += codeSize;
            return code;
        };

        int prevCode = -1;
        uint8_t firstChar = 0;
        std::vector<uint8_t> stack;
        stack.reserve(4096);

        while (out.size() < expectedPixels) {
            int code = readCode();
            if (code < 0 || code == eoiCode) break;
            if (code == clearCode) {
                codeSize = minCodeSize + 1;
                nextCode = eoiCode + 1;
                prevCode = -1;
                continue;
            }

            int cur = code;
            stack.clear();
            if (cur >= nextCode) {
                if (prevCode < 0) break;
                stack.push_back(firstChar);
                cur = prevCode;
            }
            while (cur >= clearCode && cur < 4096) {
                stack.push_back(suffix[cur]);
                cur = prefix[cur];
                if (stack.size() > 4096) break;
            }
            firstChar = suffix[cur];
            stack.push_back(firstChar);
            for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                if (out.size() < expectedPixels) out.push_back(*it);
            }

            if (prevCode >= 0 && nextCode < 4096) {
                prefix[nextCode] = prevCode;
                suffix[nextCode] = firstChar;
                nextCode++;
                if (nextCode == (1 << codeSize) && codeSize < 12) codeSize++;
            }
            prevCode = code;
        }
        while (out.size() < expectedPixels) out.push_back(0);
    }

    std::vector<uint8_t> data_;
    std::vector<uint8_t> gct_;
    std::vector<uint8_t> canvas_;
    std::vector<FrameMeta> frames_;
    int width_ = 0;
    int height_ = 0;
    uint8_t bgIndex_ = 0;
    size_t dataStartPos_ = 0;
    double fallbackDelay_ = 0.1;
    double totalDuration_ = 0.0;
    bool hasAlpha_ = false;
    int curFrame_ = 0;
};

// ============================================================================
// Single Static Image Stream
// ============================================================================
class StaticImageStream : public IMediaStream {
public:
    bool open(const std::string& path, std::string& err) {
        if (!decodeStaticImage(path, frame_, err)) return false;
        info_.path = path;
        info_.type = MediaType::IMAGE_STATIC;
        info_.width = frame_.width;
        info_.height = frame_.height;
        info_.durationSec = 0.0;
        info_.sourceFps = 1.0;
        info_.estimatedFrames = 1;
        info_.formatLabel = "IMAGE";
        for (size_t i = 3; i < frame_.pixels.size(); i += 4) {
            if (frame_.pixels[i] < 250) { info_.hasAlpha = true; break; }
        }
        return true;
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override { index_ = (frameIndex == 0) ? 0 : 1; return true; }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        if (index_ > 0) return false;
        outFrame = frame_;
        index_ = 1;
        return true;
    }

private:
    MediaInfo info_;
    FrameRGBA frame_;
    int index_ = 0;
};

// ============================================================================
// Image Sequence Stream (Directory of PNG/BMP/PPM frames)
// ============================================================================
class ImageSequenceStream : public IMediaStream {
public:
    bool open(const std::string& dirPath, double fps, std::string& err) {
        if (!fs::is_directory(dirPath)) {
            err = "Not a directory: " + dirPath;
            return false;
        }
        for (const auto& entry : fs::directory_iterator(dirPath)) {
            if (!entry.is_regular_file()) continue;
            std::string ext = toLower(entry.path().extension().string());
            if (ext == ".png" || ext == ".bmp" || ext == ".ppm") {
                files_.push_back(entry.path().string());
            }
        }
        std::sort(files_.begin(), files_.end());
        if (files_.empty()) {
            err = "No supported image frames found in directory";
            return false;
        }
        FrameRGBA first;
        if (!decodeStaticImage(files_[0], first, err)) return false;
        fps_ = (fps > 0.0) ? fps : 24.0;
        info_.path = dirPath;
        info_.type = MediaType::IMAGE_SEQUENCE;
        info_.width = first.width;
        info_.height = first.height;
        info_.sourceFps = fps_;
        info_.estimatedFrames = static_cast<int>(files_.size());
        info_.durationSec = files_.size() / fps_;
        info_.formatLabel = "SEQUENCE";
        return true;
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override {
        index_ = std::clamp(frameIndex, 0, static_cast<int>(files_.size()));
        return true;
    }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        if (index_ >= static_cast<int>(files_.size())) return false;
        std::string err;
        if (!decodeStaticImage(files_[index_], outFrame, err)) return false;
        outFrame.timestampSec = index_ / fps_;
        outFrame.durationSec = 1.0 / fps_;
        index_++;
        return true;
    }

private:
    MediaInfo info_;
    std::vector<std::string> files_;
    double fps_ = 24.0;
    int index_ = 0;
};

// ============================================================================
// Streaming YUV4MPEG2 (.y4m) Video Reader (Zero-RAM-bloat chunked video stream)
// ============================================================================
class Y4MVideoStream : public IMediaStream {
public:
    bool open(const std::string& path, double fallbackFps, std::string& err) {
        file_.open(path, std::ios::binary);
        if (!file_) { err = "Cannot open Y4M file"; return false; }
        std::string header;
        std::getline(file_, header);
        if (header.rfind("YUV4MPEG2", 0) != 0) { err = "Invalid Y4M header"; return false; }

        int w = 0, h = 0;
        double fps = (fallbackFps > 0.0) ? fallbackFps : 24.0;
        std::istringstream iss(header);
        std::string tok;
        while (iss >> tok) {
            if (tok[0] == 'W') w = std::stoi(tok.substr(1));
            else if (tok[0] == 'H') h = std::stoi(tok.substr(1));
            else if (tok[0] == 'F') {
                auto colon = tok.find(':');
                if (colon != std::string::npos) {
                    double num = std::stod(tok.substr(1, colon - 1));
                    double den = std::stod(tok.substr(colon + 1));
                    if (den > 0.0) fps = num / den;
                }
            }
        }
        if (w <= 0 || h <= 0) { err = "Missing Y4M W/H"; return false; }
        dataStart_ = file_.tellg();
        frameBytes_ = static_cast<size_t>(w) * h * 3 / 2; // 4:2:0

        file_.seekg(0, std::ios::end);
        std::streamoff totalBytes = file_.tellg() - dataStart_;
        int estFrames = static_cast<int>(totalBytes / (frameBytes_ + 6));
        file_.seekg(dataStart_);

        info_.path = path;
        info_.type = MediaType::VIDEO_STREAM;
        info_.width = w;
        info_.height = h;
        info_.sourceFps = fps;
        info_.estimatedFrames = std::max(1, estFrames);
        info_.durationSec = info_.estimatedFrames / fps;
        info_.formatLabel = "Y4M";
        return true;
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override {
        file_.clear();
        file_.seekg(dataStart_);
        index_ = 0;
        std::string line;
        for (int i = 0; i < frameIndex; ++i) {
            if (!std::getline(file_, line)) return false;
            file_.seekg(static_cast<std::streamoff>(frameBytes_), std::ios::cur);
            index_++;
        }
        return true;
    }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        std::string marker;
        if (!std::getline(file_, marker)) return false;
        if (marker.rfind("FRAME", 0) != 0) return false;
        std::vector<uint8_t> yuv(frameBytes_);
        if (!file_.read(reinterpret_cast<char*>(yuv.data()), frameBytes_)) return false;

        int w = info_.width, h = info_.height;
        outFrame.width = w;
        outFrame.height = h;
        outFrame.timestampSec = index_ / info_.sourceFps;
        outFrame.durationSec = 1.0 / info_.sourceFps;
        outFrame.pixels.resize(static_cast<size_t>(w) * h * 4);

        const uint8_t* Y = yuv.data();
        const uint8_t* U = Y + w * h;
        const uint8_t* V = U + (w / 2) * (h / 2);

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int yy = Y[y * w + x] - 16;
                int uu = U[(y / 2) * (w / 2) + (x / 2)] - 128;
                int vv = V[(y / 2) * (w / 2) + (x / 2)] - 128;
                int r = (298 * yy + 409 * vv + 128) >> 8;
                int g = (298 * yy - 100 * uu - 208 * vv + 128) >> 8;
                int b = (298 * yy + 516 * uu + 128) >> 8;
                size_t dst = (static_cast<size_t>(y) * w + x) * 4;
                outFrame.pixels[dst + 0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
                outFrame.pixels[dst + 1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
                outFrame.pixels[dst + 2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
                outFrame.pixels[dst + 3] = 255;
            }
        }
        index_++;
        return true;
    }

private:
    MediaInfo info_;
    std::ifstream file_;
    std::streamoff dataStart_ = 0;
    size_t frameBytes_ = 0;
    int index_ = 0;
};

#ifdef __ANDROID__
// Hardware-accelerated Android NDK MediaCodec MP4/WebM Stream
class AndroidMediaCodecStream : public IMediaStream {
public:
    ~AndroidMediaCodecStream() override {
        if (codec_) { AMediaCodec_stop(codec_); AMediaCodec_delete(codec_); }
        if (extractor_) AMediaExtractor_delete(extractor_);
        if (fd_ >= 0) close(fd_);
    }

    bool open(const std::string& path, double fallbackFps, std::string& err) {
        fd_ = ::open(path.c_str(), O_RDONLY);
        if (fd_ < 0) { err = "Cannot open MP4 fd"; return false; }
        extractor_ = AMediaExtractor_new();
        struct stat st{};
        fstat(fd_, &st);
        if (AMediaExtractor_setDataSourceFd(extractor_, fd_, 0, st.st_size) != AMEDIA_OK) {
            err = "AMediaExtractor setDataSourceFd failed";
            return false;
        }
        int numTracks = static_cast<int>(AMediaExtractor_getTrackCount(extractor_));
        AMediaFormat* fmt = nullptr;
        const char* mime = nullptr;
        for (int i = 0; i < numTracks; ++i) {
            AMediaFormat* f = AMediaExtractor_getTrackFormat(extractor_, i);
            const char* m = nullptr;
            if (AMediaFormat_getString(f, AMEDIAFORMAT_KEY_MIME, &m) && m && std::strncmp(m, "video/", 6) == 0) {
                AMediaExtractor_selectTrack(extractor_, i);
                fmt = f;
                mime = m;
                break;
            }
            AMediaFormat_delete(f);
        }
        if (!fmt || !mime) { err = "No video track in container"; return false; }

        int32_t w = 0, h = 0, fps = 30;
        int64_t durUs = 0;
        AMediaFormat_getInt32(fmt, AMEDIAFORMAT_KEY_WIDTH, &w);
        AMediaFormat_getInt32(fmt, AMEDIAFORMAT_KEY_HEIGHT, &h);
        AMediaFormat_getInt32(fmt, AMEDIAFORMAT_KEY_FRAME_RATE, &fps);
        AMediaFormat_getInt64(fmt, AMEDIAFORMAT_KEY_DURATION, &durUs);

        codec_ = AMediaCodec_createDecoderByType(mime);
        if (!codec_ || AMediaCodec_configure(codec_, fmt, nullptr, nullptr, 0) != AMEDIA_OK ||
            AMediaCodec_start(codec_) != AMEDIA_OK) {
            AMediaFormat_delete(fmt);
            err = "AMediaCodec configure/start failed";
            return false;
        }
        AMediaFormat_delete(fmt);

        info_.path = path;
        info_.type = MediaType::VIDEO_STREAM;
        info_.width = w;
        info_.height = h;
        info_.sourceFps = (fps > 0) ? fps : (fallbackFps > 0 ? fallbackFps : 30.0);
        info_.durationSec = durUs / 1e6;
        info_.estimatedFrames = std::max(1, static_cast<int>(info_.durationSec * info_.sourceFps));
        info_.formatLabel = "MP4/AndroidCodec";
        return true;
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override {
        if (!extractor_ || !codec_) return false;
        int64_t targetUs = static_cast<int64_t>((frameIndex / info_.sourceFps) * 1e6);
        AMediaExtractor_seekTo(extractor_, targetUs, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);
        AMediaCodec_flush(codec_);
        index_ = frameIndex;
        eofInput_ = false;
        return true;
    }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        if (!codec_ || !extractor_) return false;
        while (true) {
            if (!eofInput_) {
                ssize_t inIdx = AMediaCodec_dequeueInputBuffer(codec_, 5000);
                if (inIdx >= 0) {
                    size_t bufSize = 0;
                    uint8_t* buf = AMediaCodec_getInputBuffer(codec_, inIdx, &bufSize);
                    ssize_t sampleSize = AMediaExtractor_readSampleData(extractor_, buf, bufSize);
                    if (sampleSize < 0) {
                        AMediaCodec_queueInputBuffer(codec_, inIdx, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                        eofInput_ = true;
                    } else {
                        int64_t pts = AMediaExtractor_getSampleTime(extractor_);
                        AMediaCodec_queueInputBuffer(codec_, inIdx, 0, sampleSize, pts, 0);
                        AMediaExtractor_advance(extractor_);
                    }
                }
            }
            AMediaCodecBufferInfo binfo{};
            ssize_t outIdx = AMediaCodec_dequeueOutputBuffer(codec_, &binfo, 10000);
            if (outIdx >= 0) {
                if (binfo.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
                    AMediaCodec_releaseOutputBuffer(codec_, outIdx, false);
                    return false;
                }
                size_t outSize = 0;
                uint8_t* yuv = AMediaCodec_getOutputBuffer(codec_, outIdx, &outSize);
                if (yuv && outSize >= static_cast<size_t>(info_.width) * info_.height * 3 / 2) {
                    int w = info_.width, h = info_.height;
                    outFrame.width = w;
                    outFrame.height = h;
                    outFrame.timestampSec = binfo.presentationTimeUs / 1e6;
                    outFrame.durationSec = 1.0 / info_.sourceFps;
                    outFrame.pixels.resize(static_cast<size_t>(w) * h * 4);
                    const uint8_t* Y = yuv;
                    const uint8_t* UV = yuv + w * h;
                    for (int y = 0; y < h; ++y) {
                        for (int x = 0; x < w; ++x) {
                            int yy = Y[y * w + x] - 16;
                            int uu = UV[(y / 2) * w + (x & ~1)] - 128;
                            int vv = UV[(y / 2) * w + (x & ~1) + 1] - 128;
                            size_t d = (static_cast<size_t>(y) * w + x) * 4;
                            outFrame.pixels[d + 0] = static_cast<uint8_t>(std::clamp((298 * yy + 409 * vv + 128) >> 8, 0, 255));
                            outFrame.pixels[d + 1] = static_cast<uint8_t>(std::clamp((298 * yy - 100 * uu - 208 * vv + 128) >> 8, 0, 255));
                            outFrame.pixels[d + 2] = static_cast<uint8_t>(std::clamp((298 * yy + 516 * uu + 128) >> 8, 0, 255));
                            outFrame.pixels[d + 3] = 255;
                        }
                    }
                    AMediaCodec_releaseOutputBuffer(codec_, outIdx, false);
                    index_++;
                    return true;
                }
                AMediaCodec_releaseOutputBuffer(codec_, outIdx, false);
            } else if (outIdx == AMEDIACODEC_INFO_TRY_AGAIN_LATER && eofInput_) {
                return false;
            }
        }
    }

private:
    MediaInfo info_;
    int fd_ = -1;
    AMediaExtractor* extractor_ = nullptr;
    AMediaCodec* codec_ = nullptr;
    int index_ = 0;
    bool eofInput_ = false;
};
#endif


#if !defined(__ANDROID__) && !defined(_WIN32)
// Streaming FFmpeg pipe decoder for MP4, MKV, WebM, MOV, JPG, WebP without loading full video into RAM
class FFmpegPipeStream : public IMediaStream {
public:
    ~FFmpegPipeStream() override {
        if (pipe_) pclose(pipe_);
    }

    bool open(const std::string& path, double fallbackFps, std::string& err) {
        // Probe metadata with ffprobe
        std::string probeCmd = "ffprobe -v error -select_streams v:0 "
                               "-show_entries stream=width,height,r_frame_rate,nb_frames,duration "
                               "-of default=noprint_wrappers=1:nokey=1 \"" + path + "\" 2>/dev/null";
        FILE* pf = popen(probeCmd.c_str(), "r");
        if (!pf) { err = "ffprobe not available"; return false; }
        std::vector<std::string> lines;
        char buf[256];
        while (fgets(buf, sizeof(buf), pf)) {
            std::string l(buf);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            lines.push_back(l);
        }
        int rc = pclose(pf);
        if (rc != 0 || lines.size() < 2) {
            err = "ffprobe failed to inspect media: " + path;
            return false;
        }
        int w = 0, h = 0;
        try {
            w = std::stoi(lines[0]);
            h = std::stoi(lines[1]);
        } catch (...) {
            err = "Invalid ffprobe dimensions";
            return false;
        }
        if (w <= 0 || h <= 0) { err = "Invalid video dimensions"; return false; }

        double fps = (fallbackFps > 0.0) ? fallbackFps : 24.0;
        if (lines.size() >= 3 && lines[2].find('/') != std::string::npos) {
            auto sl = lines[2].find('/');
            double num = std::stod(lines[2].substr(0, sl));
            double den = std::stod(lines[2].substr(sl + 1));
            if (den > 0.0 && num > 0.0) fps = num / den;
        }
        int estFrames = 1;
        if (lines.size() >= 4 && lines[3] != "N/A") {
            try { estFrames = std::max(1, std::stoi(lines[3])); } catch (...) {}
        }
        double dur = 0.0;
        if (lines.size() >= 5 && lines[4] != "N/A") {
            try { dur = std::stod(lines[4]); } catch (...) {}
        }
        if (dur <= 0.0 && estFrames > 1) dur = estFrames / fps;
        if (estFrames <= 1 && dur > 0.0) estFrames = std::max(1, static_cast<int>(std::round(dur * fps)));

        info_.path = path;
        std::string ext = toLower(fs::path(path).extension().string());
        info_.type = (ext == ".jpg" || ext == ".jpeg" || ext == ".webp" || estFrames <= 1)
                         ? MediaType::IMAGE_STATIC
                         : MediaType::VIDEO_STREAM;
        info_.width = w;
        info_.height = h;
        info_.sourceFps = (info_.type == MediaType::IMAGE_STATIC) ? 1.0 : fps;
        info_.durationSec = dur;
        info_.estimatedFrames = estFrames;
        info_.formatLabel = "FFmpeg(" + ext + ")";
        path_ = path;
        return openPipe(0);
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override {
        return openPipe(frameIndex);
    }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        if (!pipe_) return false;
        size_t need = static_cast<size_t>(info_.width) * info_.height * 4;
        outFrame.width = info_.width;
        outFrame.height = info_.height;
        outFrame.timestampSec = index_ / std::max(1.0, info_.sourceFps);
        outFrame.durationSec = 1.0 / std::max(1.0, info_.sourceFps);
        outFrame.pixels.resize(need);
        size_t got = fread(outFrame.pixels.data(), 1, need, pipe_);
        if (got < need) {
            pclose(pipe_);
            pipe_ = nullptr;
            return false;
        }
        index_++;
        return true;
    }

private:
    bool openPipe(int startFrame) {
        if (pipe_) { pclose(pipe_); pipe_ = nullptr; }
        double ss = (startFrame > 0 && info_.sourceFps > 0.0) ? (startFrame / info_.sourceFps) : 0.0;
        std::ostringstream cmd;
        cmd << "ffmpeg -v error ";
        if (ss > 0.0) cmd << "-ss " << ss << " ";
        cmd << "-i \"" << path_ << "\" -f rawvideo -pix_fmt rgba -";
        pipe_ = popen(cmd.str().c_str(), "r");
        index_ = startFrame;
        return pipe_ != nullptr;
    }

    MediaInfo info_;
    std::string path_;
    FILE* pipe_ = nullptr;
    int index_ = 0;
};
#endif


#ifdef _WIN32
namespace {
std::wstring toWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
}

// Native Windows Imaging Component (WIC) decoder for JPG, JPEG, WebP, PNG, BMP without external FFmpeg
bool decodeWICImage(const std::string& path, FrameRGBA& out, std::string& err) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool didInit = SUCCEEDED(hr);
    IWICImagingFactory* factory = nullptr;
    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        if (didInit) CoUninitialize();
        err = "WIC factory creation failed";
        return false;
    }

    IWICBitmapDecoder* decoder = nullptr;
    std::wstring wpath = toWide(path);
    hr = factory->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        factory->Release();
        if (didInit) CoUninitialize();
        err = "WIC failed to open image: " + path;
        return false;
    }

    IWICBitmapFrameDecode* frame = nullptr;
    hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr) && frame) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        IWICFormatConverter* conv = nullptr;
        hr = factory->CreateFormatConverter(&conv);
        if (SUCCEEDED(hr) && conv) {
            hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
            if (SUCCEEDED(hr) && w > 0 && h > 0) {
                out.width = static_cast<int>(w);
                out.height = static_cast<int>(h);
                out.pixels.resize(static_cast<size_t>(w) * h * 4);
                hr = conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.pixels.size()), out.pixels.data());
            }
            conv->Release();
        }
        frame->Release();
    }
    decoder->Release();
    factory->Release();
    if (didInit) CoUninitialize();
    if (FAILED(hr) || !out.valid()) {
        err = "WIC pixel conversion failed";
        return false;
    }
    return true;
}

// Native Windows Media Foundation (IMFSourceReader) streaming video decoder for MP4/MOV/AVI/WMV
class WindowsMediaFoundationStream : public IMediaStream {
public:
    ~WindowsMediaFoundationStream() override {
        if (reader_) reader_->Release();
        if (mfStarted_) MFShutdown();
        if (comInit_) CoUninitialize();
    }

    bool open(const std::string& path, double fallbackFps, std::string& err) {
        comInit_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        if (FAILED(MFStartup(MF_VERSION))) {
            err = "MFStartup failed";
            return false;
        }
        mfStarted_ = true;

        IMFAttributes* attrs = nullptr;
        MFCreateAttributes(&attrs, 1);
        if (attrs) attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

        std::wstring wpath = toWide(path);
        HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), attrs, &reader_);
        if (attrs) attrs->Release();
        if (FAILED(hr) || !reader_) {
            err = "Media Foundation cannot open video: " + path;
            return false;
        }

        IMFMediaType* outType = nullptr;
        MFCreateMediaType(&outType);
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = reader_->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outType);
        outType->Release();
        if (FAILED(hr)) {
            err = "Media Foundation RGB32 configuration failed";
            return false;
        }

        IMFMediaType* curType = nullptr;
        UINT32 w = 0, h = 0, fpsNum = 30, fpsDen = 1;
        if (SUCCEEDED(reader_->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType)) && curType) {
            MFGetAttributeSize(curType, MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(curType, MF_MT_FRAME_RATE, &fpsNum, &fpsDen);
            curType->Release();
        }
        if (w == 0 || h == 0) {
            err = "Invalid video dimensions from Media Foundation";
            return false;
        }

        double fps = (fpsDen > 0 && fpsNum > 0) ? (static_cast<double>(fpsNum) / fpsDen)
                                                : (fallbackFps > 0.0 ? fallbackFps : 30.0);
        double durSec = 0.0;
        PROPVARIANT var{};
        PropVariantInit(&var);
        if (SUCCEEDED(reader_->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var))) {
            if (var.vt == VT_UI8) durSec = static_cast<double>(var.uhVal.QuadPart) / 1e7;
            PropVariantClear(&var);
        }

        info_.path = path;
        info_.type = MediaType::VIDEO_STREAM;
        info_.width = static_cast<int>(w);
        info_.height = static_cast<int>(h);
        info_.sourceFps = fps;
        info_.durationSec = durSec;
        info_.estimatedFrames = std::max(1, static_cast<int>(std::round(durSec * fps)));
        info_.formatLabel = "WindowsMF";
        return true;
    }

    MediaInfo info() const override { return info_; }
    bool seekToFrame(int frameIndex) override {
        if (!reader_) return false;
        PROPVARIANT var{};
        PropVariantInit(&var);
        var.vt = VT_I8;
        var.hVal.QuadPart = static_cast<LONGLONG>((frameIndex / std::max(1.0, info_.sourceFps)) * 1e7);
        HRESULT hr = reader_->SetCurrentPosition(GUID_NULL, var);
        PropVariantClear(&var);
        index_ = frameIndex;
        return SUCCEEDED(hr);
    }
    int currentFrameIndex() const override { return index_; }
    bool nextFrame(FrameRGBA& outFrame) override {
        if (!reader_) return false;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = reader_->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &sample);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) || !sample) {
            if (sample) sample->Release();
            return false;
        }

        IMFMediaBuffer* buf = nullptr;
        hr = sample->ConvertToContiguousBuffer(&buf);
        if (SUCCEEDED(hr) && buf) {
            BYTE* ptr = nullptr;
            DWORD maxLen = 0, curLen = 0;
            if (SUCCEEDED(buf->Lock(&ptr, &maxLen, &curLen)) && ptr) {
                int w = info_.width, h = info_.height;
                size_t need = static_cast<size_t>(w) * h * 4;
                if (curLen >= need) {
                    outFrame.width = w;
                    outFrame.height = h;
                    outFrame.timestampSec = static_cast<double>(ts) / 1e7;
                    outFrame.durationSec = 1.0 / std::max(1.0, info_.sourceFps);
                    outFrame.pixels.resize(need);
                    // MF RGB32 is BGRA; convert to RGBA
                    for (int i = 0; i < w * h; ++i) {
                        outFrame.pixels[i * 4 + 0] = ptr[i * 4 + 2];
                        outFrame.pixels[i * 4 + 1] = ptr[i * 4 + 1];
                        outFrame.pixels[i * 4 + 2] = ptr[i * 4 + 0];
                        outFrame.pixels[i * 4 + 3] = 255;
                    }
                    index_++;
                }
                buf->Unlock();
            }
            buf->Release();
        }
        sample->Release();
        return outFrame.valid();
    }

private:
    MediaInfo info_;
    IMFSourceReader* reader_ = nullptr;
    bool comInit_ = false;
    bool mfStarted_ = false;
    int index_ = 0;
};
#endif

} // namespace

bool probeMedia(const std::string& path, MediaInfo& outInfo, std::string& outError) {
    auto stream = openMediaStream(path, 24.0, outError);
    if (!stream) return false;
    outInfo = stream->info();
    return true;
}

std::unique_ptr<IMediaStream> openMediaStream(
    const std::string& path,
    double fallbackFps,
    std::string& outError
) {
    if (fs::is_directory(path)) {
        auto seq = std::make_unique<ImageSequenceStream>();
        if (seq->open(path, fallbackFps, outError)) return seq;
        return nullptr;
    }

    std::string ext = toLower(fs::path(path).extension().string());
    if (ext == ".gif") {
        auto gif = std::make_unique<GifStream>();
        if (gif->open(path, fallbackFps, outError)) return gif;
        return nullptr;
    }
    if (ext == ".y4m") {
        auto y4m = std::make_unique<Y4MVideoStream>();
        if (y4m->open(path, fallbackFps, outError)) return y4m;
        return nullptr;
    }
    if (ext == ".mp4" || ext == ".mkv" || ext == ".webm" || ext == ".mov" || ext == ".avi" ||
        ext == ".jpg" || ext == ".jpeg" || ext == ".webp") {
#ifdef __ANDROID__
        if (ext == ".mp4" || ext == ".mkv" || ext == ".webm" || ext == ".mov") {
            auto amc = std::make_unique<AndroidMediaCodecStream>();
            if (amc->open(path, fallbackFps, outError)) return amc;
            return nullptr;
        }
        outError = "JPG/WebP not natively supported on Android without external decoder; use PNG, GIF, BMP, MP4, MKV, WebM, or MOV.";
        return nullptr;
#elif defined(_WIN32)
        if (ext == ".jpg" || ext == ".jpeg" || ext == ".webp") {
            class WicStaticStream : public IMediaStream {
            public:
                bool open(const std::string& p, std::string& e) {
                    if (!decodeWICImage(p, f_, e)) return false;
                    info_.path = p; info_.type = MediaType::IMAGE_STATIC;
                    info_.width = f_.width; info_.height = f_.height;
                    info_.sourceFps = 1.0; info_.estimatedFrames = 1; info_.formatLabel = "WIC";
                    return true;
                }
                MediaInfo info() const override { return info_; }
                bool seekToFrame(int i) override { idx_ = (i == 0) ? 0 : 1; return true; }
                int currentFrameIndex() const override { return idx_; }
                bool nextFrame(FrameRGBA& o) override { if (idx_ > 0) return false; o = f_; idx_ = 1; return true; }
            private:
                MediaInfo info_; FrameRGBA f_; int idx_ = 0;
            };
            auto ws = std::make_unique<WicStaticStream>();
            if (ws->open(path, outError)) return ws;
            return nullptr;
        } else {
            auto wmf = std::make_unique<WindowsMediaFoundationStream>();
            if (wmf->open(path, fallbackFps, outError)) return wmf;
            return nullptr;
        }
#else
        auto ffp = std::make_unique<FFmpegPipeStream>();
        if (ffp->open(path, fallbackFps, outError)) return ffp;
        return nullptr;
#endif
    }

    auto img = std::make_unique<StaticImageStream>();
    if (img->open(path, outError)) return img;
    return nullptr;
}

} // namespace shiny
