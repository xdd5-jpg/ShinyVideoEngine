// ShinyCons Generator-levels: interfaz de Geode y lectura de archivos.
// Todo el trabajo pesado esta en engine.hpp; aqui solo se lee el archivo, se lanza el motor en un hilo
// y se muestra el avance. Con -DSC_SIN_GEODE se compila solo la parte de arriba (sirve para probarla sin el juego);
// con -DSC_PROBAR_MP4 ademas se usa una imitacion del API de medios del NDK para probar la logica del decodificador.

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "engine.hpp"

#if (defined(__ANDROID__) && !defined(SC_SIN_GEODE)) || defined(SC_PROBAR_MP4)
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#define SC_MP4_ANDROID 1
#endif

// ------------------------------------------------------------------ trabajo en segundo plano

struct Trabajo {
    // entrada (se llena antes de lanzar el hilo)
    std::filesystem::path ruta;
    std::string colaEnDisco, checkpoint;
    sc::Ajustes aj;
    sc::Opciones op;
    double maxSeg = 0;
    bool soloEstimar = false;

    // estado compartido con la interfaz
    std::mutex mx;
    std::string etapa = "Preparando";
    double frac = 0, eta = -1;
    std::atomic<bool> cancelar{false}, terminado{false}, falla{false};
    std::string error;

    // salida
    std::unique_ptr<sc::Cola> cola;
    sc::InfoFuente inf;
    sc::Resultado res;
    double decodSeg = 0;
};

