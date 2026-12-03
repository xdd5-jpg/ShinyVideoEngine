#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace shiny::zlib_compat {

inline uint32_t crc32(const uint8_t* data, size_t len, uint32_t seed = 0) {
    uint32_t c = seed ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

inline uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

namespace detail {

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCnt = 0;

    void ensure(int n) {
        while (bitCnt < n && bytePos < size) {
            bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCnt;
            bitCnt += 8;
        }
    }
    bool readBits(int n, uint32_t& out) {
        ensure(n);
        if (bitCnt < n) return false;
        out = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCnt -= n;
        return true;
    }
    void alignByte() {
        int drop = bitCnt & 7;
        bitBuf >>= drop;
        bitCnt -= drop;
    }
    bool readBytes(uint8_t* dst, size_t n) {
        alignByte();
        while (n > 0 && bitCnt >= 8) {
            *dst++ = static_cast<uint8_t>(bitBuf & 0xFFu);
            bitBuf >>= 8;
            bitCnt -= 8;
            --n;
        }
        if (bytePos + n > size) return false;
        if (n > 0) {
            std::memcpy(dst, data + bytePos, n);
            bytePos += n;
        }
        return true;
    }
};

struct HuffTable {
    static constexpr int MAX_BITS = 15;
    std::array<int, MAX_BITS + 1> count{};
    std::array<int, MAX_BITS + 1> offset{};
    std::vector<int> symbols;

    bool build(const int* lengths, int numSyms) {
        count.fill(0);
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] < 0 || lengths[i] > MAX_BITS) return false;
            count[lengths[i]]++;
        }
        if (count[0] == numSyms) return true;
        int left = 1;
        for (int len = 1; len <= MAX_BITS; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return false;
        }
        offset[1] = 0;
        for (int len = 1; len < MAX_BITS; ++len) {
            offset[len + 1] = offset[len] + count[len];
        }
        symbols.assign(numSyms, 0);
        auto offs = offset;
        for (int sym = 0; sym < numSyms; ++sym) {
            if (lengths[sym] != 0) {
                symbols[offs[lengths[sym]]++] = sym;
            }
        }
        return true;
    }

    bool decode(BitReader& br, int& outSym) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= MAX_BITS; ++len) {
            uint32_t b = 0;
            if (!br.readBits(1, b)) return false;
            code |= static_cast<int>(b);
            int cnt = count[len];
            if (code - cnt < first) {
                outSym = symbols[index + (code - first)];
                return true;
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return false;
    }
};

