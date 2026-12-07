#pragma once
// imitacion minima del API de medios del NDK, solo para probar la logica de main.cpp fuera de Android
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <sys/types.h>

// enumeracion como en el NDK real: no se deja asignar un int suelto
enum media_status_t : int { AMEDIA_OK = 0, AMEDIA_ERROR_UNKNOWN = -10000 };
enum { AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM = 4 };
enum { AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED = -2, AMEDIACODEC_INFO_TRY_AGAIN_LATER = -1 };
struct AMediaCodecBufferInfo { int32_t offset; int32_t size; int64_t presentationTimeUs; uint32_t flags; };
struct ANativeWindow; struct AMediaCrypto;

struct FakeCfg { int frames = 10, codedW = 128, codedH = 64, cropW = 100, cropH = 60, colorFormat = 21; int64_t pts0 = 1000000, dt = 40000; bool entrega709 = false; int declarados = 0; bool rechazaFd = false, rechazaRuta = false; int usosFd = 0, usosRuta = 0; };   // declarados: cuadros que dice la cabecera (0 = los que hay); rechaza*: el sistema se niega a abrir por descriptor o por ruta
inline FakeCfg& fakeCfg() { static FakeCfg c; return c; }

struct AMediaFormat { std::map<std::string, int64_t> n; std::map<std::string, std::string> s; };
struct AMediaExtractor { int sig = 0; };
struct AMediaCodec { std::deque<int> pend; bool eos = false, formatoEnviado = false, eosEnviado = false; std::vector<uint8_t> in, out; };

inline AMediaExtractor* AMediaExtractor_new() { return new AMediaExtractor(); }
inline media_status_t AMediaExtractor_delete(AMediaExtractor* e) { delete e; return AMEDIA_OK; }
inline media_status_t AMediaExtractor_setDataSource(AMediaExtractor*, const char*) { fakeCfg().usosRuta++; return fakeCfg().rechazaRuta ? AMEDIA_ERROR_UNKNOWN : AMEDIA_OK; }
inline media_status_t AMediaExtractor_setDataSourceFd(AMediaExtractor*, int fd, off64_t, off64_t largo) { fakeCfg().usosFd++; return (fakeCfg().rechazaFd || fd < 0 || largo <= 0) ? AMEDIA_ERROR_UNKNOWN : AMEDIA_OK; }
inline size_t AMediaExtractor_getTrackCount(AMediaExtractor*) { return 2; }
inline AMediaFormat* AMediaExtractor_getTrackFormat(AMediaExtractor*, size_t i) {
    auto* f = new AMediaFormat();
    if (i == 0) { f->s["mime"] = "audio/mp4a-latm"; return f; }
    f->s["mime"] = "video/avc"; f->n["width"] = fakeCfg().cropW; f->n["height"] = fakeCfg().cropH;
    f->n["durationUs"] = (fakeCfg().declarados > 0 ? fakeCfg().declarados : fakeCfg().frames) * fakeCfg().dt;
    return f;
}
inline media_status_t AMediaExtractor_selectTrack(AMediaExtractor*, size_t) { return AMEDIA_OK; }
inline ssize_t AMediaExtractor_readSampleData(AMediaExtractor* e, uint8_t* b, size_t cap) {
    if (e->sig >= fakeCfg().frames || cap < 4) return -1;
    std::memcpy(b, &e->sig, 4); return 4;
}
inline int64_t AMediaExtractor_getSampleTime(AMediaExtractor* e) { return fakeCfg().pts0 + int64_t(e->sig) * fakeCfg().dt; }
inline bool AMediaExtractor_advance(AMediaExtractor* e) { e->sig++; return true; }

inline bool AMediaFormat_getString(AMediaFormat* f, const char* k, const char** o) { auto it = f->s.find(k); if (it == f->s.end()) return false; *o = it->second.c_str(); return true; }
inline bool AMediaFormat_getInt32(AMediaFormat* f, const char* k, int32_t* o) { auto it = f->n.find(k); if (it == f->n.end()) return false; *o = int32_t(it->second); return true; }
inline bool AMediaFormat_getInt64(AMediaFormat* f, const char* k, int64_t* o) { auto it = f->n.find(k); if (it == f->n.end()) return false; *o = it->second; return true; }
inline media_status_t AMediaFormat_delete(AMediaFormat* f) { delete f; return AMEDIA_OK; }