static std::string minusculas(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

enum class Tipo { Gif, Video, Imagen, Otro };

// el tipo se saca de los primeros bytes y no de la extension: hay apps que guardan como ".gif" un mp4
// (Telegram, Tenor) y archivos sin extension. Si algo falla, err explica el motivo y el tipo no vale
static Tipo tipoDeArchivo(const std::filesystem::path& ruta, std::string& err) {
    errno = 0;
    std::ifstream in(ruta, std::ios::binary);
    if (!in) {
        const int e = errno;
        err = std::string("no se pudo abrir el archivo (") + (e ? std::strerror(e) : "no existe o no hay permiso") + "): " + ruta.string();
        return Tipo::Otro;
    }
    unsigned char b[16] = {};
    in.read(reinterpret_cast<char*>(b), sizeof b);
    const size_t n = size_t(in.gcount());
    if (n == 0) { err = "el archivo esta vacio"; return Tipo::Otro; }
    auto es = [&](size_t i, const char* s) { const size_t l = std::strlen(s); return i + l <= n && std::memcmp(b + i, s, l) == 0; };
    if (es(0, "GIF8")) return Tipo::Gif;
    if (es(4, "ftyp") || es(4, "moov") || es(4, "mdat") || es(4, "wide") || es(4, "free")) return Tipo::Video;   // mp4, mov, m4v, 3gp
    if (n >= 4 && b[0] == 0x1A && b[1] == 0x45 && b[2] == 0xDF && b[3] == 0xA3) return Tipo::Video;           // webm, mkv
    if ((n >= 4 && b[0] == 0x89 && es(1, "PNG")) || (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) || (es(0, "RIFF") && es(8, "WEBP")))
        return Tipo::Imagen;
    return minusculas(ruta.extension().string()) == ".gif" ? Tipo::Gif : Tipo::Otro;   // Otro: se le deja al sistema
}

static const char* kSoloImagen = "es una imagen fija (PNG, JPG o WebP). El mod necesita un GIF animado o un video (mp4, mov, webm, mkv)";

#ifdef SC_MP4_ANDROID
namespace mp4 {

struct Dim { int w = 0, h = 0; double seg = 0; std::string err; };

struct Extractor {
    AMediaExtractor* ex = nullptr;
    AMediaFormat* fmt = nullptr;
    int pista = -1;
    int fd = -1;
    std::string mime;
    ~Extractor() {
        if (fmt) AMediaFormat_delete(fmt);
        if (ex) AMediaExtractor_delete(ex);
        if (fd >= 0) ::close(fd);
    }
    bool abrir(const std::string& ruta, std::string& err) {
        // se abre aqui el archivo: si falla se sabe el motivo exacto, y con un descriptor el sistema no tiene que
        // volver a resolver la ruta (en Android reciente eso es lo que suele fallar). Si lo rechaza, se prueba con la ruta
        errno = 0;
        fd = ::open(ruta.c_str(), O_RDONLY);
        if (fd < 0) {
            const int e = errno;
            err = std::string("no se pudo abrir el archivo (") + (e ? std::strerror(e) : "sin permiso") + "): " + ruta;
            return false;
        }
        struct stat st {};
        const off64_t largo = fstat(fd, &st) == 0 ? off64_t(st.st_size) : 0;
        media_status_t r = AMEDIA_ERROR_UNKNOWN;
        if (largo > 0) {
            ex = AMediaExtractor_new();
            r = ex ? AMediaExtractor_setDataSourceFd(ex, fd, 0, largo) : AMEDIA_ERROR_UNKNOWN;
            if (r != AMEDIA_OK && ex) { AMediaExtractor_delete(ex); ex = nullptr; }
        }
        if (r != AMEDIA_OK) {
            ex = AMediaExtractor_new();
            r = ex ? AMediaExtractor_setDataSource(ex, ruta.c_str()) : AMEDIA_ERROR_UNKNOWN;
        }
        if (r != AMEDIA_OK) {
            err = "el sistema no reconoce ese archivo como video (codigo " + std::to_string(int(r)) + "): " + ruta;
            return false;
        }
        size_t n = AMediaExtractor_getTrackCount(ex);
        for (size_t i = 0; i < n; i++) {
            AMediaFormat* f = AMediaExtractor_getTrackFormat(ex, i);
            const char* m = nullptr;
            if (f && AMediaFormat_getString(f, "mime", &m) && m && std::strncmp(m, "video/", 6) == 0) {
                fmt = f; pista = int(i); mime = m;
                return true;
            }
            if (f) AMediaFormat_delete(f);
        }
        err = "el archivo no tiene pista de video";
        return false;
    }
};

inline Dim sondear(const std::string& ruta) {
    Dim d;
    Extractor e;
    if (!e.abrir(ruta, d.err)) return d;
    int32_t w = 0, h = 0; int64_t us = 0;
    AMediaFormat_getInt32(e.fmt, "width", &w);
    AMediaFormat_getInt32(e.fmt, "height", &h);
    if (AMediaFormat_getInt64(e.fmt, "durationUs", &us)) d.seg = double(us) * 1e-6;
    d.w = w; d.h = h;
    if (w <= 0 || h <= 0) d.err = "no se pudo leer el tamano del video";
    return d;
}

struct Coef { int crv, cgu, cgv, cbu; };

inline unsigned char c8(int v) { return static_cast<unsigned char>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

// convierte un cuadro YUV 4:2:0 (NV12 o I420) a RGBA
inline void aRgba(const unsigned char* b, int w, int h, int stride, int alturaPlano, bool semiPlanar, int xi, int yi, bool full, bool bt709, std::vector<unsigned char>& out) {
    const Coef k = bt709 ? (full ? Coef{403, 48, 120, 475} : Coef{459, 55, 136, 541})
                         : (full ? Coef{359, 88, 183, 454} : Coef{409, 100, 208, 516});
    const unsigned char* Y = b;
    const unsigned char* U = b + size_t(stride) * alturaPlano;
    const unsigned char* V = semiPlanar ? U + 1 : U + size_t(stride / 2) * (alturaPlano / 2);
    const int pasoC = semiPlanar ? 2 : 1, strideC = semiPlanar ? stride : stride / 2;
    out.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) {
        const unsigned char* fy = Y + size_t(y + yi) * stride + xi;
        const int cy = (y + yi) >> 1;
        unsigned char* q = &out[size_t(y) * w * 4];
        for (int x = 0; x < w; x++) {
            const int cx = (x + xi) >> 1;
            const int yy = full ? fy[x] * 256 : (fy[x] - 16) * 298;
            const int u = U[size_t(cy) * strideC + size_t(cx) * pasoC] - 128;
            const int v = V[size_t(cy) * strideC + size_t(cx) * pasoC] - 128;
            q[0] = c8((yy + k.crv * v + 128) >> 8);
            q[1] = c8((yy - k.cgu * u - k.cgv * v + 128) >> 8);
            q[2] = c8((yy + k.cbu * u + 128) >> 8);
            q[3] = 255;
            q += 4;
        }
    }
}

inline bool decodificar(const std::string& ruta, double maxSeg, const sc::SumideroRgba& sink, const std::atomic<bool>& cancelar,
                        const std::function<void(double)>& avance, std::string& err) {
    Extractor e;
    if (!e.abrir(ruta, err)) return false;
    int64_t durUs = 0;
    AMediaFormat_getInt64(e.fmt, "durationUs", &durUs);
    AMediaExtractor_selectTrack(e.ex, size_t(e.pista));
    AMediaCodec* cod = AMediaCodec_createDecoderByType(e.mime.c_str());
    if (!cod) { err = "este telefono no tiene decodificador para " + e.mime; return false; }
    struct Cierre { AMediaCodec* c; ~Cierre() { AMediaCodec_stop(c); AMediaCodec_delete(c); } } cierre{cod};
    if (AMediaCodec_configure(cod, e.fmt, nullptr, nullptr, 0) != AMEDIA_OK || AMediaCodec_start(cod) != AMEDIA_OK) {
        err = "no se pudo iniciar el decodificador de video";
        return false;
    }

    int w = 0, h = 0, stride = 0, alto = 0, color = 0, xi = 0, yi = 0, estandar = 0, rango = 0;
    bool formatoListo = false;
    auto leerFormato = [&]() {
        AMediaFormat* f = AMediaCodec_getOutputFormat(cod);
        if (!f) return;
        int32_t v = 0, l = 0, t = 0, r = 0, b = 0, ww = 0, hh = 0;
        AMediaFormat_getInt32(f, "width", &ww);
        AMediaFormat_getInt32(f, "height", &hh);
        const bool hayCrop = AMediaFormat_getInt32(f, "crop-left", &l) && AMediaFormat_getInt32(f, "crop-top", &t) &&
                             AMediaFormat_getInt32(f, "crop-right", &r) && AMediaFormat_getInt32(f, "crop-bottom", &b);
        w = hayCrop ? r - l + 1 : ww;
        h = hayCrop ? b - t + 1 : hh;
        xi = hayCrop ? l : 0;
        yi = hayCrop ? t : 0;
        stride = AMediaFormat_getInt32(f, "stride", &v) && v > 0 ? v : ww;
        alto = AMediaFormat_getInt32(f, "slice-height", &v) && v >= hh ? v : hh;
        color = AMediaFormat_getInt32(f, "color-format", &v) ? v : 0;
        estandar = AMediaFormat_getInt32(f, "color-standard", &v) ? v : 0;
        rango = AMediaFormat_getInt32(f, "color-range", &v) ? v : 0;
        AMediaFormat_delete(f);
        formatoListo = w > 0 && h > 0;
    };

    std::vector<unsigned char> rgba;
    bool entradaFin = false, salidaFin = false;
    int64_t pts0 = -1, ultimo = -1, delta = 33333;
    int vacias = 0;
    while (!salidaFin) {
        if (cancelar) return true;
        if (!entradaFin) {
            ssize_t i = AMediaCodec_dequeueInputBuffer(cod, 2000);
            if (i >= 0) {
                size_t cap = 0;
                unsigned char* buf = AMediaCodec_getInputBuffer(cod, size_t(i), &cap);
                ssize_t n = buf ? AMediaExtractor_readSampleData(e.ex, buf, cap) : -1;
                if (n < 0) {
                    AMediaCodec_queueInputBuffer(cod, size_t(i), 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                    entradaFin = true;
                } else {
                    AMediaCodec_queueInputBuffer(cod, size_t(i), 0, size_t(n), uint64_t(AMediaExtractor_getSampleTime(e.ex)), 0);
                    AMediaExtractor_advance(e.ex);
                }
            }
        }
        AMediaCodecBufferInfo info;
        ssize_t o = AMediaCodec_dequeueOutputBuffer(cod, &info, 2000);
        if (o >= 0) {
            vacias = 0;
            if (!formatoListo) leerFormato();
            if (info.size > 0 && formatoListo) {
                size_t cap = 0;
                unsigned char* buf = AMediaCodec_getOutputBuffer(cod, size_t(o), &cap);
                const bool semi = color == 21 || color == 0x7F420888;
                if (!buf) { err = "el decodificador no entrego datos"; AMediaCodec_releaseOutputBuffer(cod, size_t(o), false); return false; }
                if (!semi && color != 19) {
                    err = "formato de color de video no soportado (" + std::to_string(color) + "). Convierte el video a GIF con ffmpeg o usa otro codec";
                    AMediaCodec_releaseOutputBuffer(cod, size_t(o), false);
                    return false;
                }
                if (pts0 < 0) pts0 = info.presentationTimeUs;
                const int64_t t = info.presentationTimeUs - pts0;
                if (ultimo >= 0 && t > ultimo) delta = t - ultimo;
                ultimo = t;
                if (maxSeg > 0 && double(t) > maxSeg * 1e6) { AMediaCodec_releaseOutputBuffer(cod, size_t(o), false); return true; }
                const bool bt709 = estandar == 1 || (estandar == 0 && (w >= 1280 || h > 576));
                aRgba(buf + info.offset, w, h, stride, alto, semi, xi, yi, rango == 1, bt709, rgba);
                sink(rgba.data(), w, h, t, delta);
                if (durUs > 0) avance(std::min(1.0, double(t) / double(maxSeg > 0 ? std::min(maxSeg * 1e6, double(durUs)) : double(durUs))));
            }
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) salidaFin = true;
            AMediaCodec_releaseOutputBuffer(cod, size_t(o), false);
        } else if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            leerFormato();
        } else if (o == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
            if (entradaFin && ++vacias > 3000) { err = "el decodificador dejo de responder"; return false; }
        }
    }
    // un mp4 cortado le parece terminado al decodificador: se compara con la duracion que declara la pista
    if (maxSeg <= 0 && durUs > 0 && ultimo >= 0) {
        const double leido = double(ultimo + delta), esperado = double(durUs);
        if (leido < esperado * 0.9 && esperado - leido > 500000.0) {
            char b[160];
            std::snprintf(b, sizeof b, "el video parece cortado o danado: se leyeron %.1f s de %.1f s", leido / 1e6, esperado / 1e6);
            err = b;
            return false;
        }
    }
    return true;
}

}  // namespace mp4
#endif