inline bool inflateRaw(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out) {
    static constexpr int lenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr int lenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr int distBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr int distExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr int clOrder[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    BitReader br{src, srcLen, 0, 0, 0};
    out.clear();

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.readBits(1, bfinal) || !br.readBits(2, btype)) return false;

        if (btype == 0) {
            uint8_t hdr[4];
            if (!br.readBytes(hdr, 4)) return false;
            uint16_t len = static_cast<uint16_t>(hdr[0]) | (static_cast<uint16_t>(hdr[1]) << 8);
            uint16_t nlen = static_cast<uint16_t>(hdr[2]) | (static_cast<uint16_t>(hdr[3]) << 8);
            if ((len ^ 0xFFFFu) != nlen) return false;
            size_t oldSz = out.size();
            out.resize(oldSz + len);
            if (!br.readBytes(out.data() + oldSz, len)) return false;
        } else if (btype == 1 || btype == 2) {
            HuffTable litTable, distTable;
            if (btype == 1) {
                int litLens[288], distLens[32];
                for (int i = 0; i <= 143; ++i) litLens[i] = 8;
                for (int i = 144; i <= 255; ++i) litLens[i] = 9;
                for (int i = 256; i <= 279; ++i) litLens[i] = 7;
                for (int i = 280; i <= 287; ++i) litLens[i] = 8;
                for (int i = 0; i < 32; ++i) distLens[i] = 5;
                if (!litTable.build(litLens, 288) || !distTable.build(distLens, 32)) return false;
            } else {
                uint32_t hlit = 0, hdist = 0, hclen = 0;
                if (!br.readBits(5, hlit) || !br.readBits(5, hdist) || !br.readBits(4, hclen)) return false;
                int nlit = static_cast<int>(hlit) + 257;
                int ndist = static_cast<int>(hdist) + 1;
                int ncl = static_cast<int>(hclen) + 4;
                if (nlit > 286 || ndist > 30) return false;

                int clLens[19] = {};
                for (int i = 0; i < ncl; ++i) {
                    uint32_t v = 0;
                    if (!br.readBits(3, v)) return false;
                    clLens[clOrder[i]] = static_cast<int>(v);
                }
                HuffTable clTable;
                if (!clTable.build(clLens, 19)) return false;

                std::vector<int> allLens(nlit + ndist, 0);
                int idx = 0;
                while (idx < nlit + ndist) {
                    int sym = 0;
                    if (!clTable.decode(br, sym)) return false;
                    if (sym < 16) {
                        allLens[idx++] = sym;
                    } else {
                        int rep = 0, val = 0;
                        uint32_t ex = 0;
                        if (sym == 16) {
                            if (idx == 0 || !br.readBits(2, ex)) return false;
                            val = allLens[idx - 1];
                            rep = 3 + static_cast<int>(ex);
                        } else if (sym == 17) {
                            if (!br.readBits(3, ex)) return false;
                            val = 0;
                            rep = 3 + static_cast<int>(ex);
                        } else {
                            if (!br.readBits(7, ex)) return false;
                            val = 0;
                            rep = 11 + static_cast<int>(ex);
                        }
                        if (idx + rep > nlit + ndist) return false;
                        for (int r = 0; r < rep; ++r) allLens[idx++] = val;
                    }
                }
                if (!litTable.build(allLens.data(), nlit) || !distTable.build(allLens.data() + nlit, ndist)) {
                    return false;
                }
            }

            while (true) {
                int sym = 0;
                if (!litTable.decode(br, sym)) return false;
                if (sym < 256) {
                    out.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else {
                    int lIdx = sym - 257;
                    if (lIdx < 0 || lIdx >= 29) return false;
                    uint32_t exL = 0;
                    if (lenExtra[lIdx] > 0 && !br.readBits(lenExtra[lIdx], exL)) return false;
                    int length = lenBase[lIdx] + static_cast<int>(exL);

                    int dSym = 0;
                    if (!distTable.decode(br, dSym) || dSym < 0 || dSym >= 30) return false;
                    uint32_t exD = 0;
                    if (distExtra[dSym] > 0 && !br.readBits(distExtra[dSym], exD)) return false;
                    size_t dist = static_cast<size_t>(distBase[dSym] + exD);
                    if (dist == 0 || dist > out.size()) return false;

                    for (int k = 0; k < length; ++k) {
                        out.push_back(out[out.size() - dist]);
                    }
                }
            }
        } else {
            return false;
        }
    } while (!bfinal);
    return true;
}

struct BitWriter {
    std::vector<uint8_t> buf;
    uint32_t bitBuf = 0;
    int bitCnt = 0;

    void writeBits(uint32_t val, int n) {
        bitBuf |= (val << bitCnt);
        bitCnt += n;
        while (bitCnt >= 8) {
            buf.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
            bitBuf >>= 8;
            bitCnt -= 8;
        }
    }
    void writeRevBits(uint32_t code, int n) {
        uint32_t rev = 0;
        for (int i = 0; i < n; ++i) {
            if (code & (1u << (n - 1 - i))) rev |= (1u << i);
        }
        writeBits(rev, n);
    }
    void flush() {
        if (bitCnt > 0) {
            buf.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
            bitBuf = 0;
            bitCnt = 0;
        }
    }
};

