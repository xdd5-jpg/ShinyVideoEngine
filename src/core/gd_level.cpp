#include "gd_level.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <zlib.h>

namespace fs = std::filesystem;

namespace shiny {

namespace {

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string fmtFloat(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    std::string s(buf);
    while (s.size() > 1 && s.back() == '0' && s[s.size() - 2] != '.') s.pop_back();
    if (s.size() >= 2 && s.substr(s.size() - 2) == ".0") s.resize(s.size() - 2);
    return s;
}

} // namespace

std::string GDObject::serialize() const {
    std::ostringstream os;
    os << "1," << id
       << ",2," << fmtFloat(x)
       << ",3," << fmtFloat(y);

    if (id == 211 || id == 917) {
        os << ",21," << colorChannel
           << ",24," << zLayer
           << ",25," << zOrder;
        if (std::abs(scaleX - scaleY) < 1e-4f) {
            if (std::abs(scaleX - 1.0f) > 1e-4f) os << ",32," << fmtFloat(scaleX);
        } else {
            os << ",128," << fmtFloat(scaleX) << ",129," << fmtFloat(scaleY);
        }
        if (useHsv && !hsv.empty()) {
            os << ",41,1,43," << hsv;
        }
        if (dontFade) os << ",64,1";
        if (dontEnter) os << ",67,1";
    } else if (id == 1049) { // Toggle Trigger
        os << ",51," << targetGroup
           << ",56," << (activateGroup ? 1 : 0);
        if (spawnTriggered) os << ",62,1";
        if (multiTrigger) os << ",87,1";
    } else if (id == 1268) { // Spawn Trigger
        os << ",51," << targetGroup
           << ",63," << fmtFloat(spawnDelay);
        if (spawnTriggered) os << ",62,1";
        if (multiTrigger) os << ",87,1";
    } else if (id == 899) { // Color Trigger
        os << ",23," << targetColorChannel
           << ",7," << static_cast<int>(trigR)
           << ",8," << static_cast<int>(trigG)
           << ",9," << static_cast<int>(trigB)
           << ",10," << fmtFloat(duration)
           << ",35," << fmtFloat(opacity)
           << ",36,1";
        if (spawnTriggered) os << ",62,1";
        if (multiTrigger) os << ",87,1";
    } else if (id == 1007) { // Alpha Trigger
        os << ",51," << targetGroup
           << ",10," << fmtFloat(duration)
           << ",35," << fmtFloat(opacity);
        if (spawnTriggered) os << ",62,1";
        if (multiTrigger) os << ",87,1";
    } else if (id == 901) { // Move Trigger
        os << ",51," << targetGroup
           << ",28," << fmtFloat(moveX)
           << ",29," << fmtFloat(moveY)
           << ",10," << fmtFloat(duration);
        if (lockToPlayerX) os << ",58,1";
        if (lockToPlayerY) os << ",59,1";
        if (spawnTriggered) os << ",62,1";
        if (multiTrigger) os << ",87,1";
    }

    if (!groups.empty()) {
        os << ",57,";
        for (size_t i = 0; i < groups.size(); ++i) {
            if (i > 0) os << ".";
            os << groups[i];
        }
    }
    return os.str();
}

std::string GDLevel::buildLevelString() const {
    std::ostringstream os;
    // GD 2.2 Level Header with BG/G/White (1000, 1001, 1004) + palette + dynamic tile channels
    os << "kS38,1_20_2_24_3_36_11_255_12_255_13_255_4_-1_6_1000_7_1_15_1_18_0_8_1|"
       << "1_10_2_12_3_20_11_255_12_255_13_255_4_-1_6_1001_7_1_15_1_18_0_8_1|"
       << "1_255_2_255_3_255_11_255_12_255_13_255_4_-1_6_1004_7_1_15_1_18_0_8_1|"
       << "1_255_2_0_3_0_11_255_12_255_13_255_4_-1_6_199_7_1_15_1_18_0_8_1";

    for (size_t i = 0; i < paletteChannels.size() && i < 160; ++i) {
        const auto& c = paletteChannels[i];
        os << "|1_" << static_cast<int>(c.r)
           << "_2_" << static_cast<int>(c.g)
           << "_3_" << static_cast<int>(c.b)
           << "_11_255_12_255_13_255_4_-1_6_" << (i + 1)
           << "_7_1_15_1_18_0_8_1";
    }

    // Dynamic per-tile channels start at 200..999 for MAX Color Trigger 899 in-place updates
    for (size_t i = 0; i < dynamicTileChannels.size() && i < 790; ++i) {
        const auto& c = dynamicTileChannels[i];
        os << "|1_" << static_cast<int>(c.r)
           << "_2_" << static_cast<int>(c.g)
           << "_3_" << static_cast<int>(c.b)
           << "_11_255_12_255_13_255_4_-1_6_" << (200 + i)
           << "_7_1_15_1_18_0_8_1";
    }

    os << ",kA13,0,kA15,0,kA16,0,kA17,0,kA18,0,kA2,0,kA3,0,kA4,0,kA6,0,kA7,0,kA8,0,kA9,0,kA10,0,kA11,0;";

    for (const auto& obj : objects) {
        os << obj.serialize() << ";";
    }
    return os.str();
}

std::string base64UrlEncode(const std::vector<uint8_t>& data) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t b0 = data[i];
        uint32_t b1 = (i + 1 < data.size()) ? data[i + 1] : 0;
        uint32_t b2 = (i + 2 < data.size()) ? data[i + 2] : 0;
        uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(tbl[(triple >> 18) & 0x3F]);
        out.push_back(tbl[(triple >> 12) & 0x3F]);
        out.push_back((i + 1 < data.size()) ? tbl[(triple >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < data.size()) ? tbl[triple & 0x3F] : '=');
    }
    return out;
}