inline AMediaCodec* AMediaCodec_createDecoderByType(const char*) { auto* c = new AMediaCodec(); c->in.resize(1 << 16); return c; }
inline media_status_t AMediaCodec_configure(AMediaCodec*, const AMediaFormat*, ANativeWindow*, AMediaCrypto*, uint32_t) { return AMEDIA_OK; }
inline media_status_t AMediaCodec_start(AMediaCodec*) { return AMEDIA_OK; }
inline media_status_t AMediaCodec_stop(AMediaCodec*) { return AMEDIA_OK; }
inline media_status_t AMediaCodec_delete(AMediaCodec* c) { delete c; return AMEDIA_OK; }
inline ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec*, int64_t) { return 0; }
inline uint8_t* AMediaCodec_getInputBuffer(AMediaCodec* c, size_t, size_t* n) { *n = c->in.size(); return c->in.data(); }
inline media_status_t AMediaCodec_queueInputBuffer(AMediaCodec* c, size_t, off_t, size_t sz, uint64_t, uint32_t fl) {
    if (fl & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) { c->eos = true; return AMEDIA_OK; }
    int idx; std::memcpy(&idx, c->in.data(), 4); (void)sz; c->pend.push_back(idx); return AMEDIA_OK;
}
inline int fakeY(int x, int y, int f) { return 20 + ((x * 3 + y * 2 + f * 17) % 200); }
inline int fakeU(int f) { return 90 + f * 7; }
inline int fakeV(int f) { return 170 - f * 9; }
inline ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec* c, AMediaCodecBufferInfo* info, int64_t) {
    const FakeCfg& g = fakeCfg();
    if (!c->formatoEnviado) { c->formatoEnviado = true; return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED; }
    if (!c->pend.empty()) {
        const int f = c->pend.front(); c->pend.pop_front();
        const int stride = g.codedW, sl = g.codedH;
        c->out.assign(size_t(stride) * sl * 3 / 2, 0);
        for (int y = 0; y < g.codedH; y++) for (int x = 0; x < g.codedW; x++) c->out[size_t(y) * stride + x] = uint8_t(fakeY(x, y, f));
        uint8_t* uv = c->out.data() + size_t(stride) * sl;
        if (g.colorFormat == 19) {
            uint8_t* v = uv + size_t(stride / 2) * (sl / 2);
            for (int y = 0; y < sl / 2; y++) for (int x = 0; x < stride / 2; x++) { uv[size_t(y) * (stride / 2) + x] = uint8_t(fakeU(f)); v[size_t(y) * (stride / 2) + x] = uint8_t(fakeV(f)); }
        } else {
            for (int y = 0; y < sl / 2; y++) for (int x = 0; x < stride / 2; x++) { uv[size_t(y) * stride + x * 2] = uint8_t(fakeU(f)); uv[size_t(y) * stride + x * 2 + 1] = uint8_t(fakeV(f)); }
        }
        info->offset = 0; info->size = int32_t(c->out.size()); info->presentationTimeUs = g.pts0 + int64_t(f) * g.dt; info->flags = 0;
        return 0;
    }
    if (c->eos && !c->eosEnviado) { c->eosEnviado = true; info->offset = 0; info->size = 0; info->presentationTimeUs = 0; info->flags = AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM; return 0; }
    return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
}
inline uint8_t* AMediaCodec_getOutputBuffer(AMediaCodec* c, size_t, size_t* n) { *n = c->out.size(); return c->out.data(); }
inline AMediaFormat* AMediaCodec_getOutputFormat(AMediaCodec*) {
    const FakeCfg& g = fakeCfg();
    auto* f = new AMediaFormat();
    f->n["width"] = g.codedW; f->n["height"] = g.codedH; f->n["stride"] = g.codedW; f->n["slice-height"] = g.codedH;
    f->n["color-format"] = g.colorFormat;
    f->n["crop-left"] = 0; f->n["crop-top"] = 0; f->n["crop-right"] = g.cropW - 1; f->n["crop-bottom"] = g.cropH - 1;
    if (g.entrega709) f->n["color-standard"] = 1;
    return f;
}
inline media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec*, size_t, bool) { return AMEDIA_OK; }