static void trabajo(Trabajo& t) {
    using sc::u8;
    auto estado = [&](const char* etapa, double frac) {
        std::lock_guard<std::mutex> g(t.mx);
        t.etapa = etapa; t.frac = frac; t.eta = -1;
    };
    auto fallo = [&](const std::string& m) { t.error = m; t.falla = true; };

    estado("Leyendo el archivo", 0);
    std::string errTipo;
    const Tipo tipo = tipoDeArchivo(t.ruta, errTipo);
    if (!errTipo.empty()) return fallo(errTipo);
    if (tipo == Tipo::Imagen) return fallo(kSoloImagen);
    std::vector<u8> bytes;
    int sw = 0, sh = 0;
    double durSeg = 0;
    const bool esGif = tipo == Tipo::Gif;
    if (esGif) {
        std::ifstream in(t.ruta, std::ios::binary);
        if (!in) return fallo("no se pudo abrir el archivo");
        in.seekg(0, std::ios::end);
        const std::streamoff tam = in.tellg();
        in.seekg(0, std::ios::beg);
        if (tam <= 0) return fallo("el archivo esta vacio");
        bytes.resize(size_t(tam));
        in.read(reinterpret_cast<char*>(bytes.data()), tam);
        if (!in || in.gcount() != tam) return fallo("no se pudo leer el archivo completo");
        if (bytes.size() < 13 || std::memcmp(bytes.data(), "GIF8", 4) != 0) return fallo("el archivo no es un GIF valido");
        sw = bytes[6] | (bytes[7] << 8);
        sh = bytes[8] | (bytes[9] << 8);
    } else {
#ifdef SC_MP4_ANDROID
        mp4::Dim d = mp4::sondear(t.ruta.string());
        if (!d.err.empty()) return fallo(d.err);
        sw = d.w; sh = d.h; durSeg = d.seg;
#else
        return fallo("los videos solo se leen en Android. En esta plataforma convierte el video a GIF (ffmpeg -i video.mp4 -vf fps=15 salida.gif)");
#endif
    }
    if (sw <= 0 || sh <= 0) return fallo("tamano de imagen invalido");

    const sc::Param p = sc::paramDe(t.aj, sw, sh);
    t.cola.reset(new sc::Cola());
    const double bytesEst = double(p.gw) * p.gh * 3 * p.fpsTope * (durSeg > 0 ? durSeg : 30.0);
    bool enDisco = bytesEst > 200e6 && !t.colaEnDisco.empty() && t.cola->abrirArchivo(t.colaEnDisco, p.gw, p.gh);
    if (!enDisco) t.cola->abrirMemoria(p.gw, p.gh);

    sc::Entrada en(*t.cola, p.gw, p.gh, p.fpsTope, t.aj.fondo);
    sc::Cronometro reloj;
    long cuadros = 0;
    sc::i64 p0 = 0;
    bool primero = true;
    auto sink = [&](const u8* px, int w, int h, sc::i64 pts, sc::i64 dur) {
        if (t.cancelar) return;
        if (primero) { p0 = pts; primero = false; }
        if (t.maxSeg > 0 && double(pts - p0) > t.maxSeg * 1e6) return;
        en.rgba(px, w, h, pts, dur);
        if (++cuadros % 16 == 0 && durSeg <= 0) {
            std::lock_guard<std::mutex> g(t.mx);
            t.etapa = "Decodificando"; t.frac = 0; t.eta = -1;
        }
    };
    estado("Decodificando", 0);
    std::string err;
    if (esGif) {
        int leidos = 0;
        // un GIF cortado o danado no genera nivel: un video a medias no sirve y no se avisaria en el editor
        const bool completo = sc::decodificarGif(bytes.data(), bytes.size(), sink, err, &leidos);
        if (!completo || !err.empty()) {
            t.cola.reset();
            return fallo(err.empty() ? "GIF danado" : err);
        }
    } else {
#ifdef SC_MP4_ANDROID
        auto avance = [&](double f) { std::lock_guard<std::mutex> g(t.mx); t.etapa = "Decodificando"; t.frac = f; t.eta = -1; };
        if (!mp4::decodificar(t.ruta.string(), t.maxSeg, sink, t.cancelar, avance, err)) return fallo(err);
#endif
    }
    t.decodSeg = reloj.seg();
    if (t.cancelar) { t.res.cancelado = true; return; }
    t.inf = en.cerrar();
    if (t.cola->n() == 0) return fallo("no se obtuvo ningun cuadro del archivo");

    t.op.progreso = [&t](const char* etapa, double frac, double eta) {
        {
            std::lock_guard<std::mutex> g(t.mx);
            t.etapa = etapa; t.frac = frac; t.eta = eta;
        }
        return !t.cancelar.load();
    };
    t.op.checkpoint = t.soloEstimar ? std::string() : t.checkpoint;
    t.op.soloEstimar = t.soloEstimar;
    t.op.lim.maxObjetos = t.aj.presupuesto;
    sc::Motor motor(*t.cola, t.inf, t.aj, t.op);
    t.res = motor.correr();
    if (enDisco) {
        // el archivo de cuadros no se conserva: la vista previa solo existe cuando la cola cabia en memoria
        std::error_code ec;
        t.cola.reset();
        std::filesystem::remove(t.colaEnDisco, ec);
    }
}

static void correr(std::shared_ptr<Trabajo> t) {
    try { trabajo(*t); }
    catch (const std::exception& e) { t->error = e.what(); t->falla = true; }
    catch (...) { t->error = "error inesperado"; t->falla = true; }
    t->terminado = true;
}