bool base64UrlDecode(const std::string& input, std::vector<uint8_t>& out) {
    auto val = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    out.clear();
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : input) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        int v = val(c);
        if (v < 0) return false;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
        }
    }
    return true;
}

bool gzipCompress(const std::string& input, std::vector<uint8_t>& out) {
    z_stream zs{};
    if (deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return false;
    }
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());

    out.resize(compressBound(static_cast<uLong>(input.size())) + 64);
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());

    int ret = deflate(&zs, Z_FINISH);
    deflateEnd(&zs);
    if (ret != Z_STREAM_END) return false;
    out.resize(zs.total_out);
    return true;
}

bool gzipDecompress(const std::vector<uint8_t>& input, std::string& out) {
    if (input.empty()) return false;
    z_stream zs{};
    if (inflateInit2(&zs, 15 + 32) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(input.data());
    zs.avail_in = static_cast<uInt>(input.size());

    std::vector<char> chunk(65536);
    out.clear();
    int ret = Z_OK;
    do {
        zs.next_out = reinterpret_cast<Bytef*>(chunk.data());
        zs.avail_out = static_cast<uInt>(chunk.size());
        ret = inflate(&zs, 0);
        if (out.size() < zs.total_out) {
            out.append(chunk.data(), zs.total_out - out.size());
        }
    } while (ret == Z_OK);

    inflateEnd(&zs);
    return ret == Z_STREAM_END;
}

bool exportGmdVerified(
    const GDLevel& level,
    const std::string& outputPath,
    GmdValidationReport& outReport,
    std::string& outError
) {
    try {
        fs::path p(outputPath);
        if (p.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            if (ec) {
                outError = "Failed to create output directory: " + ec.message();
                return false;
            }
        }
    } catch (const std::exception& e) {
        outError = std::string("Filesystem error: ") + e.what();
        return false;
    }

    std::string lvlStr = level.buildLevelString();
    std::vector<uint8_t> gz;
    if (!gzipCompress(lvlStr, gz)) {
        outError = "Gzip compression of level string failed";
        return false;
    }
    std::string k4 = base64UrlEncode(gz);

    std::ostringstream xml;
    xml << "<?xml version=\"1.0\"?>\n"
        << "<plist version=\"1.0\" gjver=\"2.0\">\n"
        << "  <dict>\n"
        << "    <k>kCEK</k><i>4</i>\n"
        << "    <k>k2</k><s>" << xmlEscape(level.name) << "</s>\n"
        << "    <k>k4</k><s>" << k4 << "</s>\n"
        << "    <k>k5</k><s>" << xmlEscape(level.creator) << "</s>\n"
        << "    <k>k13</k><t/>\n"
        << "    <k>k21</k><i>2</i>\n"
        << "    <k>k50</k><i>45</i>\n"
        << "  </dict>\n"
        << "</plist>\n";

    std::string xmlStr = xml.str();
    std::string tmpPath = outputPath + ".part";
    {
        std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
        if (!f) {
            outError = "Cannot open temporary export file for writing: " + tmpPath;
            return false;
        }
        f.write(xmlStr.data(), static_cast<std::streamsize>(xmlStr.size()));
        f.flush();
        if (!f.good()) {
            outError = "Write error (disk full or permission denied) on: " + tmpPath;
            std::error_code ec;
            fs::remove(tmpPath, ec);
            return false;
        }
    }

    std::error_code ec;
    uint64_t writtenSize = fs::file_size(tmpPath, ec);
    if (ec || writtenSize != xmlStr.size()) {
        outError = "Written file size mismatch during verification";
        fs::remove(tmpPath, ec);
        return false;
    }

    fs::rename(tmpPath, outputPath, ec);
    if (ec) {
        outError = "Atomic rename failed: " + ec.message();
        fs::remove(tmpPath, ec);
        return false;
    }

    if (!importAndValidateGmd(outputPath, outReport, nullptr)) {
        outError = "Round-trip validation failed: " + outReport.error;
        return false;
    }
    return true;
}

bool importAndValidateGmd(
    const std::string& gmdPath,
    GmdValidationReport& outReport,
    GDLevel* outParsedLevel
) {
    outReport = GmdValidationReport{};
    std::error_code ec;
    if (!fs::exists(gmdPath, ec) || !fs::is_regular_file(gmdPath, ec)) {
        outReport.error = "File does not exist";
        return false;
    }
    outReport.fileBytes = fs::file_size(gmdPath, ec);
    if (outReport.fileBytes < 64) {
        outReport.error = "File too small to be a valid .gmd";
        return false;
    }

    std::ifstream f(gmdPath, std::ios::binary);
    if (!f) {
        outReport.error = "Unable to open .gmd for reading";
        return false;
    }
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    auto extractTag = [&](const std::string& key) -> std::string {
        std::string marker = "<k>" + key + "</k><s>";
        auto p = content.find(marker);
        if (p == std::string::npos) return "";
        p += marker.size();
        auto e = content.find("</s>", p);
        if (e == std::string::npos) return "";
        return content.substr(p, e - p);
    };

    outReport.levelName = extractTag("k2");
    std::string k4 = extractTag("k4");
    if (k4.empty()) {
        outReport.error = "Missing <k>k4</k> level data in .gmd";
        return false;
    }

    std::vector<uint8_t> gz;
    if (!base64UrlDecode(k4, gz)) {
        outReport.error = "Invalid Base64 in k4";
        return false;
    }

    std::string lvlStr;
    if (!gzipDecompress(gz, lvlStr)) {
        outReport.error = "Gzip decompression failed for k4";
        return false;
    }
    outReport.decompressedBytes = lvlStr.size();

    size_t semi = lvlStr.find(';');
    if (semi == std::string::npos) {
        outReport.error = "Missing header separator ';' in level string";
        return false;
    }
    std::string header = lvlStr.substr(0, semi);
    outReport.hasValidHeader = (header.find("kS38,") != std::string::npos && header.find("kA2,") != std::string::npos);
    if (!outReport.hasValidHeader) {
        outReport.error = "Invalid GD 2.2 level header (missing kS38/kA2)";
        return false;
    }

    if (outParsedLevel) {
        outParsedLevel->name = outReport.levelName;
        outParsedLevel->creator = extractTag("k5");
        outParsedLevel->objects.clear();
    }

    size_t pos = semi + 1;
    while (pos < lvlStr.size()) {
        size_t next = lvlStr.find(';', pos);
        if (next == std::string::npos) next = lvlStr.size();
        std::string objStr = lvlStr.substr(pos, next - pos);
        pos = next + 1;
        if (objStr.empty()) continue;

        GDObject obj;
        std::istringstream iss(objStr);
        std::string k, v;
        while (std::getline(iss, k, ',') && std::getline(iss, v, ',')) {
            int key = std::stoi(k);
            if (key == 1) obj.id = std::stoi(v);
            else if (key == 2) obj.x = std::stof(v);
            else if (key == 3) obj.y = std::stof(v);
            else if (key == 21) {
                obj.colorChannel = std::stoi(v);
                outReport.maxColorChannel = std::max(outReport.maxColorChannel, obj.colorChannel);
            }
            else if (key == 23) {
                obj.targetColorChannel = std::stoi(v);
                outReport.maxColorChannel = std::max(outReport.maxColorChannel, obj.targetColorChannel);
            }
            else if (key == 51) obj.targetGroup = std::stoi(v);
            else if (key == 56) obj.activateGroup = (std::stoi(v) != 0);
            else if (key == 58) obj.lockToPlayerX = (std::stoi(v) != 0);
            else if (key == 59) obj.lockToPlayerY = (std::stoi(v) != 0);
            else if (key == 62) obj.spawnTriggered = (std::stoi(v) != 0);
            else if (key == 63) obj.spawnDelay = std::stof(v);
            else if (key == 87) obj.multiTrigger = (std::stoi(v) != 0);
            else if (key == 128) obj.scaleX = std::stof(v);
            else if (key == 129) obj.scaleY = std::stof(v);
            else if (key == 57) {
                std::istringstream gss(v);
                std::string g;
                while (std::getline(gss, g, '.')) {
                    if (!g.empty()) {
                        int gid = std::stoi(g);
                        if (gid < 1 || gid > 9999) {
                            outReport.error = "Group ID out of GD valid range (1..9999)";
                            return false;
                        }
                        outReport.maxGroupId = std::max(outReport.maxGroupId, gid);
                        obj.groups.push_back(gid);
                    }
                }
            }
        }

        if (!std::isfinite(obj.x) || !std::isfinite(obj.y)) {
            outReport.error = "Non-finite object coordinate detected";
            return false;
        }

        outReport.totalObjects++;
        if (obj.id == 211 || obj.id == 917) outReport.visualObjects++;
        else {
            outReport.triggerObjects++;
            if (obj.id == 1049) outReport.toggleTriggers++;
            else if (obj.id == 1268) outReport.spawnTriggers++;
            else if (obj.id == 899) outReport.colorTriggers++;
            else if (obj.id == 901) {
                outReport.moveTriggers++;
                if (obj.lockToPlayerX && obj.targetGroup == 1) outReport.hasScreenLockTrigger = true;
            }
        }

        if (outParsedLevel) outParsedLevel->objects.push_back(std::move(obj));
    }

    if (outReport.totalObjects == 0) {
        outReport.error = "Level contains zero objects";
        return false;
    }

    outReport.valid = true;
    return true;
}

} // namespace shiny