inline void deflateFixedRaw(const uint8_t* src, size_t len, std::vector<uint8_t>& out) {
    static constexpr int lenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr int lenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr int distBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr int distExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    BitWriter bw;
    bw.writeBits(1, 1); // BFINAL = 1
    bw.writeBits(1, 2); // BTYPE = 01 (Fixed Huffman)

    auto emitLit = [&](int sym) {
        if (sym <= 143) bw.writeRevBits(0x30u + sym, 8);
        else if (sym <= 255) bw.writeRevBits(0x190u + (sym - 144), 9);
        else if (sym <= 279) bw.writeRevBits(0x00u + (sym - 256), 7);
        else bw.writeRevBits(0xC0u + (sym - 280), 8);
    };

    std::vector<int> head(32768, -1);
    std::vector<int> prev(len, -1);
    auto hash3 = [&](size_t i) -> uint32_t {
        return ((static_cast<uint32_t>(src[i]) << 10) ^
                (static_cast<uint32_t>(src[i + 1]) << 5) ^
                 static_cast<uint32_t>(src[i + 2])) & 0x7FFFu;
    };

    size_t i = 0;
    while (i < len) {
        int bestLen = 0;
        int bestDist = 0;
        if (i + 2 < len) {
            uint32_t h = hash3(i);
            int cand = head[h];
            prev[i] = cand;
            head[h] = static_cast<int>(i);

            int chain = 0;
            while (cand >= 0 && chain < 32) {
                int dist = static_cast<int>(i) - cand;
                if (dist > 32768) break;
                int maxL = static_cast<int>(std::min<size_t>(258, len - i));
                if (src[cand + bestLen] == src[i + bestLen]) {
                    int m = 0;
                    while (m < maxL && src[cand + m] == src[i + m]) ++m;
                    if (m >= 3 && m > bestLen) {
                        bestLen = m;
                        bestDist = dist;
                        if (m == 258) break;
                    }
                }
                cand = prev[cand];
                ++chain;
            }
        }

        if (bestLen >= 3) {
            int lIdx = 28;
            for (int k = 0; k < 28; ++k) {
                if (bestLen < lenBase[k + 1]) { lIdx = k; break; }
            }
            emitLit(257 + lIdx);
            if (lenExtra[lIdx] > 0) bw.writeBits(bestLen - lenBase[lIdx], lenExtra[lIdx]);

            int dIdx = 29;
            for (int k = 0; k < 29; ++k) {
                if (bestDist < distBase[k + 1]) { dIdx = k; break; }
            }
            bw.writeRevBits(static_cast<uint32_t>(dIdx), 5);
            if (distExtra[dIdx] > 0) bw.writeBits(bestDist - distBase[dIdx], distExtra[dIdx]);

            for (int k = 1; k < bestLen && i + k + 2 < len; ++k) {
                uint32_t h = hash3(i + k);
                prev[i + k] = head[h];
                head[h] = static_cast<int>(i + k);
            }
            i += bestLen;
        } else {
            emitLit(src[i]);
            ++i;
        }
    }
    emitLit(256); // EOB
    bw.flush();
    out = std::move(bw.buf);
}

} // namespace detail

inline bool zlibDecompress(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out) {
    if (srcLen < 6) return false;
    uint8_t cmf = src[0], flg = src[1];
    if ((cmf & 0x0F) != 8 || (((static_cast<uint16_t>(cmf) << 8) | flg) % 31) != 0) return false;
    size_t hdrLen = (flg & 0x20) ? 6 : 2;
    if (srcLen < hdrLen + 4) return false;
    return detail::inflateRaw(src + hdrLen, srcLen - hdrLen - 4, out);
}

inline bool zlibCompress(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out) {
    std::vector<uint8_t> raw;
    detail::deflateFixedRaw(src, srcLen, raw);
    uint32_t adl = adler32(src, srcLen);
    out.clear();
    out.reserve(2 + raw.size() + 4);
    out.push_back(0x78);
    out.push_back(0x9C);
    out.insert(out.end(), raw.begin(), raw.end());
    out.push_back(static_cast<uint8_t>((adl >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((adl >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((adl >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(adl & 0xFF));
    return true;
}

inline bool gzipCompress(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out) {
    std::vector<uint8_t> raw;
    detail::deflateFixedRaw(src, srcLen, raw);
    uint32_t crc = crc32(src, srcLen);
    uint32_t isize = static_cast<uint32_t>(srcLen & 0xFFFFFFFFu);

    out.clear();
    out.reserve(10 + raw.size() + 8);
    // Standard 10-byte GZIP header
    const uint8_t hdr[10] = {0x1F, 0x8B, 0x08, 0x00, 0, 0, 0, 0, 0x02, 0x03};
    out.insert(out.end(), hdr, hdr + 10);
    out.insert(out.end(), raw.begin(), raw.end());
    for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>((crc >> (k * 8)) & 0xFF));
    for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>((isize >> (k * 8)) & 0xFF));
    return true;
}

inline bool gzipDecompress(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out) {
    if (srcLen < 18 || src[0] != 0x1F || src[1] != 0x8B || src[2] != 0x08) return false;
    uint8_t flg = src[3];
    size_t pos = 10;
    if (flg & 0x04) { // FEXTRA
        if (pos + 2 > srcLen) return false;
        uint16_t xlen = static_cast<uint16_t>(src[pos]) | (static_cast<uint16_t>(src[pos + 1]) << 8);
        pos += 2 + xlen;
    }
    if (flg & 0x08) { while (pos < srcLen && src[pos] != 0) pos++; pos++; }
    if (flg & 0x10) { while (pos < srcLen && src[pos] != 0) pos++; pos++; }
    if (flg & 0x02) pos += 2;
    if (pos + 8 > srcLen) return false;

    if (!detail::inflateRaw(src + pos, srcLen - pos - 8, out)) return false;

    uint32_t expectedCrc = 0;
    for (int k = 0; k < 4; ++k) expectedCrc |= static_cast<uint32_t>(src[srcLen - 8 + k]) << (k * 8);
    return crc32(out.data(), out.size()) == expectedCrc;
}

} // namespace shiny::zlib_compat