// Insercion por tandas separada del editor para poder probarla. "crea" recibe el texto de una tanda y devuelve
// cuantos objetos creo realmente el editor; si faltan, la insercion se da por fallida y quien llama deshace lo creado.
struct Insercion {
    const std::string* nivel = nullptr;
    size_t pos = 0;
    long esperados = 0;      // objetos que trae el nivel
    long pedidos = 0;        // objetos enviados hasta ahora
    long creados = 0;        // objetos que el editor confirmo
    int tandas = 0, porTanda = 1500;
    bool fin = false;
    std::string error, aviso;

    // entradas separadas por ';' (una de cola sin ';' tambien cuenta)
    static long contar(const std::string& s, size_t desde = 0, size_t hasta = std::string::npos) {
        hasta = std::min(hasta, s.size());
        long c = 0;
        bool resto = false;
        for (size_t i = desde; i < hasta; i++) {
            if (s[i] == ';') { c++; resto = false; }
            else if (!std::isspace(static_cast<unsigned char>(s[i]))) resto = true;
        }
        return c + (resto ? 1 : 0);
    }

    bool iniciar(const std::string& n, long declarados) {
        nivel = &n; pos = 0; pedidos = creados = 0; tandas = 0; fin = false; error.clear(); aviso.clear();
        esperados = contar(n);
        if (n.empty() || esperados <= 0) { error = "el nivel generado esta vacio"; return false; }
        if (esperados != declarados) {
            error = "el nivel trae " + std::to_string(esperados) + " objetos y el motor declaro " + std::to_string(declarados) + "; no se inserta nada";
            return false;
        }
        return true;
    }

    // inserta una tanda. false = fallo (error dice cual). al terminar bien queda fin = true
    bool paso(const std::function<long(const std::string&)>& crea) {
        if (fin) return true;
        const std::string& n = *nivel;
        size_t f = pos;
        long cuenta = 0;
        while (f < n.size() && cuenta < porTanda) {
            const size_t e = n.find(';', f);
            if (e == std::string::npos) { if (contar(n, f) > 0) cuenta++; f = n.size(); break; }
            f = e + 1; cuenta++;
        }
        const long recibidos = crea(n.substr(pos, f - pos));
        tandas++;
        pedidos += cuenta; creados += recibidos;
        if (recibidos < cuenta) {
            error = "tanda " + std::to_string(tandas) + ": se pedian " + std::to_string(cuenta) + " objetos y el editor creo " + std::to_string(recibidos) + " (faltan " + std::to_string(cuenta - recibidos) + ")";
            return false;
        }
        if (recibidos > cuenta) aviso = "el editor creo " + std::to_string(recibidos - cuenta) + " objetos mas de los pedidos en la tanda " + std::to_string(tandas);
        pos = f;
        if (pos >= n.size()) {
            if (creados < esperados) { error = "al terminar faltan " + std::to_string(esperados - creados) + " objetos"; return false; }
            fin = true;
        }
        return true;
    }
};

#ifndef SC_SIN_GEODE

#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>

using namespace geode::prelude;

namespace {

std::string tiempoTxt(double s) {
    if (s < 0) return "--";
    int t = int(s + 0.5);
    char b[32];
    if (t >= 3600) std::snprintf(b, sizeof b, "%dh %02dm", t / 3600, (t / 60) % 60);
    else if (t >= 60) std::snprintf(b, sizeof b, "%dm %02ds", t / 60, t % 60);
    else std::snprintf(b, sizeof b, "%ds", t);
    return b;
}

const char* veredicto(double ssim) {
    if (ssim >= 0.92) return "buena";
    if (ssim >= 0.80) return "aceptable";
    if (ssim >= 0.60) return "baja";
    return "muy baja, no se recomienda";
}

std::string resumen(const sc::Resultado& r, long limite, double tramo) {
    char b[400];
    std::string s;
    if (!r.ok) return r.error.empty() ? "no se pudo generar el nivel" : r.error;
    const double fpsEf = r.duracionSeg > 0 ? double(r.cuadrosUsados) / r.duracionSeg : 0;
    std::snprintf(b, sizeof b, "Duracion: %.1f s%s    fps usados: %.0f    rejilla %dx%d\n", r.duracionSeg, tramo > 0 ? " (tramo de prueba)" : " (video completo)", fpsEf, r.p.gw, r.p.gh); s += b;
    std::snprintf(b, sizeof b, "Objetos: %ld + %ld triggers (limite %ld)\n", r.objetos, r.disparadores, limite); s += b;
    std::snprintf(b, sizeof b, "Visibles a la vez: pico %ld, medio %.0f\n", r.bench.visiblesPico, r.bench.visiblesMedio); s += b;
    std::snprintf(b, sizeof b, "SSIM %.3f, dE95 %.3f, PSNR %.1f dB, fluidez %.2f\n", r.met.ssim, r.met.dEp95, r.met.psnr, r.met.fluidez); s += b;
    std::snprintf(b, sizeof b, "Calidad: %s\n", veredicto(r.met.ssim)); s += b;
    if (r.reanudados > 0) { std::snprintf(b, sizeof b, "Progreso guardado: se retomaron %d trozos\n", r.reanudados); s += b; }
    if (r.bench.visiblesPico > 30000) s += "Ojo: muchos objetos a la vez en pantalla; en un telefono modesto puede ir lento\n";
    if (!r.defectos.empty()) {
        s += "Pendiente:";
        int n = 0;
        for (auto& d : r.defectos) { if (n++ >= 3) break; s += " " + d.nombre + ";"; }
        s += "\n";
    }
    int n = 0;
    for (auto& d : r.decisiones) {
        if (d.quien != "presupuesto" || d.texto.rfind("paso", 0) == 0) continue;
        if (n++ >= 3) break;
        s += "- " + d.texto + "\n";
    }
    std::snprintf(b, sizeof b, "Proceso: %.1f s, RAM pico %ld MB", r.bench.totalSeg, r.bench.picoRamKb / 1024); s += b;
    return s;
}

CCSprite* spriteDeRgb(const std::vector<unsigned char>& rgb, int w, int h, float anchoFinal) {
    if (w <= 0 || h <= 0 || rgb.size() < size_t(w) * h * 3) return nullptr;
    std::vector<unsigned char> rgba(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; i++) {
        rgba[i * 4] = rgb[i * 3]; rgba[i * 4 + 1] = rgb[i * 3 + 1]; rgba[i * 4 + 2] = rgb[i * 3 + 2]; rgba[i * 4 + 3] = 255;
    }
    auto* tex = new CCTexture2D();
    if (!tex->initWithData(rgba.data(), kCCTexture2DPixelFormat_RGBA8888, w, h, CCSize(float(w), float(h)))) { tex->release(); return nullptr; }
    tex->setAliasTexParameters();
    auto* spr = CCSprite::createWithTexture(tex);
    tex->release();
    if (spr) spr->setScale(anchoFinal / float(w));
    return spr;
}

ButtonSprite* boton(const char* texto, float escala = 0.55f) {
    auto* s = ButtonSprite::create(texto);
    s->setScale(escala);
    return s;
}

// desde Geode 6 las rutas del SDK son asp::fs::Path; el resto del mod usa std::filesystem
std::filesystem::path carpetaDatos() {
    return std::filesystem::path(Mod::get()->getSaveDir().string());
}

}  // namespace

// compara el video original con lo que muestra el nivel generado, en el instante elegido
class VistaPopup : public Popup {
protected:
    std::shared_ptr<Trabajo> trab_;
    std::unique_ptr<sc::Reproductor> rep_;
    sc::Disposicion disp_;
    double t_ = 0, ultimaX_ = -1;
    CCNode* cuadro_ = nullptr;
    CCLabelBMFont* etiqueta_ = nullptr;

    bool init(std::shared_ptr<Trabajo> t) {
        if (!Popup::init(400.f, 230.f)) return false;
        trab_ = std::move(t);
        this->setTitle("Original y resultado");
        const char* nombres[] = {"-5 s", "-1 s", "+1 s", "+5 s"};
        const int pasos[] = {-50, -10, 10, 50};
        for (int i = 0; i < 4; i++) {
            auto* b = CCMenuItemSpriteExtra::create(boton(nombres[i], 0.5f), this, menu_selector(VistaPopup::alMover));
            b->setTag(pasos[i]);
            m_buttonMenu->addChildAtPosition(b, Anchor::Center, {-90.f + 60.f * float(i), -85.f});
        }
        etiqueta_ = CCLabelBMFont::create("", "chatFont.fnt");
        etiqueta_->setScale(0.7f);
        m_mainLayer->addChildAtPosition(etiqueta_, Anchor::Center, {0.f, -58.f});
        refrescar();
        return true;
    }

    void alMover(CCObject* o) {
        t_ = std::max(0.0, t_ + double(static_cast<CCNode*>(o)->getTag()) / 10.0);
        refrescar();
    }

    void refrescar() {
        auto& r = trab_->res;
        if (cuadro_) { cuadro_->removeFromParent(); cuadro_ = nullptr; }
        t_ = std::min(t_, r.duracionSeg);
        const sc::i64 us = sc::i64(t_ * 1e6);
        std::vector<unsigned char> orig, nivel;
        int ow = 0, oh = 0;
        if (trab_->cola && trab_->cola->n() > 0) {
            auto& c = *trab_->cola;
            int k = int(std::upper_bound(c.pts.begin(), c.pts.end(), us) - c.pts.begin()) - 1;
            k = std::max(0, k);
            orig.resize(c.bytesCuadro());
            c.leer(k, orig.data());
            ow = c.W; oh = c.H;
        }
        const double x = disp_.xDe(us);
        if (!rep_ || x < ultimaX_) rep_.reset(new sc::Reproductor(r.objs, disp_, r.p.gw, r.p.gh, r.p.celda));
        rep_->avanzarA(x);
        ultimaX_ = x;
        rep_->dibujar(nivel);
        cuadro_ = CCNode::create();
        if (auto* a = spriteDeRgb(orig, ow, oh, 170.f)) { a->setPosition({-95.f, 10.f}); cuadro_->addChild(a); }
        if (auto* b = spriteDeRgb(nivel, r.p.gw, r.p.gh, 170.f)) { b->setPosition({95.f, 10.f}); cuadro_->addChild(b); }
        m_mainLayer->addChildAtPosition(cuadro_, Anchor::Center, {0.f, 15.f});
        char buf[96];
        std::snprintf(buf, sizeof buf, "t = %.1f s de %.1f s    izquierda: original    derecha: nivel", t_, r.duracionSeg);
        etiqueta_->setString(buf);
    }

public:
    static VistaPopup* create(std::shared_ptr<Trabajo> t) {
        auto* p = new VistaPopup();
        if (p->init(std::move(t))) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

class ShinyPopup : public Popup {
protected:
    enum class Fase { Inicio, Trabajando, Listo, Insertando };

    LevelEditorLayer* lel_ = nullptr;
    std::shared_ptr<Trabajo> trab_;
    Fase fase_ = Fase::Inicio;
    std::filesystem::path ruta_;
    bool soloEstimar_ = false;

    // opciones elegidas
    int perfil_ = 1, fpsI_ = 0, ladoI_ = 0, limI_ = 2, colI_ = 0, durI_ = 0;
    bool max_ = false;
    static constexpr int kFps[] = {0, 12, 24, 30, 48, 60, 120};
    static constexpr int kLado[] = {0, 64, 96, 128, 192, 256, 320};
    static constexpr int kCol[] = {0, 32, 64, 96, 128, 192, 256};
    static constexpr double kDur[] = {0, 5, 15, 30, 60};
    static constexpr long kLim[] = {20000, 40000, 80000, 150000, 300000, 600000, 1000000};

    CCLabelBMFont* archivo_ = nullptr;
    CCLabelBMFont* estado_ = nullptr;
    CCLabelBMFont* texto_ = nullptr;
    CCLayerColor* fondoBarra_ = nullptr;
    CCLayerColor* barra_ = nullptr;
    ButtonSprite *sPerfil_ = nullptr, *sMax_ = nullptr, *sFps_ = nullptr, *sLado_ = nullptr, *sLim_ = nullptr, *sDur_ = nullptr, *sCol_ = nullptr;
    CCMenuItemSpriteExtra *bElegir_ = nullptr, *bPerfil_ = nullptr, *bMax_ = nullptr, *bFps_ = nullptr, *bLado_ = nullptr, *bLim_ = nullptr, *bDur_ = nullptr, *bCol_ = nullptr;
    CCMenuItemSpriteExtra *bEstimar_ = nullptr, *bGenerar_ = nullptr, *bCancelar_ = nullptr, *bInsertar_ = nullptr, *bVista_ = nullptr, *bReporte_ = nullptr, *bNuevo_ = nullptr;

    // insercion en el editor
    Insercion ins_;
    std::vector<Ref<GameObject>> creados_;
    bool cancelaIns_ = false;

    CCMenuItemSpriteExtra* item(ButtonSprite* s, SEL_MenuHandler h, CCPoint pos) {
        auto* b = CCMenuItemSpriteExtra::create(s, this, h);
        m_buttonMenu->addChildAtPosition(b, Anchor::Center, pos);
        return b;
    }

    // las posiciones son desplazamientos desde el centro del popup
    bool init(LevelEditorLayer* lel) {
        if (!Popup::init(440.f, 296.f)) return false;
        lel_ = lel;
        this->setTitle("ShinyCons Generator-levels");
        cargarPreferencias();

        // los textos de muestra fijan el ancho inicial; refrescarOpciones los reemplaza
        sPerfil_ = boton("Perfil: Media", 0.42f); sMax_ = boton("MAX: no", 0.42f); sCol_ = boton("Colores: auto", 0.42f);
        sLado_ = boton("Res: auto", 0.42f); sFps_ = boton("FPS: del video", 0.42f); sLim_ = boton("Limite: 1000000", 0.42f);
        sDur_ = boton("Todo el video", 0.42f);
        bElegir_ = item(boton("Elegir archivo", 0.45f), menu_selector(ShinyPopup::alElegir), {-145.f, 100.f});
        bPerfil_ = item(sPerfil_, menu_selector(ShinyPopup::alPerfil), {-145.f, 68.f});
        bMax_ = item(sMax_, menu_selector(ShinyPopup::alMax), {0.f, 68.f});
        bCol_ = item(sCol_, menu_selector(ShinyPopup::alCol), {145.f, 68.f});
        bLado_ = item(sLado_, menu_selector(ShinyPopup::alLado), {-145.f, 40.f});
        bFps_ = item(sFps_, menu_selector(ShinyPopup::alFps), {0.f, 40.f});
        bLim_ = item(sLim_, menu_selector(ShinyPopup::alLim), {145.f, 40.f});
        bDur_ = item(sDur_, menu_selector(ShinyPopup::alDur), {-145.f, 12.f});
        bEstimar_ = item(boton("Estimar"), menu_selector(ShinyPopup::alEstimar), {0.f, 12.f});
        bGenerar_ = item(boton("Generar"), menu_selector(ShinyPopup::alGenerar), {145.f, 12.f});
        bCancelar_ = item(boton("Cancelar"), menu_selector(ShinyPopup::alCancelar), {0.f, 12.f});
        bInsertar_ = item(boton("Insertar", 0.45f), menu_selector(ShinyPopup::alInsertar), {-165.f, -118.f});
        bVista_ = item(boton("Vista previa", 0.45f), menu_selector(ShinyPopup::alVista), {-45.f, -118.f});
        bReporte_ = item(boton("Reporte", 0.45f), menu_selector(ShinyPopup::alReporte), {55.f, -118.f});
        bNuevo_ = item(boton("Otro video", 0.45f), menu_selector(ShinyPopup::alNuevo), {150.f, -118.f});

        archivo_ = CCLabelBMFont::create("sin archivo", "chatFont.fnt");
        archivo_->setScale(0.7f);
        archivo_->setAnchorPoint({0.f, 0.5f});
        m_mainLayer->addChildAtPosition(archivo_, Anchor::Center, {-65.f, 100.f});

        estado_ = CCLabelBMFont::create("", "chatFont.fnt");
        estado_->setScale(0.7f);
        m_mainLayer->addChildAtPosition(estado_, Anchor::Center, {0.f, -14.f});
        fondoBarra_ = CCLayerColor::create({40, 40, 40, 255}, 300.f, 7.f);
        m_mainLayer->addChildAtPosition(fondoBarra_, Anchor::Center, {-150.f, -34.f});
        barra_ = CCLayerColor::create({90, 200, 130, 255}, 1.f, 7.f);
        m_mainLayer->addChildAtPosition(barra_, Anchor::Center, {-150.f, -34.f});

        texto_ = CCLabelBMFont::create("", "chatFont.fnt");
        texto_->setScale(0.6f);
        texto_->setAnchorPoint({0.5f, 1.f});
        texto_->setWidth(400.f);
        texto_->setAlignment(kCCTextAlignmentCenter);
        m_mainLayer->addChildAtPosition(texto_, Anchor::Center, {0.f, -42.f});

        refrescarOpciones();
        ponerFase(Fase::Inicio);
        if (!ruta_.empty()) {
            archivo_->setString(ruta_.filename().string().c_str());
            archivo_->limitLabelWidth(190.f, 0.7f, 0.2f);
        }
        std::error_code ec;
        if (std::filesystem::exists(carpetaDatos() / "checkpoint.sck", ec))
            texto_->setString("Hay progreso guardado de un trabajo anterior. Si eliges el mismo archivo con los mismos ajustes, Generar lo retoma.");
        this->schedule(schedule_selector(ShinyPopup::sondear), 0.1f);
        return true;
    }

    // el tramo de prueba no se recuerda a proposito: cada vez se empieza con el video completo
    void cargarPreferencias() {
        auto* m = Mod::get();
        auto ind = [&](const char* k, int def, int n) { return std::clamp(m->getSavedValue<int>(k, def), 0, n - 1); };
        perfil_ = ind("perfil", 1, 4);
        max_ = m->getSavedValue<bool>("max", false);
        colI_ = ind("colores", 0, 7);
        ladoI_ = ind("resolucion", 0, 7);
        fpsI_ = ind("fps", 0, 7);
        const long l = long(m->getSettingValue<int64_t>("limite-objetos"));
        int porAjuste = 2;
        for (int i = 0; i < 7; i++) if (kLim[i] <= l) porAjuste = i;
        limI_ = ind("limite", porAjuste, 7);
        const std::string u = m->getSavedValue<std::string>("ultimo-archivo", "");
        std::error_code ec;
        if (!u.empty() && std::filesystem::exists(u, ec)) ruta_ = u;
    }

    void guardarPreferencias() {
        auto* m = Mod::get();
        m->setSavedValue<int>("perfil", perfil_);
        m->setSavedValue<bool>("max", max_);
        m->setSavedValue<int>("colores", colI_);
        m->setSavedValue<int>("resolucion", ladoI_);
        m->setSavedValue<int>("fps", fpsI_);
        m->setSavedValue<int>("limite", limI_);
        m->setSavedValue<std::string>("ultimo-archivo", ruta_.string());
    }

    ~ShinyPopup() override {
        // el hilo trabaja con su propia copia del estado y termina solo al ver la bandera
        if (trab_) trab_->cancelar = true;
    }

    void refrescarOpciones() {
        static const char* perfiles[] = {"Baja", "Media", "Alta", "Ultra"};
        char b[48];
        if (max_) std::snprintf(b, sizeof b, "Perfil: MAX"); else std::snprintf(b, sizeof b, "Perfil: %s", perfiles[perfil_]);
        sPerfil_->setString(b);
        sMax_->setString(max_ ? "MAX: si" : "MAX: no");
        if (kCol[colI_] == 0) std::snprintf(b, sizeof b, "Colores: auto"); else std::snprintf(b, sizeof b, "Colores: %d", kCol[colI_]);
        sCol_->setString(b);
        if (kLado[ladoI_] == 0) std::snprintf(b, sizeof b, "Res: auto"); else std::snprintf(b, sizeof b, "Res: %d", kLado[ladoI_]);
        sLado_->setString(b);
        if (kFps[fpsI_] == 0) std::snprintf(b, sizeof b, "FPS: auto"); else if (kFps[fpsI_] >= 120) std::snprintf(b, sizeof b, "FPS: del video"); else std::snprintf(b, sizeof b, "FPS: hasta %d", kFps[fpsI_]);
        sFps_->setString(b);
        std::snprintf(b, sizeof b, "Limite: %ld", kLim[limI_]); sLim_->setString(b);
        if (kDur[durI_] == 0) std::snprintf(b, sizeof b, "Todo el video"); else std::snprintf(b, sizeof b, "Prueba: %.0f s", kDur[durI_]);
        sDur_->setString(b);
    }

    void mostrar(std::initializer_list<CCMenuItemSpriteExtra*> bs, bool v) {
        for (auto* b : bs) { b->setVisible(v); b->setEnabled(v); }
    }

    void ponerFase(Fase f) {
        fase_ = f;
        const bool inicio = f == Fase::Inicio, trabajando = f == Fase::Trabajando || f == Fase::Insertando, listo = f == Fase::Listo;
        mostrar({bElegir_, bPerfil_, bMax_, bCol_, bFps_, bLado_, bLim_, bDur_, bEstimar_, bGenerar_}, inicio);
        mostrar({bCancelar_}, trabajando);
        mostrar({bInsertar_, bVista_, bReporte_, bNuevo_}, listo);
        // el resumen largo se acomoda arriba cuando las opciones estan ocultas
        const float cy = m_mainLayer->getContentSize().height / 2;
        texto_->setPositionY(cy + (listo ? 84.f : -42.f));
        estado_->setPositionY(cy + (listo ? -92.f : -14.f));
        fondoBarra_->setVisible(!listo);
        barra_->setVisible(!listo);
        archivo_->setVisible(inicio || listo);
        if (!trabajando && inicio) barra_->changeWidth(1.f);
    }

    void alNuevo(CCObject*) {
        texto_->setString("");
        poner("", 0);
        ponerFase(Fase::Inicio);
    }

    void alPerfil(CCObject*) { if (max_) return; perfil_ = (perfil_ + 1) % 4; refrescarOpciones(); }   // con MAX el perfil no cuenta
    void alMax(CCObject*) { max_ = !max_; refrescarOpciones(); }
    void alCol(CCObject*) { colI_ = (colI_ + 1) % 7; refrescarOpciones(); }
    void alFps(CCObject*) { fpsI_ = (fpsI_ + 1) % 7; refrescarOpciones(); }
    void alLado(CCObject*) { ladoI_ = (ladoI_ + 1) % 7; refrescarOpciones(); }
    void alLim(CCObject*) { limI_ = (limI_ + 1) % 7; refrescarOpciones(); }
    void alDur(CCObject*) { durI_ = (durI_ + 1) % 5; refrescarOpciones(); }

    void alElegir(CCObject*) {
        file::FilePickOptions opciones;
        opciones.filters.push_back({"Video o GIF", {"*.gif", "*.mp4", "*.m4v", "*.mov", "*.webm", "*.mkv"}});
        async::spawn(
            file::pick(file::PickMode::OpenFile, opciones),
            [ref = WeakRef<ShinyPopup>(this)](file::PickResult r) {
                auto self = ref.lock();
                if (!self) return;
                if (!r.isOk()) { FLAlertLayer::create("Archivo", "No se pudo abrir el selector de archivos", "OK")->show(); return; }
                auto v = r.unwrap();
                if (!v) return;
                // se mira el archivo ahora, no al darle a Generar: asi el aviso sale en cuanto se elige
                const std::filesystem::path elegida(v->string());
                std::string motivo;
                const Tipo tipo = tipoDeArchivo(elegida, motivo);
                if (motivo.empty() && tipo == Tipo::Imagen) motivo = kSoloImagen;
                if (!motivo.empty()) { FLAlertLayer::create("Archivo", motivo, "OK")->show(); return; }
                self->ruta_ = elegida;
                self->archivo_->setString(self->ruta_.filename().string().c_str());
                self->archivo_->limitLabelWidth(190.f, 0.7f, 0.2f);
            });
    }

    void lanzar(bool soloEstimar) {
        if (ruta_.empty()) { FLAlertLayer::create("Falta el archivo", "Elige primero un GIF o un video.", "OK")->show(); return; }
        auto t = std::make_shared<Trabajo>();
        t->ruta = ruta_;
        t->soloEstimar = soloEstimar;
        soloEstimar_ = soloEstimar;
        guardarPreferencias();
        t->aj.perfil = sc::Perfil(perfil_);
        t->aj.max = max_;
        t->aj.fps = kFps[fpsI_];
        t->aj.colores = kCol[colI_];
        t->aj.ladoLargo = kLado[ladoI_];
        t->aj.presupuesto = kLim[limI_];
        t->maxSeg = kDur[durI_];
        const auto dir = carpetaDatos();
        t->checkpoint = (dir / "checkpoint.sck").string();
        t->colaEnDisco = (dir / "cola.tmp").string();
        trab_ = t;
        texto_->setString("");
        ponerFase(Fase::Trabajando);
        std::thread(correr, t).detach();
    }

    void alEstimar(CCObject*) { lanzar(true); }
    void alGenerar(CCObject*) { lanzar(false); }

    void alCancelar(CCObject*) {
        if (fase_ == Fase::Insertando) { cancelaIns_ = true; return; }
        if (trab_) trab_->cancelar = true;
        estado_->setString("Cancelando...");
    }

    void poner(const char* e, double f) {
        estado_->setString(e);
        barra_->changeWidth(std::max(1.f, 300.f * float(std::clamp(f, 0.0, 1.0))));
    }

    void sondear(float) {
        if (fase_ == Fase::Trabajando && trab_) {
            std::string etapa; double f, eta;
            {
                std::lock_guard<std::mutex> g(trab_->mx);
                etapa = trab_->etapa; f = trab_->frac; eta = trab_->eta;
            }
            if (!trab_->terminado) {
                char b[160];
                std::snprintf(b, sizeof b, "%s  %.0f%%  falta %s", etapa.c_str(), f * 100.0, tiempoTxt(eta).c_str());
                poner(b, f);
                return;
            }
            terminarTrabajo();
        }
    }

    void terminarTrabajo() {
        auto& t = *trab_;
        char b[200];
        if (t.falla) { poner("No se pudo", 0); texto_->setString(t.error.c_str()); ponerFase(Fase::Inicio); return; }
        if (t.res.cancelado || t.cancelar) { poner("Cancelado", 0); ponerFase(Fase::Inicio); return; }
        if (soloEstimar_) {
            const long lim = t.aj.presupuesto;
            if (!t.res.ok) std::snprintf(b, sizeof b, "%s", t.res.error.c_str());
            else std::snprintf(b, sizeof b, "Estimado: %ld objetos para un limite de %ld (%.1f s de video, rejilla %dx%d)", t.res.estimado, lim, t.res.duracionSeg, t.res.p.gw, t.res.p.gh);
            poner("Estimacion lista", 1);
            texto_->setString(b);
            ponerFase(Fase::Inicio);
            return;
        }
        if (!t.res.ok) { poner("No se pudo generar", 0); texto_->setString(resumen(t.res, t.aj.presupuesto, t.maxSeg).c_str()); ponerFase(Fase::Inicio); return; }
        poner("Listo", 1);
        texto_->setString(resumen(t.res, t.aj.presupuesto, t.maxSeg).c_str());
        ponerFase(Fase::Listo);
    }

    void alVista(CCObject*) {
        if (!trab_ || !trab_->res.ok) return;
        if (!trab_->cola) {
            FLAlertLayer::create("Vista previa", "La vista previa no esta disponible para videos largos (la cola de cuadros se borra al terminar para no ocupar espacio).", "OK")->show();
            return;
        }
        if (auto* p = VistaPopup::create(trab_)) p->show();
    }

    void alReporte(CCObject*) {
        if (!trab_) return;
        const auto ruta = carpetaDatos() / "reporte.json";
        std::ofstream out(ruta, std::ios::binary);
        out << sc::aJson(trab_->res);
        out.close();
        FLAlertLayer::create("Reporte", ("Guardado en:\n" + ruta.string()).c_str(), "OK")->show();
    }

    void alInsertar(CCObject*) {
        if (!trab_ || !trab_->res.ok || !lel_) return;
        const long n = trab_->res.objetos + trab_->res.disparadores;
        createQuickPopup("Insertar en el editor",
                         "Se van a agregar " + std::to_string(n) + " objetos al nivel que tienes abierto. Guarda una copia antes: puedes cancelar mientras se insertan, pero no hay deshacer despues.",
                         "Cancelar", "Insertar",
                         [this](FLAlertLayer*, bool aceptar) { if (aceptar) empezarInsertar(); });
    }

    void empezarInsertar() {
        cancelaIns_ = false;
        creados_.clear();
        if (!ins_.iniciar(trab_->res.nivel, trab_->res.objetos + trab_->res.disparadores)) {
            poner(("No se inserto nada: " + ins_.error).c_str(), 0);
            ponerFase(Fase::Listo);
            FLAlertLayer::create("Insercion cancelada", ins_.error.c_str(), "OK")->show();
            return;
        }
        ponerFase(Fase::Insertando);
        this->schedule(schedule_selector(ShinyPopup::pasoInsertar), 0.f);
    }

    // deshace lo ya creado en el editor
    void quitarCreados() {
        for (auto& o : creados_) lel_->removeObject(o, true);
        creados_.clear();
    }

    // se inserta por tandas para no congelar el juego con un solo createObjectsFromString enorme.
    // Cada tanda se comprueba contra lo que devuelve el editor: si falta algo se detiene y se deshace todo
    void pasoInsertar(float) {
        if (cancelaIns_) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            quitarCreados();
            poner("Insercion cancelada, se quitaron los objetos agregados", 0);
            ponerFase(Fase::Listo);
            return;
        }
        const bool bien = ins_.paso([this](const std::string& texto) -> long {
            auto* arr = lel_->createObjectsFromString(texto, true, true);
            if (!arr) return 0;
            long c = 0;
            for (auto* o : CCArrayExt<GameObject*>(arr)) {
                if (!o) continue;
                creados_.push_back(o);
                c++;
            }
            return c;
        });
        if (!bien) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            const std::string motivo = ins_.error;
            const long quitados = long(creados_.size());
            quitarCreados();
            poner(("La insercion fallo: " + motivo).c_str(), 0);
            ponerFase(Fase::Listo);
            FLAlertLayer::create("La insercion no se completo",
                                 (motivo + "\n\nSe quitaron los " + std::to_string(quitados) + " objetos que si se habian creado para no dejar el nivel a medias. Guarda una copia, baja el limite de objetos e intenta de nuevo.").c_str(),
                                 "OK")->show();
            return;
        }
        if (ins_.fin) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            const long total = ins_.creados;
            creados_.clear();
            poner(("Insertado: " + std::to_string(total) + " de " + std::to_string(ins_.esperados) + " objetos").c_str(), 1);
            ponerFase(Fase::Listo);
            Notification::create("Nivel insertado (" + std::to_string(total) + " objetos)", NotificationIcon::Success)->show();
            return;
        }
        char b[96];
        std::snprintf(b, sizeof b, "Insertando %ld / %ld objetos", ins_.creados, ins_.esperados);
        poner(b, ins_.esperados > 0 ? double(ins_.creados) / double(ins_.esperados) : 1.0);
    }

public:
    static ShinyPopup* create(LevelEditorLayer* lel) {
        auto* p = new ShinyPopup();
        if (p->init(lel)) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

// boton dentro del editor, sin pasar por el menu de pausa; la esquina se cambia en los ajustes del mod
class $modify(ShinyEditor, EditorUI) {
    bool init(LevelEditorLayer* lel) {
        if (!EditorUI::init(lel)) return false;
        const auto lugar = Mod::get()->getSettingValue<std::string>("boton-editor");
        if (lugar == "oculto") return true;
        auto* btn = CCMenuItemSpriteExtra::create(boton("ShinyCons", 0.4f), this, menu_selector(ShinyEditor::alPulsar));
        btn->setID("shinycons-boton"_spr);
        auto* menu = CCMenu::create();
        menu->setID("shinycons-menu"_spr);
        menu->addChild(btn);
        const auto ws = CCDirector::get()->getWinSize();
        // "izquierda" usa la misma zona que el boton del importador de Paimbnails (columna izquierda, bajo la barra superior),
        // pero mas abajo para no taparlo si estan los dos mods
        const bool derecha = lugar.find("derecha") != std::string::npos;
        const bool arriba = lugar.rfind("arriba", 0) == 0;
        if (lugar == "izquierda") menu->setPosition({56.f, ws.height - 176.f});
        else menu->setPosition({derecha ? ws.width - 56.f : 56.f, arriba ? ws.height - 74.f : 118.f});
        this->addChild(menu, 100);
        return true;
    }

    void alPulsar(CCObject*) {
        if (auto* p = ShinyPopup::create(m_editorLayer)) p->show();
    }
};

class $modify(ShinyPausa, EditorPauseLayer) {
    bool init(LevelEditorLayer* lel) {
        if (!EditorPauseLayer::init(lel)) return false;
        auto* menu = CCMenu::create();
        auto* btn = CCMenuItemSpriteExtra::create(boton("ShinyCons", 0.45f), this, menu_selector(ShinyPausa::alPulsar));
        menu->addChild(btn);
        const auto ws = CCDirector::get()->getWinSize();
        menu->setPosition({ws.width - 52.f, 24.f});
        this->addChild(menu);
        return true;
    }

    void alPulsar(CCObject*) {
        if (auto* p = ShinyPopup::create(m_editorLayer)) p->show();
    }
};

#endif  // SC_SIN_GEODE
