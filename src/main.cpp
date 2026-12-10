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
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <new>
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

// memoria del proceso segun /proc/self/status. La huella es lo que cuenta el sistema contra el juego cuando aprieta la memoria:
// la del heap (anonima) mas lo que ya paso a swap comprimido. Si no hay RssAnon se usa la residente
struct MemProceso {
    long rssKb = 0, anonKb = 0, swapKb = 0;
    long huellaKb() const { return (anonKb > 0 ? anonKb : rssKb) + swapKb; }
};

static MemProceso analizarEstado(const std::string& t) {
    MemProceso m;
    for (size_t i = 0; i < t.size();) {
        const char* l = t.c_str() + i;
        if (!std::strncmp(l, "VmRSS:", 6)) m.rssKb = std::atol(l + 6);
        else if (!std::strncmp(l, "RssAnon:", 8)) m.anonKb = std::atol(l + 8);
        else if (!std::strncmp(l, "VmSwap:", 7)) m.swapKb = std::atol(l + 7);
        const size_t f = t.find('\n', i);
        if (f == std::string::npos) break;
        i = f + 1;
    }
    return m;
}

static MemProceso memProceso() {
    std::ifstream in("/proc/self/status");
    if (!in) return {};
    return analizarEstado(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}

// registro en disco: cada linea se escribe y se cierra el archivo en el momento, asi lo ultimo que paso queda guardado
// aunque el juego se cierre de golpe. Lleva la memoria usada y la libre del sistema
namespace diario {

inline std::mutex mx;
inline std::string ruta;

inline void iniciar(const std::string& r) {
    std::lock_guard<std::mutex> g(mx);
    ruta = r;
    if (ruta.empty()) return;
    std::error_code ec;
    const auto tam = std::filesystem::file_size(ruta, ec);
    if (!ec && tam > 400000) std::filesystem::rename(ruta, ruta + ".viejo", ec);   // no crece sin limite
}

inline void escribir(const std::string& m) {
    std::lock_guard<std::mutex> g(mx);
    if (ruta.empty()) return;
    std::FILE* f = std::fopen(ruta.c_str(), "ab");
    if (!f) return;
    const std::time_t ahora = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &ahora);
#else
    localtime_r(&ahora, &tm);
#endif
    char hora[24];
    std::strftime(hora, sizeof hora, "%Y-%m-%d %H:%M:%S", &tm);
    const MemProceso mem = memProceso();
    std::fprintf(f, "%s  ram %ld MB (heap %ld, swap %ld), libre %ld MB  %s\n", hora, mem.rssKb / 1024, mem.anonKb / 1024, mem.swapKb / 1024,
                 sc::ramLibreKb() / 1024, m.c_str());
    std::fclose(f);
}

}  // namespace diario

struct Trabajo {
    // entrada (se llena antes de lanzar el hilo)
    std::filesystem::path ruta;
    std::string colaEnDisco, checkpoint, archivoNivel, archivoMarca, archivoActivo;
    sc::Ajustes aj;
    sc::Opciones op;
    double maxSeg = 0;
    bool soloEstimar = false;
    // al reintentar con otro limite de objetos se reutiliza lo ya leido del archivo
    std::unique_ptr<sc::Cola> colaPrevia;
    sc::InfoFuente infPrevia;
    bool previaEnDisco = false;

    // estado compartido con la interfaz
    std::mutex mx;
    std::string etapa = "Preparando";
    double frac = 0, eta = -1;
    std::atomic<bool> cancelar{false}, terminado{false}, falla{false};
    std::string error, aviso;
    sc::Cronometro reloj;

    // salida
    std::unique_ptr<sc::Cola> cola;
    bool colaEnDiscoUsada = false;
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

// el nivel generado se guarda en disco apenas termina el motor: si el juego se cierra despues (al insertar, por ejemplo)
// no hace falta volver a generarlo. Primero se escribe un temporal y luego se renombra, asi nunca queda un archivo a medias
struct NivelGuardado {
    long objetos = 0, disparadores = 0;
    double duracion = 0;
    std::string origen, nivel;
    long total() const { return objetos + disparadores; }
};

static bool guardarNivel(const std::filesystem::path& ruta, long objetos, long disparadores, double duracion, const std::string& origen,
                         const std::string& nivel, std::string& err) {
    const std::filesystem::path tmp = ruta.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) { err = "no se pudo escribir " + tmp.string(); return false; }
        out << "SCN1\nobjetos=" << objetos << "\ndisparadores=" << disparadores << "\nduracion=" << duracion << "\norigen=" << origen << "\n\n";
        out.write(nivel.data(), std::streamsize(nivel.size()));
        out.flush();
        if (!out) { err = "se acabo el espacio al guardar el nivel"; return false; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, ruta, ec);
    if (ec) { err = "no se pudo guardar el nivel: " + ec.message(); return false; }
    return true;
}

static bool cargarNivel(const std::filesystem::path& ruta, NivelGuardado& n, std::string& err);

static void trabajo(Trabajo& t) {
    using sc::u8;
    const int etapasTotal = t.soloEstimar ? 3 : 8;   // leer el archivo + las del motor
    double etaSuave = -1, maxGlobal = 0;
    std::string etapaPrevia;
    // la barra es una sola de principio a fin: leer el archivo ocupa el primer tramo y el motor el resto.
    // nunca retrocede, y el tiempo restante se suaviza para que no salte
    auto fijar = [&](const std::string& txt, double global) {
        global = std::min(0.999, std::max(0.0, global));
        std::lock_guard<std::mutex> g(t.mx);
        global = std::max(global, maxGlobal);
        maxGlobal = global;
        const double el = t.reloj.seg();
        // al cambiar de etapa el ritmo cambia: se parte de la cifra nueva en vez de arrastrar la anterior
        const std::string etapaNueva = txt.substr(0, txt.find('('));
        const bool cambio = etapaNueva != etapaPrevia;
        etapaPrevia = etapaNueva;
        if (global > 0.03) {
            const double e = el * (1.0 - global) / global;
            etaSuave = (etaSuave < 0 || cambio) ? e : 0.5 * etaSuave + 0.5 * e;
        }
        t.etapa = txt; t.frac = global; t.eta = etaSuave;
    };
    auto fallo = [&](const std::string& m) { t.error = m; t.falla = true; diario::escribir("error: " + m); };
    auto etiqueta = [&](const char* txt, double f) {
        char b[120];
        std::snprintf(b, sizeof b, "Etapa 1 de %d: %s (%.0f%%)", etapasTotal, txt, std::min(1.0, std::max(0.0, f)) * 100.0);
        return std::string(b);
    };

    // marca de "trabajo en curso": si sigue en el disco la proxima vez es que el juego se cerro a mitad
    struct Marca {
        std::string ruta;
        ~Marca() { if (!ruta.empty()) { std::error_code ec; std::filesystem::remove(ruta, ec); } }
    } activo;
    if (!t.soloEstimar && !t.archivoActivo.empty()) {
        std::ofstream(t.archivoActivo, std::ios::trunc) << t.ruta.string() << "\n";
        activo.ruta = t.archivoActivo;
    }

    bool enDisco = false, conservar = false;
    struct Limpia {
        std::function<void()> f;
        ~Limpia() { if (f) f(); }
    } limpia{[&] {
        if (!enDisco || conservar) return;
        std::error_code ec;
        t.cola.reset();
        std::filesystem::remove(t.colaEnDisco, ec);
        enDisco = false; t.colaEnDiscoUsada = false;
    }};

    diario::escribir(std::string(t.soloEstimar ? "estimar: " : "generar: ") + t.ruta.string() + (t.aj.max ? "  [MAX]" : "") +
                     (t.aj.fijarManual ? "  [ajustes fijados]" : "") + "  limite " + std::to_string(t.aj.presupuesto));
    fijar(etiqueta("Leyendo el archivo", 0), 0);

    const bool reutiliza = bool(t.colaPrevia);
    double dec = 0.05;
    bool esGif = true;
    if (reutiliza) {
        t.cola = std::move(t.colaPrevia);
        t.inf = t.infPrevia;
        enDisco = t.previaEnDisco; t.colaEnDiscoUsada = enDisco;
        dec = 0.02;
        fijar(etiqueta("Se reutiliza lo ya leido", 1), dec);
    } else {
        std::string errTipo;
        const Tipo tipo = tipoDeArchivo(t.ruta, errTipo);
        if (!errTipo.empty()) return fallo(errTipo);
        if (tipo == Tipo::Imagen) return fallo(kSoloImagen);
        std::vector<u8> bytes;
        int sw = 0, sh = 0;
        double durSeg = 0;
        esGif = tipo == Tipo::Gif;
        // parte de la barra que ocupa leer el archivo, segun lo que se midio con GIF reales; en un video es mayor
        dec = t.soloEstimar ? (esGif ? 0.06 : 0.15) : (esGif ? 0.03 : 0.08);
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
        diario::escribir("archivo: " + std::string(esGif ? "GIF" : "video") + " " + std::to_string(sw) + "x" + std::to_string(sh) +
                         (durSeg > 0 ? ", " + std::to_string(int(durSeg)) + " s" : std::string()));

        const sc::Param p = sc::paramDe(t.aj, sw, sh);
        t.cola.reset(new sc::Cola());
        const double bytesEst = double(p.gw) * p.gh * 3 * p.fpsTope * (durSeg > 0 ? durSeg : 30.0);
        enDisco = bytesEst > 200e6 && !t.colaEnDisco.empty() && t.cola->abrirArchivo(t.colaEnDisco, p.gw, p.gh);
        if (!enDisco) t.cola->abrirMemoria(p.gw, p.gh);
        t.colaEnDiscoUsada = enDisco;

        sc::Entrada en(*t.cola, p.gw, p.gh, p.fpsTope, t.aj.fondo);
        sc::Cronometro reloj;
        long cuadros = 0;
        sc::i64 p0 = 0;
        bool primero = true;
        auto avDec = [&](double f) { fijar(etiqueta("Decodificando los cuadros", f), dec * f); };
        auto sink = [&](const u8* px, int w, int h, sc::i64 pts, sc::i64 dur) {
            if (t.cancelar) return;
            if (primero) { p0 = pts; primero = false; }
            if (t.maxSeg > 0 && double(pts - p0) > t.maxSeg * 1e6) return;
            en.rgba(px, w, h, pts, dur);
            // sin duracion conocida no hay porcentaje real: la barra avanza con los cuadros leidos sin llegar al final
            if (++cuadros % 16 == 0 && durSeg <= 0 && !esGif) avDec(double(cuadros) / (double(cuadros) + 300.0));
        };
        avDec(0);
        std::string err;
        bool completo = true;
        if (esGif) {
            int leidos = 0;
            // un GIF cortado o danado no genera nivel: un video a medias no sirve y no se avisaria en el editor
            completo = sc::decodificarGif(bytes.data(), bytes.size(), sink, err, &leidos, &t.cancelar, avDec);
        } else {
#ifdef SC_MP4_ANDROID
            completo = mp4::decodificar(t.ruta.string(), t.maxSeg, sink, t.cancelar, avDec, err);
#endif
        }
        if (t.cancelar) { t.cola.reset(); t.res.cancelado = true; diario::escribir("cancelado durante la lectura"); return; }
        if (!completo || !err.empty()) { t.cola.reset(); return fallo(err.empty() ? "GIF danado" : err); }
        t.decodSeg = reloj.seg();
        t.inf = en.cerrar();
        if (t.cola->n() == 0) return fallo("no se obtuvo ningun cuadro del archivo");
        diario::escribir("lectura lista: " + std::to_string(t.cola->n()) + " cuadros en " + std::to_string(t.decodSeg).substr(0, 5) + " s");
    }

    t.op.etapasPrevias = 1;
    t.op.progreso = [&](const char* etapa, double frac, double) {
        fijar(etapa, dec + (1.0 - dec) * std::min(1.0, std::max(0.0, frac)));
        return !t.cancelar.load();
    };
    t.op.checkpoint = t.soloEstimar ? std::string() : t.checkpoint;
    t.op.soloEstimar = t.soloEstimar;
    t.op.lim.maxObjetos = t.aj.presupuesto;
    sc::Motor motor(*t.cola, t.inf, t.aj, t.op);
    t.res = motor.correr();

    char b[240];
    std::snprintf(b, sizeof b, "motor: ok=%d cancelado=%d objetos=%ld disparadores=%ld necesarios=%ld, %.1f s, pico %ld MB", int(t.res.ok), int(t.res.cancelado),
                  t.res.objetos, t.res.disparadores, t.res.necesarios, t.res.bench.totalSeg, t.res.bench.picoRamKb / 1024);
    diario::escribir(b);
    if (!t.res.ok && !t.res.error.empty() && !t.res.cancelado) diario::escribir("motor dice: " + t.res.error);

    // con ajustes fijados que no caben: la cola se conserva para reintentar con otro limite sin volver a leer el archivo
    if (!t.res.ok && t.res.necesarios > 0 && !t.res.cancelado) conservar = true;

    if (t.res.ok && !t.soloEstimar && !t.archivoNivel.empty()) {
        fijar("Guardando el nivel generado en el disco", 0.999);
        std::string e;
        if (guardarNivel(t.archivoNivel, t.res.objetos, t.res.disparadores, t.res.duracionSeg, t.ruta.filename().string(), t.res.nivel, e)) {
            if (!t.archivoMarca.empty()) { std::error_code ec; std::filesystem::remove(t.archivoMarca, ec); }   // el nivel nuevo anula una insercion pendiente de otro
            diario::escribir("nivel guardado en " + t.archivoNivel);
        } else {
            t.aviso = "No se pudo guardar el resultado en el disco (" + e + "); si el juego se cierra habra que generarlo otra vez.";
            diario::escribir("aviso: " + t.aviso);
        }
    }
}

static void correr(std::shared_ptr<Trabajo> t) {
    try { trabajo(*t); }
    catch (const std::bad_alloc&) {
        t->error = "se acabo la memoria del telefono. Baja el limite de objetos o la resolucion, o usa un tramo mas corto";
        t->falla = true;
        diario::escribir("error: sin memoria (bad_alloc)");
    }
    catch (const std::exception& e) { t->error = e.what(); t->falla = true; diario::escribir(std::string("error: ") + e.what()); }
    catch (...) { t->error = "error inesperado"; t->falla = true; diario::escribir("error inesperado"); }
    t->terminado = true;
}

// Insercion por tandas separada del editor para poder probarla. "crea" recibe el texto de una tanda y devuelve
// cuantos objetos creo realmente el editor; si faltan, la insercion se da por fallida y quien llama deshace lo creado.
// El tamano de tanda se adapta al tiempo que tarda el editor: en un telefono lento baja solo, en uno rapido sube.
struct Insercion {
    const std::string* nivel = nullptr;
    size_t pos = 0;
    long esperados = 0;      // objetos que trae el nivel
    long previos = 0;        // objetos que ya estaban de una insercion anterior (se salta ese principio)
    long pedidos = 0;        // objetos enviados en esta tanda de trabajo
    long creados = 0;        // objetos que el editor confirmo en esta tanda de trabajo
    int tandas = 0, porTanda = 300;
    int minTanda = 40, maxTanda = 3000;
    double objetivoMs = 14;  // lo que se tolera tardar por cuadro del juego
    long reservaMinKb = 300 * 1024;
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

    // posicion del texto despues de k entradas; npos si hay menos
    static size_t despuesDe(const std::string& s, long k) {
        size_t f = 0;
        for (long i = 0; i < k; i++) {
            const size_t e = s.find(';', f);
            if (e == std::string::npos) return std::string::npos;
            f = e + 1;
        }
        return f;
    }

    bool iniciar(const std::string& n, long declarados, long desde = 0) {
        nivel = &n; pos = 0; pedidos = creados = 0; previos = 0; tandas = 0; fin = false; error.clear(); aviso.clear();
        esperados = contar(n);
        if (n.empty() || esperados <= 0) { error = "el nivel generado esta vacio"; return false; }
        if (esperados != declarados) {
            error = "el nivel trae " + std::to_string(esperados) + " objetos y el motor declaro " + std::to_string(declarados) + "; no se inserta nada";
            return false;
        }
        if (desde < 0 || desde >= esperados) { error = "no se puede continuar desde el objeto " + std::to_string(desde) + " de " + std::to_string(esperados); return false; }
        if (desde > 0) {
            pos = despuesDe(n, desde);
            if (pos == std::string::npos) { error = "el nivel no tiene tantos objetos como para continuar desde el " + std::to_string(desde); return false; }
            previos = desde;
        }
        return true;
    }

    // llamar con lo que tardo la ultima tanda. Se apunta a objetivoMs por tanda, sin saltos bruscos
    void ajustar(double ms) {
        if (ms <= 0) return;
        const double f = std::min(1.5, std::max(0.5, objetivoMs / ms));
        porTanda = std::min(maxTanda, std::max(minTanda, int(std::lround(double(porTanda) * f))));
    }

    // memoria que se deja libre para guardar el nivel: lo minimo, o cinco veces el texto insertado hasta ahora (guardar lo copia varias
    // veces). El cinco es una cota a ojo, no una medida
    long reservaKb() const { return std::max(reservaMinKb, long(pos / 1024) * 5); }

    long hechos() const { return previos + creados; }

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
            if (hechos() < esperados) { error = "al terminar faltan " + std::to_string(esperados - hechos()) + " objetos"; return false; }
            fin = true;
        }
        return true;
    }
};

static bool cargarNivel(const std::filesystem::path& ruta, NivelGuardado& n, std::string& err) {
    std::ifstream in(ruta, std::ios::binary);
    if (!in) { err = "no hay un nivel guardado"; return false; }
    std::string linea;
    std::getline(in, linea);
    if (linea != "SCN1") { err = "el archivo del nivel guardado no es de esta version del mod"; return false; }
    long objetos = -1, disp = -1;
    double dur = 0;
    std::string origen;
    while (std::getline(in, linea) && !linea.empty()) {
        const size_t e = linea.find('=');
        if (e == std::string::npos) continue;
        const std::string k = linea.substr(0, e), v = linea.substr(e + 1);
        if (k == "objetos") objetos = std::atol(v.c_str());
        else if (k == "disparadores") disp = std::atol(v.c_str());
        else if (k == "duracion") dur = std::atof(v.c_str());
        else if (k == "origen") origen = v;
    }
    if (objetos < 0 || disp < 0) { err = "al nivel guardado le falta la cabecera"; return false; }
    std::string cuerpo((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // un archivo cortado (el juego se cerro justo al guardar, o se acabo el espacio) no cuenta bien y se rechaza
    const long hay = Insercion::contar(cuerpo);
    if (hay != objetos + disp) {
        err = "el nivel guardado esta incompleto: trae " + std::to_string(hay) + " objetos y deberia traer " + std::to_string(objetos + disp);
        return false;
    }
    n.objetos = objetos; n.disparadores = disp; n.duracion = dur; n.origen = origen; n.nivel = std::move(cuerpo);
    return true;
}

// marca de insercion en curso. Si el juego se cierra a mitad queda en el disco con lo que se sabia entonces
struct MarcaInsercion {
    long esperados = 0;
    long base = -1;      // objetos que tenia el editor antes de empezar (-1 = no se pudo contar)
    long hechos = 0;
    long ramKb = 0;      // huella del juego al anotar mientras insertaba; 0 si se anoto al parar a proposito. Si el juego se cierra,
                         // es lo ultimo que se supo de la memoria antes del cierre
};

static void escribirMarca(const std::string& ruta, const MarcaInsercion& m) {
    if (ruta.empty()) return;
    std::ofstream out(ruta, std::ios::trunc);
    out << "SIN1\nesperados=" << m.esperados << "\nbase=" << m.base << "\nhechos=" << m.hechos << "\nram=" << m.ramKb << "\n";
}

static bool leerMarca(const std::string& ruta, MarcaInsercion& m) {
    std::ifstream in(ruta);
    if (!in) return false;
    std::string linea;
    std::getline(in, linea);
    if (linea != "SIN1") return false;
    while (std::getline(in, linea)) {
        const size_t e = linea.find('=');
        if (e == std::string::npos) continue;
        const std::string k = linea.substr(0, e);
        const long v = std::atol(linea.c_str() + e + 1);
        if (k == "esperados") m.esperados = v;
        else if (k == "base") m.base = v;
        else if (k == "hechos") m.hechos = v;
        else if (k == "ram") m.ramKb = v;
    }
    return m.esperados > 0;
}

static void borrarMarca(const std::string& ruta) {
    if (ruta.empty()) return;
    std::error_code ec;
    std::filesystem::remove(ruta, ec);
}

// cada cuanto se guarda el nivel del editor mientras se inserta. Se respeta lo pedido, salvo que guardar tarde tanto que se coma
// el tiempo de insertar: el intervalo nunca baja del doble de lo que tardo el ultimo guardado (guardar queda en un tercio como mucho)
struct RitmoGuardado {
    double cadaSeg = 1.0;     // 0 = no guardar
    double ultimoSeg = 0;     // lo que tardo el ultimo guardado
    double intervalo() const { return std::max(cadaSeg, 2.0 * ultimoSeg); }
    bool toca(double desdeElUltimoSeg) const { return cadaSeg > 0 && desdeElUltimoSeg >= intervalo(); }
};

// donde seguir una insercion que se corto: se mira lo que de verdad tiene el nivel abierto (la marca solo dice lo que se anoto
// despues del ultimo guardado y puede ir un guardado por detras si el juego se cerro justo en medio)
struct Reanudacion {
    bool continuar = false;   // hay una insercion a medias y se puede seguir
    bool completo = false;    // el nivel ya trae todos los objetos
    long desde = 0;           // cuantos objetos del principio ya estan
    std::string aviso;
};

static Reanudacion posicionReanudacion(bool hayMarca, const MarcaInsercion& m, long enEditor, long total) {
    Reanudacion r;
    if (!hayMarca || enEditor < 0 || m.base < 0 || m.esperados != total || total <= 0) return r;
    const long presentes = enEditor - m.base;
    if (presentes <= 0) {
        if (m.hechos > 0) r.aviso = "La marca decia " + std::to_string(m.hechos) + " objetos y el nivel no tiene ninguno de ellos; se empieza de cero.";
        return r;
    }
    if (presentes >= total) { r.completo = true; r.desde = total; return r; }
    r.continuar = true;
    r.desde = presentes;
    if (presentes != m.hechos)
        r.aviso = "La marca anotaba " + std::to_string(m.hechos) + " y el nivel tiene " + std::to_string(presentes) + "; se sigue desde los " + std::to_string(presentes) + " que de verdad estan.";
    return r;
}

// Cada objeto que crea el editor gasta memoria y el telefono tiene un tope; cuando se pasa, el sistema cierra el juego sin avisar.
// Aqui se mide cuanto crece la huella por objeto en esta misma insercion y se frena antes de llegar, con el nivel ya guardado
enum class Freno { no, pocaLibre, noAlcanza, techoPrevio };

struct MedidorMemoria {
    long ultimaKb = 0;
    long creados = 0;            // objetos creados en esta insercion
    long calentarObjetos = 20000;   // al empezar la huella sube por otras cosas ademas de los objetos: se mide a partir de aqui
    long ventanaObjetos = 20000;    // y hacen falta al menos estos objetos mas para que la pendiente diga algo
    long refKb = -1, refCreados = 0;   // primer punto despues de calentar
    long techoKb = 0;            // huella con la que se cerro el juego la vez anterior (0 = no se sabe)
    unsigned silenciados = 0;    // frenos que el usuario ya decidio saltarse

    void empezar(long huellaKb, long techo) { ultimaKb = huellaKb; creados = 0; refKb = -1; refCreados = 0; techoKb = techo; silenciados = 0; }
    void anotar(long huellaKb, long creadosAhora) {
        ultimaKb = huellaKb; creados = creadosAhora;
        if (refKb < 0 && creados >= calentarObjetos) { refKb = huellaKb; refCreados = creados; }
    }
    void silenciar(Freno f) { silenciados |= 1u << unsigned(f); }
    bool silenciado(Freno f) const { return (silenciados >> unsigned(f)) & 1u; }

    // KB de huella por objeto creado, entre el punto de referencia y ahora; 0 mientras no haya datos suficientes
    double kbPorObjeto() const {
        if (refKb < 0 || creados - refCreados < ventanaObjetos || ultimaKb <= refKb) return 0;
        return double(ultimaKb - refKb) / double(creados - refCreados);
    }
    long faltaKb(long restantes) const { return long(std::ceil(kbPorObjeto() * double(std::max(0L, restantes)))); }

    // libreKb: memoria disponible del sistema; reservaKb: lo que hay que dejar para guardar; proxima: objetos de la siguiente tanda
    Freno revisar(long libreKb, long reservaKb, long restantes, long proxima) const {
        if (libreKb > 0 && libreKb < reservaKb && !silenciado(Freno::pocaLibre)) return Freno::pocaLibre;
        const double k = kbPorObjeto();
        if (k > 0 && libreKb > 0 && !silenciado(Freno::noAlcanza) && double(faltaKb(restantes)) + double(reservaKb) > double(libreKb))
            return Freno::noAlcanza;
        if (techoKb > 0 && !silenciado(Freno::techoPrevio) && double(ultimaKb) + k * double(proxima) >= 0.97 * double(techoKb))
            return Freno::techoPrevio;
        return Freno::no;
    }
};

struct DatosFreno {
    long hechos = 0, total = 0, libreKb = 0, huellaKb = 0, techoKb = 0, faltaKb = 0;
    double kbPorObjeto = 0;
};

static const char* nombreFreno(Freno f) {
    switch (f) {
        case Freno::pocaLibre: return "poca memoria libre";
        case Freno::noAlcanza: return "la memoria no alcanza para lo que falta";
        case Freno::techoPrevio: return "cerca de la memoria con la que se cerro antes";
        default: return "";
    }
}

static std::string tituloFreno(Freno f) {
    switch (f) {
        case Freno::noAlcanza: return "No alcanza la memoria";
        case Freno::techoPrevio: return "Cerca de donde se cerro";
        default: return "Memoria baja";
    }
}

static std::string textoFreno(Freno f, const DatosFreno& d) {
    char b[520];
    switch (f) {
        case Freno::noAlcanza:
            std::snprintf(b, sizeof b, "Cada objeto usa unos %.1f KB de memoria (medido aqui). Faltan %ld: harian falta unos %ld MB y quedan %ld MB libres. Van %ld de %ld. Si sigues, lo probable es que el juego se cierre. Parar deja lo insertado guardado.",
                          d.kbPorObjeto, d.total - d.hechos, d.faltaKb / 1024, d.libreKb / 1024, d.hechos, d.total);
            break;
        case Freno::techoPrevio:
            std::snprintf(b, sizeof b, "La vez anterior el juego se cerro usando unos %ld MB y ahora usa %ld MB. Van %ld de %ld. Si sigues, puede cerrarse en el mismo punto. Parar deja lo insertado guardado.",
                          d.techoKb / 1024, d.huellaKb / 1024, d.hechos, d.total);
            break;
        default:
            std::snprintf(b, sizeof b, "Queda poca memoria libre en el telefono (%ld MB). Van %ld de %ld objetos. Si sigues, el juego puede cerrarse. Lo recomendable es parar, guardar el nivel, cerrar otras apps y luego pulsar \"Continuar\".",
                          d.libreKb / 1024, d.hechos, d.total);
    }
    return b;
}

// advertencia segun cuantos objetos va a tener el nivel; vacia si no hace falta. Sirve para el aviso de "faltan objetos"
// y para la insercion en el editor. No pone tope: avisa y deja decidir
static std::string advertenciaObjetos(long total) {
    if (total > 1000000)
        return "ADVERTENCIA: cantidad extrema (mas de un millon de objetos). Es muy probable que el editor vaya lento, que el juego se cierre o que no te deje jugar el nivel.";
    if (total > 400000)
        return "ADVERTENCIA: son muchisimos objetos. El editor puede ir muy lento y el juego cerrarse al insertarlos o al probar el nivel.";
    if (total > 150000)
        return "Ojo: con tantos objetos el juego puede ir lento o cerrarse en el telefono, sobre todo al insertarlos.";
    return std::string();
}

// preguntas cuando lo pedido no cabe en el limite de objetos. El titulo dice cuantos faltan y el cuerpo es corto a proposito: la ventana
// tiene que caber en la pantalla de un telefono. `fijos` = los ajustes se fijaron a mano. No hay tope: con "si" se usan los objetos
// extra que hacen falta, con "no" no se genera nada
static std::string tituloMasObjetos(const sc::Resultado& r, long limite) {
    return "Se necesitan " + std::to_string(std::max(1L, r.necesarios - limite)) + " objetos mas";
}

static std::string textoMasObjetos(const sc::Resultado& r, long limite, bool fijos = true) {
    std::string s = fijos ? "Con lo que fijaste se necesitan unos " + std::to_string(r.necesarios) + " objetos en total (el limite actual es " + std::to_string(limite) + "). No se bajo la calidad por cuenta propia."
                          : "Con el limite actual (" + std::to_string(limite) + ") habria que bajar la calidad mas de lo que permite el perfil; para mantenerla hacen falta unos " + std::to_string(r.necesarios) + " objetos.";
    const std::string aviso = advertenciaObjetos(r.necesarios);
    if (!aviso.empty()) s += "\n" + aviso;
    s += "\nSi = usar los objetos extra. No = no generar nada.";
    return s;
}

// pregunta antes de insertar en el editor
static std::string textoInsertar(long agregar, long antes, double cadaSeg) {
    std::string s = "Se agregan " + std::to_string(agregar) + " objetos al nivel abierto. Guarda una copia antes; puedes cancelar mientras se insertan.";
    if (cadaSeg > 0) {
        char g[120];
        std::snprintf(g, sizeof g, "\nSe guarda solo cada %.1f s: si el juego se cierra, vuelve a entrar y pulsa Continuar.", cadaSeg);
        s += g;
    }
    const long total = (antes > 0 ? antes : 0) + agregar;
    const std::string aviso = advertenciaObjetos(total);
    if (!aviso.empty()) s += "\nEl nivel quedaria con " + std::to_string(total) + " objetos. " + aviso;
    return s;
}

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

// el trabajo vive fuera de la ventana: cerrar el popup no lo detiene, se vuelve a abrir y sigue ahi
std::shared_ptr<Trabajo> g_trabajo;
bool g_avisado = true;     // false mientras falte avisar del final cuando la ventana esta cerrada
int g_abiertos = 0;        // ventanas de ShinyCons abiertas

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

// numerito en una esquina mientras el trabajo sigue sin la ventana abierta; avisa cuando termina
class Indicador : public CCNode {
protected:
    CCLabelBMFont* texto_ = nullptr;

    bool init() {
        if (!CCNode::init()) return false;
        this->setID("shinycons-indicador"_spr);
        texto_ = CCLabelBMFont::create("", "chatFont.fnt");
        texto_->setScale(0.5f);
        texto_->setAnchorPoint({0.f, 0.5f});
        this->addChild(texto_);
        const auto ws = CCDirector::get()->getWinSize();
        this->setPosition({8.f, ws.height - 10.f});
        this->schedule(schedule_selector(Indicador::refrescar), 0.25f);
        return true;
    }

    void refrescar(float) {
        auto t = g_trabajo;
        if (!t) { this->unschedule(schedule_selector(Indicador::refrescar)); this->removeFromParent(); return; }
        if (g_abiertos > 0) { texto_->setVisible(false); return; }   // con la ventana abierta el avance ya se ve ahi
        texto_->setVisible(true);
        if (!t->terminado) {
            double f, eta;
            {
                std::lock_guard<std::mutex> g(t->mx);
                f = t->frac; eta = t->eta;
            }
            char b[96];
            std::snprintf(b, sizeof b, "ShinyCons %.1f%%  falta %s", f * 100.0, tiempoTxt(eta).c_str());
            texto_->setString(b);
            return;
        }
        if (!g_avisado) {
            g_avisado = true;
            if (t->falla) Notification::create("ShinyCons: " + t->error.substr(0, 90), NotificationIcon::Error, 4.f)->show();
            else if (t->res.cancelado || t->cancelar) {}
            else if (t->res.ok) Notification::create("ShinyCons: listo. Abre ShinyCons en el editor para insertar el nivel", NotificationIcon::Success, 4.f)->show();
            else if (t->res.necesarios > 0) Notification::create("ShinyCons: hacen falta mas objetos. Abre ShinyCons para decidir", NotificationIcon::Warning, 4.f)->show();
            else Notification::create("ShinyCons: no se pudo generar. Abre ShinyCons para ver el motivo", NotificationIcon::Error, 4.f)->show();
        }
        this->unschedule(schedule_selector(Indicador::refrescar));
        this->removeFromParent();
    }

public:
    static Indicador* create() {
        auto* p = new Indicador();
        if (p->init()) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

static void asegurarIndicador(CCNode* padre) {
    if (!padre || !g_trabajo || g_trabajo->terminado) return;
    if (padre->getChildByID("shinycons-indicador"_spr)) return;
    if (auto* i = Indicador::create()) padre->addChild(i, 9999);
}

// pregunta de dos botones que se ajusta a la pantalla: mide el texto y, si no cabe en el alto del telefono, lo achica hasta que quepa.
// Cerrarla con la X o con atras cuenta como responder que no
class AvisoPopup : public Popup {
protected:
    std::function<void(bool)> alResponder_;
    bool respondido_ = false;

    bool init(const std::string& titulo, const std::string& texto, const char* no, const char* si, std::function<void(bool)> alResponder) {
        const auto ws = CCDirector::get()->getWinSize();
        const float ancho = std::min(340.f, ws.width - 60.f);
        const float arriba = 36.f, abajo = 54.f;                   // lo que ocupan el titulo y los botones
        const float maxAlto = ws.height - 16.f - arriba - abajo;
        auto* t = CCLabelBMFont::create(texto.c_str(), "chatFont.fnt");
        t->setAlignment(kCCTextAlignmentCenter);
        float escala = 0.6f;
        for (int i = 0; i < 8; i++) {
            t->setScale(escala);
            t->setWidth(ancho / escala);
            const float alto = std::max(20.f, t->getContentSize().height * escala);
            if (alto <= maxAlto || escala <= 0.3f) break;
            escala = std::max(0.3f, escala * maxAlto / alto * 0.97f);
        }
        const float alto = std::max(20.f, t->getContentSize().height * escala);
        if (!Popup::init(ancho + 40.f, alto + arriba + abajo)) return false;
        alResponder_ = std::move(alResponder);
        this->setTitle(titulo);
        m_mainLayer->addChildAtPosition(t, Anchor::Center, {0.f, (abajo - arriba) / 2.f});
        const float y = -(alto + arriba + abajo) / 2.f + 26.f;
        auto boton2 = [&](const char* txt, SEL_MenuHandler h, float x) {
            auto* b = CCMenuItemSpriteExtra::create(boton(txt, 0.55f), this, h);
            m_buttonMenu->addChildAtPosition(b, Anchor::Center, {x, y});
        };
        if (no && *no) {
            boton2(no, menu_selector(AvisoPopup::alNo), -70.f);
            boton2(si, menu_selector(AvisoPopup::alSi), 70.f);
        } else {
            boton2(si, menu_selector(AvisoPopup::alSi), 0.f);
        }
        return true;
    }

    void responder(bool si) {
        if (respondido_) return;
        respondido_ = true;
        auto cb = std::move(alResponder_);
        Popup::onClose(nullptr);
        if (cb) cb(si);
    }

    void alSi(CCObject*) { responder(true); }
    void alNo(CCObject*) { responder(false); }

public:
    void onClose(CCObject*) override { responder(false); }

    static void mostrar(const std::string& titulo, const std::string& texto, const char* no, const char* si, std::function<void(bool)> alResponder) {
        auto* p = new AvisoPopup();
        if (p->init(titulo, texto, no, si, std::move(alResponder))) { p->autorelease(); p->show(); return; }
        delete p;
    }
};

class ShinyPopup : public Popup {
protected:
    enum class Fase { Inicio, Trabajando, Listo, Insertando };

    LevelEditorLayer* lel_ = nullptr;
    std::shared_ptr<Trabajo> trab_;
    std::shared_ptr<NivelGuardado> guardado_;
    const std::string* nivelIns_ = nullptr;      // nivel que se esta insertando (del trabajo o del archivo guardado)
    long totalIns_ = 0;
    Fase fase_ = Fase::Inicio;
    std::filesystem::path ruta_;
    bool soloEstimar_ = false, cancelando_ = false, hayActivo_ = false, hayGuardado_ = false;
    sc::Cronometro relojCancel_, relojGuardado_;

    // opciones elegidas
    int perfil_ = 1, fpsI_ = 0, ladoI_ = 0, limI_ = 2, colI_ = 0, durI_ = 0;
    long limiteExtra_ = 0;     // limite subido a mano tras el aviso de "faltan objetos"; 0 = el de la lista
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
    CCMenuItemSpriteExtra *bReanudar_ = nullptr, *bGuardado_ = nullptr;
    ButtonSprite* sGuardado_ = nullptr;

    // insercion en el editor
    Insercion ins_;
    std::vector<Ref<GameObject>> creados_;
    bool cancelaIns_ = false;
    long antesEditor_ = -1;
    double ultimoMs_ = 0;
    RitmoGuardado ritmo_;
    MedidorMemoria medidor_;
    int guardados_ = 0, fallosGuardado_ = 0;   // de esta insercion

    CCMenuItemSpriteExtra* item(ButtonSprite* s, SEL_MenuHandler h, CCPoint pos) {
        auto* b = CCMenuItemSpriteExtra::create(s, this, h);
        m_buttonMenu->addChildAtPosition(b, Anchor::Center, pos);
        return b;
    }

    std::string rutaDe(const char* nombre) const { return (carpetaDatos() / nombre).string(); }

    // las posiciones son desplazamientos desde el centro del popup
    bool init(LevelEditorLayer* lel) {
        if (!Popup::init(440.f, 296.f)) return false;
        lel_ = lel;
        ++g_abiertos;
        diario::iniciar(rutaDe("registro.log"));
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
        sGuardado_ = boton("Insertar guardado", 0.45f);
        bGuardado_ = item(sGuardado_, menu_selector(ShinyPopup::alInsertarGuardado), {-95.f, -118.f});
        bReanudar_ = item(boton("Reanudar", 0.45f), menu_selector(ShinyPopup::alReanudar), {95.f, -118.f});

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
        refrescarPendientes();
        ponerFase(Fase::Inicio);
        if (!ruta_.empty()) {
            archivo_->setString(ruta_.filename().string().c_str());
            archivo_->limitLabelWidth(190.f, 0.7f, 0.2f);
        }
        this->schedule(schedule_selector(ShinyPopup::sondear), 0.1f);
        retomarTrabajo();
        return true;
    }

    // el trabajo vive fuera de la ventana: si se cerro y volvio a abrir, se engancha donde iba
    void retomarTrabajo() {
        if (!g_trabajo) return;
        trab_ = g_trabajo;
        soloEstimar_ = trab_->soloEstimar;
        if (!trab_->terminado) {
            cancelando_ = trab_->cancelar.load();
            ponerFase(Fase::Trabajando);
            sondear(0.f);
        } else {
            terminarTrabajo();
        }
    }

    // mira que hay en el disco de un trabajo o una insercion anteriores y lo dice
    void refrescarPendientes() {
        std::error_code ec;
        hayActivo_ = std::filesystem::exists(rutaDe("trabajo.activo"), ec);
        hayGuardado_ = std::filesystem::exists(rutaDe("ultimo-nivel.scn"), ec);
        const bool insercion = std::filesystem::exists(rutaDe("insercion.pendiente"), ec);
        std::string m;
        if (insercion && hayGuardado_)
            m = "La insercion anterior no termino (el juego se cerro). Lo que ya se habia puesto quedo guardado en el nivel: pulsa \"Continuar\" y sigue desde ahi, sin generar otra vez.";
        else if (insercion)
            m = "La insercion anterior no termino, pero ya no esta el nivel generado: hay que generarlo otra vez.";
        else if (hayActivo_)
            m = "El trabajo anterior se corto antes de terminar (el juego se cerro). El progreso se guardo: pulsa \"Reanudar\" y sigue donde se quedo.";
        else if (hayGuardado_)
            m = "Hay un nivel ya generado y guardado. Puedes insertarlo en el editor sin generar otra vez.";
        texto_->setString(m.c_str());
        if (sGuardado_) sGuardado_->setString(insercion && hayGuardado_ ? "Continuar" : "Insertar guardado");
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
        limiteExtra_ = std::max(0L, long(m->getSavedValue<int64_t>("limite-extra", 0)));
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
        m->setSavedValue<int64_t>("limite-extra", limiteExtra_);
        m->setSavedValue<std::string>("ultimo-archivo", ruta_.string());
    }

    ~ShinyPopup() override {
        // cerrar la ventana no detiene el trabajo: sigue en segundo plano y se retoma al abrirla otra vez
        if (g_abiertos > 0) --g_abiertos;
    }

    long limiteActual() const { return limiteExtra_ > 0 ? limiteExtra_ : kLim[limI_]; }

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
        std::snprintf(b, sizeof b, "Limite: %ld", limiteActual()); sLim_->setString(b);
        if (kDur[durI_] == 0) std::snprintf(b, sizeof b, "Todo el video"); else std::snprintf(b, sizeof b, "Prueba: %.0f s", kDur[durI_]);
        sDur_->setString(b);
    }

    void mostrar(std::initializer_list<CCMenuItemSpriteExtra*> bs, bool v) {
        for (auto* b : bs) { b->setVisible(v); b->setEnabled(v); }
    }

    void ponerFase(Fase f) {
        fase_ = f;
        const bool inicio = f == Fase::Inicio, trabajando = f == Fase::Trabajando || f == Fase::Insertando, listo = f == Fase::Listo;
        const bool conTrabajo = trab_ && trab_->res.ok;
        mostrar({bElegir_, bPerfil_, bMax_, bCol_, bFps_, bLado_, bLim_, bDur_, bEstimar_, bGenerar_}, inicio);
        mostrar({bCancelar_}, trabajando);
        mostrar({bInsertar_, bNuevo_}, listo);
        mostrar({bVista_, bReporte_}, listo && conTrabajo);
        mostrar({bReanudar_}, inicio && hayActivo_);
        mostrar({bGuardado_}, inicio && hayGuardado_);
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
        trab_.reset();
        guardado_.reset();
        nivelIns_ = nullptr;
        g_trabajo.reset();
        texto_->setString("");
        poner("", 0);
        refrescarPendientes();
        ponerFase(Fase::Inicio);
    }

    void alPerfil(CCObject*) { if (max_) return; perfil_ = (perfil_ + 1) % 4; refrescarOpciones(); }   // con MAX el perfil no cuenta
    void alMax(CCObject*) { max_ = !max_; refrescarOpciones(); }
    void alCol(CCObject*) { colI_ = (colI_ + 1) % 7; refrescarOpciones(); }
    void alFps(CCObject*) { fpsI_ = (fpsI_ + 1) % 7; refrescarOpciones(); }
    void alLado(CCObject*) { ladoI_ = (ladoI_ + 1) % 7; refrescarOpciones(); }
    void alLim(CCObject*) { limiteExtra_ = 0; limI_ = (limI_ + 1) % 7; refrescarOpciones(); }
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
                if (!motivo.empty()) {
                    diario::escribir("archivo rechazado: " + motivo);
                    FLAlertLayer::create("Archivo", motivo, "OK")->show();
                    return;
                }
                self->ruta_ = elegida;
                self->limiteExtra_ = 0;   // el limite subido a mano era para el archivo anterior
                self->refrescarOpciones();
                self->archivo_->setString(self->ruta_.filename().string().c_str());
                self->archivo_->limitLabelWidth(190.f, 0.7f, 0.2f);
            });
    }

    // si el usuario fijo resolucion, fps o colores, eso se respeta tal cual: nada se reduce por cuenta propia
    bool hayAjustesFijos() const { return kLado[ladoI_] != 0 || kFps[fpsI_] != 0 || kCol[colI_] != 0; }

    // previo y limite solo se usan al reintentar tras el aviso de "faltan objetos"
    void lanzar(bool soloEstimar, std::shared_ptr<Trabajo> previo = nullptr, long limite = 0) {
        if (ruta_.empty()) { FLAlertLayer::create("Falta el archivo", "Elige primero un GIF o un video.", "OK")->show(); return; }
        if (g_trabajo && !g_trabajo->terminado) { FLAlertLayer::create("Ya hay un trabajo", "Espera a que termine o cancelalo antes de empezar otro.", "OK")->show(); return; }
        if (limite > 0) limiteExtra_ = limite;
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
        t->aj.fijarManual = hayAjustesFijos();
        t->aj.presupuesto = limiteActual();
        t->maxSeg = kDur[durI_];
        const auto dir = carpetaDatos();
        t->checkpoint = (dir / "checkpoint.sck").string();
        t->colaEnDisco = (dir / "cola.tmp").string();
        t->archivoNivel = (dir / "ultimo-nivel.scn").string();
        t->archivoMarca = (dir / "insercion.pendiente").string();
        t->archivoActivo = (dir / "trabajo.activo").string();
        if (previo && previo->cola) {
            t->colaPrevia = std::move(previo->cola);
            t->infPrevia = previo->inf;
            t->previaEnDisco = previo->colaEnDiscoUsada;
        }
        trab_ = t;
        g_trabajo = t;
        g_avisado = false;
        cancelando_ = false;
        bCancelar_->setEnabled(true);
        texto_->setString("");
        refrescarOpciones();
        ponerFase(Fase::Trabajando);
        asegurarIndicador(CCDirector::get()->getRunningScene());
        std::thread(correr, t).detach();
    }

    void alEstimar(CCObject*) { lanzar(true); }
    void alGenerar(CCObject*) { lanzar(false); }

    void alReanudar(CCObject*) {
        if (ruta_.empty()) { FLAlertLayer::create("Reanudar", "Elige el mismo archivo que estabas usando y pulsa Generar: se retoma lo que ya estaba hecho.", "OK")->show(); return; }
        lanzar(false);
    }

    void alCancelar(CCObject*) {
        if (fase_ == Fase::Insertando) { cancelaIns_ = true; poner("Cancelando, quitando lo agregado...", ins_.esperados > 0 ? double(ins_.hechos()) / double(ins_.esperados) : 0); return; }
        if (!trab_ || cancelando_ || trab_->terminado) return;
        trab_->cancelar = true;
        cancelando_ = true;
        relojCancel_.reiniciar();
        bCancelar_->setEnabled(false);
        diario::escribir("el usuario pidio cancelar");
        sondear(0.f);
    }

    void poner(const char* e, double f) {
        estado_->setString(e);
        barra_->changeWidth(std::max(1.f, 300.f * float(std::clamp(f, 0.0, 1.0))));
    }

    void sondear(float) {
        if (fase_ != Fase::Trabajando || !trab_) return;
        if (trab_->terminado) { terminarTrabajo(); return; }
        std::string etapa; double f, eta;
        {
            std::lock_guard<std::mutex> g(trab_->mx);
            etapa = trab_->etapa; f = trab_->frac; eta = trab_->eta;
        }
        char b[200];
        if (cancelando_) {
            // el mensaje de "cancelando" no lo pisa el avance: se queda hasta que el hilo realmente se detiene
            std::snprintf(b, sizeof b, "Cancelando...  (%.0f s)", relojCancel_.seg());
            poner(b, f);
            texto_->setString("Esperando a que termine la tarea en curso; puede tardar unos segundos.");
            return;
        }
        std::snprintf(b, sizeof b, "%.1f%%   falta %s   (van %s)", f * 100.0, tiempoTxt(eta).c_str(), tiempoTxt(trab_->reloj.seg()).c_str());
        poner(b, f);
        texto_->setString(etapa.c_str());
    }

    // borra la cola en disco que se habia conservado para reintentar
    void descartarCola(Trabajo& t) {
        t.cola.reset();
        std::error_code ec;
        if (t.colaEnDiscoUsada) std::filesystem::remove(t.colaEnDisco, ec);
        t.colaEnDiscoUsada = false;
    }

    void terminarTrabajo() {
        auto t = trab_;
        const sc::Resultado& r = t->res;
        cancelando_ = false;
        bCancelar_->setEnabled(true);
        soloEstimar_ = t->soloEstimar;
        g_avisado = true;
        if (t->falla) {
            poner("No se pudo", 0);
            texto_->setString(t->error.c_str());
            FLAlertLayer::create("No se pudo", t->error + "\n\nMas detalles en el registro: " + rutaDe("registro.log"), "OK")->show();
            g_trabajo.reset();
            refrescarPendientes();
            ponerFase(Fase::Inicio);
            return;
        }
        if (r.cancelado || t->cancelar) {
            poner("Cancelado", 0);
            texto_->setString("Cancelado. Lo que ya se habia guardado se conserva: Generar con los mismos ajustes lo retoma.");
            g_trabajo.reset();
            refrescarPendientes();
            ponerFase(Fase::Inicio);
            return;
        }
        if (!r.ok && r.necesarios > 0) {
            // ajustes fijados que no caben: se dice cuantos objetos hacen falta y se deja decidir
            poner("Hacen falta mas objetos", 0);
            const long lim = t->aj.presupuesto;
            if (t->soloEstimar) {
                char b[300];
                std::snprintf(b, sizeof b, "Con los ajustes fijados se necesitan unos %ld objetos y el limite es %ld (faltan %ld).", r.necesarios, lim, std::max(1L, r.necesarios - lim));
                texto_->setString(b);
                g_trabajo.reset();
                refrescarPendientes();
                ponerFase(Fase::Inicio);
                return;
            }
            texto_->setString("");
            ponerFase(Fase::Inicio);
            preguntarMasObjetos(t);
            return;
        }
        if (t->soloEstimar) {
            const long lim = t->aj.presupuesto;
            char b[300];
            if (!r.ok) std::snprintf(b, sizeof b, "%s", r.error.c_str());
            else std::snprintf(b, sizeof b, "Estimado: %ld objetos para un limite de %ld (%.1f s de video, rejilla %dx%d)", r.estimado, lim, r.duracionSeg, r.p.gw, r.p.gh);
            poner("Estimacion lista", 1);
            texto_->setString(b);
            g_trabajo.reset();
            ponerFase(Fase::Inicio);
            return;
        }
        if (!r.ok) {
            poner("No se pudo generar", 0);
            const std::string txt = resumen(r, t->aj.presupuesto, t->maxSeg);
            texto_->setString(txt.c_str());
            FLAlertLayer::create("No se pudo generar", txt + "\n\nMas detalles en el registro: " + rutaDe("registro.log"), "OK")->show();
            g_trabajo.reset();
            ponerFase(Fase::Inicio);
            return;
        }
        poner("Listo", 1);
        std::string txt = resumen(r, t->aj.presupuesto, t->maxSeg);
        if (!t->aviso.empty()) txt += "\n" + t->aviso;
        texto_->setString(txt.c_str());
        nivelIns_ = &t->res.nivel;
        totalIns_ = r.objetos + r.disparadores;
        ponerFase(Fase::Listo);
    }

    // sin tope: se dice cuantos objetos hacen falta, con la advertencia que corresponda, y se deja decidir
    void preguntarMasObjetos(std::shared_ptr<Trabajo> t) {
        const long nuevo = ((t->res.necesarios + 999) / 1000) * 1000;
        diario::escribir("faltan objetos: necesarios " + std::to_string(t->res.necesarios) + ", limite " + std::to_string(t->aj.presupuesto));
        AvisoPopup::mostrar(tituloMasObjetos(t->res, t->aj.presupuesto), textoMasObjetos(t->res, t->aj.presupuesto, t->aj.fijarManual), "No", "Si",
                            [this, t, nuevo](bool seguir) {
                                if (!seguir) {
                                    descartarCola(*t);
                                    g_trabajo.reset();
                                    texto_->setString("No se genero nada. Puedes subir el limite a mano, o bajar la resolucion, los fps o los colores.");
                                    return;
                                }
                                diario::escribir("el usuario acepto usar el limite de " + std::to_string(nuevo) + " objetos");
                                lanzar(false, t, nuevo);
                            });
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

    // ---- insercion en el editor

    long objetosEnEditor() const {
        return (lel_ && lel_->m_objects) ? long(lel_->m_objects->count()) : -1;
    }

    void alInsertar(CCObject*) {
        if (!lel_) return;
        if (trab_ && trab_->res.ok) { nivelIns_ = &trab_->res.nivel; totalIns_ = trab_->res.objetos + trab_->res.disparadores; }
        else if (guardado_) { nivelIns_ = &guardado_->nivel; totalIns_ = guardado_->total(); }
        else return;
        preguntarInsercion();
    }

    void alInsertarGuardado(CCObject*) {
        if (!lel_) return;
        auto g = std::make_shared<NivelGuardado>();
        std::string err;
        if (!cargarNivel(carpetaDatos() / "ultimo-nivel.scn", *g, err)) {
            diario::escribir("nivel guardado no se pudo cargar: " + err);
            FLAlertLayer::create("Nivel guardado", err, "OK")->show();
            return;
        }
        guardado_ = g;
        trab_.reset();
        g_trabajo.reset();
        nivelIns_ = &guardado_->nivel;
        totalIns_ = guardado_->total();
        diario::escribir("nivel guardado cargado: " + std::to_string(totalIns_) + " objetos (" + g->origen + ")");
        preguntarInsercion();
    }

    void preguntarInsercion() {
        const long antes = objetosEnEditor();
        MarcaInsercion m;
        const bool hayMarca = leerMarca(rutaDe("insercion.pendiente"), m);
        // si una insercion anterior se corto y el nivel conserva lo que se alcanzo a guardar, se sigue desde ahi sin preguntar
        const Reanudacion r = posicionReanudacion(hayMarca, m, antes, totalIns_);
        if (!r.aviso.empty()) diario::escribir("reanudacion: " + r.aviso);
        if (r.completo) {
            borrarMarca(rutaDe("insercion.pendiente"));
            diario::escribir("reanudacion: el nivel ya trae los " + std::to_string(totalIns_) + " objetos, no se inserta nada");
            poner("El nivel abierto ya trae todos los objetos", 1);
            ponerFase(Fase::Listo);
            FLAlertLayer::create("Ya esta completo", "El nivel que tienes abierto ya trae los " + std::to_string(totalIns_) + " objetos. No se inserto nada para no duplicarlos.", "OK")->show();
            return;
        }
        if (r.continuar) {
            diario::escribir("reanudacion: el nivel ya trae " + std::to_string(r.desde) + " de " + std::to_string(totalIns_) + ", se sigue desde ahi");
            Notification::create("Continuando desde el objeto " + std::to_string(r.desde) + " de " + std::to_string(totalIns_), NotificationIcon::Success)->show();
            empezarInsertar(r.desde);
            return;
        }
        AvisoPopup::mostrar("Insertar en el editor", textoInsertar(totalIns_, antes, Mod::get()->getSettingValue<double>("guardar-cada")), "Cancelar", "Insertar",
                            [this](bool aceptar) { if (aceptar) empezarInsertar(0); });
    }

    void empezarInsertar(long desde) {
        cancelaIns_ = false;
        creados_.clear();
        if (!nivelIns_ || !ins_.iniciar(*nivelIns_, totalIns_, desde)) {
            const std::string motivo = nivelIns_ ? ins_.error : std::string("no hay nivel para insertar");
            diario::escribir("insercion rechazada: " + motivo);
            poner(("No se inserto nada: " + motivo).c_str(), 0);
            ponerFase(Fase::Listo);
            FLAlertLayer::create("Insercion cancelada", motivo, "OK")->show();
            return;
        }
        antesEditor_ = objetosEnEditor();
        ritmo_ = RitmoGuardado();
        ritmo_.cadaSeg = std::max(0.0, Mod::get()->getSettingValue<double>("guardar-cada"));
        guardados_ = fallosGuardado_ = 0;
        // si se sigue una insercion que quedo anotada en pleno trabajo, la memoria de esa nota es hasta donde llego el juego antes de cerrarse
        MarcaInsercion previa;
        const long techo = (desde > 0 && leerMarca(rutaDe("insercion.pendiente"), previa)) ? previa.ramKb : 0;
        medidor_.empezar(memProceso().huellaKb(), techo);
        if (techo > 0) diario::escribir("la vez anterior el juego se cerro con una huella de " + std::to_string(techo / 1024) + " MB");
        MarcaInsercion m;
        m.esperados = totalIns_;
        m.base = antesEditor_ >= 0 ? antesEditor_ - desde : -1;
        m.hechos = desde;
        escribirMarca(rutaDe("insercion.pendiente"), m);
        relojGuardado_.reiniciar();
        ultimoMs_ = 0;
        char g[48];
        if (ritmo_.cadaSeg > 0) std::snprintf(g, sizeof g, "guarda el nivel cada %.1f s", ritmo_.cadaSeg); else std::snprintf(g, sizeof g, "sin guardado automatico");
        diario::escribir("insercion: empieza con " + std::to_string(totalIns_) + " objetos (desde el " + std::to_string(desde) + "), el editor tiene " + std::to_string(antesEditor_) + "; " + g);
        texto_->setString(ritmo_.cadaSeg > 0
                              ? "Insertando por tandas. El nivel se guarda solo: si el juego se cierra, abre el editor y pulsa Continuar. Cancelar quita lo agregado en esta vez."
                              : "Insertando por tandas. El tamano de tanda se ajusta solo a lo que aguante el telefono. Cancelar quita lo agregado.");
        ponerFase(Fase::Insertando);
        this->schedule(schedule_selector(ShinyPopup::pasoInsertar), 0.f);
    }

    // deshace lo ya creado en el editor
    void quitarCreados() {
        for (auto& o : creados_) lel_->removeObject(o, true);
        creados_.clear();
    }

    // enCurso: se anota con la insercion corriendo, y con ella la huella de memoria de ese momento (si el juego se cierra, queda de pista).
    // Al parar a proposito no se anota: ahi el juego no se cerro por falta de memoria
    void guardarMarca(bool enCurso) {
        MarcaInsercion m;
        m.esperados = ins_.esperados;
        m.base = antesEditor_ >= 0 ? antesEditor_ - ins_.previos : -1;
        m.hechos = ins_.hechos();
        if (enCurso) m.ramKb = memProceso().huellaKb();
        escribirMarca(rutaDe("insercion.pendiente"), m);
    }

    // guarda el nivel del editor en el disco igual que "Guardar" del menu de pausa: el nivel abierto pasa a su registro y se escribe
    // el archivo de niveles creados. El progreso solo se anota despues de esto, asi lo anotado esta de verdad en el disco
    bool escribirNivelEnDisco() {
        const sc::Cronometro reloj;
        bool bien = false;
        if (lel_ && lel_->saveLevel()) {
            auto* niveles = LocalLevelManager::get();
            bien = niveles && niveles->save(false);
        }
        ritmo_.ultimoSeg = reloj.seg();
        relojGuardado_.reiniciar();
        if (bien) { guardados_++; return true; }
        fallosGuardado_++;
        diario::escribir("no se pudo guardar el nivel del editor en el disco (" + std::to_string(fallosGuardado_) + " fallos en esta insercion)");
        if (fallosGuardado_ == 1)
            Notification::create("No se pudo guardar el nivel: si el juego se cierra se pierde lo insertado", NotificationIcon::Warning, 4.f)->show();
        if (fallosGuardado_ >= 3) {
            ritmo_.cadaSeg = 0;
            diario::escribir("se deja de guardar solo tras 3 fallos");
        }
        return false;
    }

    bool guardarEnDisco(bool enCurso) {
        if (!escribirNivelEnDisco()) return false;
        guardarMarca(enCurso);
        return true;
    }

    // anotar el progreso: con guardado automatico se guarda el nivel antes; sin el (o si falla) queda solo la marca
    void guardarProgreso(bool enCurso) {
        if (ritmo_.cadaSeg > 0 && guardarEnDisco(enCurso)) return;
        guardarMarca(enCurso);
    }

    // quita lo creado en esta vez y deja el disco igual que la memoria. Lo de una insercion anterior se queda y la marca sigue
    // apuntando a ello, para poder continuar; si no habia nada anterior la marca se borra
    void deshacerEstaVez() {
        quitarCreados();
        if (guardados_ > 0) escribirNivelEnDisco();
        if (ins_.previos > 0) {
            MarcaInsercion m;
            m.esperados = ins_.esperados;
            m.base = antesEditor_ >= 0 ? antesEditor_ - ins_.previos : -1;
            m.hechos = ins_.previos;
            escribirMarca(rutaDe("insercion.pendiente"), m);
        } else {
            borrarMarca(rutaDe("insercion.pendiente"));
        }
    }

    // la memoria no da para seguir: se frena antes de que el sistema cierre el juego, se guarda lo hecho y se deja decidir.
    // Cada aviso que el usuario salta con "Seguir" no vuelve a salir en esta insercion
    void frenarPorMemoria(Freno f, long libreKb, long huellaKb) {
        this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
        guardarProgreso(false);
        DatosFreno d;
        d.hechos = ins_.hechos(); d.total = ins_.esperados; d.libreKb = libreKb; d.huellaKb = huellaKb; d.techoKb = medidor_.techoKb;
        d.kbPorObjeto = medidor_.kbPorObjeto(); d.faltaKb = medidor_.faltaKb(ins_.esperados - ins_.hechos());
        diario::escribir(std::string("insercion en pausa: ") + nombreFreno(f) + "; van " + std::to_string(d.hechos) + " de " + std::to_string(d.total));
        AvisoPopup::mostrar(tituloFreno(f), textoFreno(f, d), "Parar aqui", "Seguir",
                            [this, f](bool seguir) {
                                if (seguir) {
                                    medidor_.silenciar(f);
                                    diario::escribir("se sigue pese al aviso de memoria");
                                    this->schedule(schedule_selector(ShinyPopup::pasoInsertar), 0.f);
                                } else {
                                    pararInsercion(true);
                                }
                            });
    }

    // se deja lo ya insertado y se conserva la marca para poder continuar despues
    void pararInsercion(bool porMemoria = false) {
        creados_.clear();
        guardarProgreso(false);
        const long hechos = ins_.hechos(), total = ins_.esperados;
        diario::escribir("insercion detenida con " + std::to_string(hechos) + " de " + std::to_string(total));
        poner(("Insercion detenida: " + std::to_string(hechos) + " de " + std::to_string(total) + " objetos").c_str(), total > 0 ? double(hechos) / double(total) : 0);
        ponerFase(Fase::Listo);
        std::string t = "Se insertaron " + std::to_string(hechos) + " de " + std::to_string(total) + " objetos y se dejaron en el nivel. Guarda el nivel; cuando quieras, \"Continuar\" sigue desde ahi.";
        if (porMemoria)
            t += " Si el telefono ya no tiene margen, para el resto hace falta un nivel con menos objetos: baja el limite de objetos y genera de nuevo.";
        FLAlertLayer::create("Insercion detenida", t, "OK")->show();
    }

    // se inserta por tandas para no congelar el juego con un solo createObjectsFromString enorme.
    // Cada tanda se comprueba contra lo que devuelve el editor: si falta algo se detiene y se deshace todo lo de esta vez
    void pasoInsertar(float) {
        if (cancelaIns_) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            const long quitados = long(creados_.size());
            deshacerEstaVez();
            diario::escribir("insercion cancelada por el usuario; se quitaron " + std::to_string(quitados) + " objetos");
            if (ins_.previos > 0)
                poner(("Cancelado: se quitaron los de esta vez; los " + std::to_string(ins_.previos) + " anteriores siguen en el nivel (Continuar sigue desde ahi)").c_str(), 0);
            else
                poner("Insercion cancelada, se quitaron los objetos agregados", 0);
            ponerFase(Fase::Listo);
            return;
        }
        const long libre = sc::ramLibreKb();
        const long huella = memProceso().huellaKb();
        medidor_.anotar(huella, ins_.creados);
        const Freno freno = medidor_.revisar(libre, ins_.reservaKb(), ins_.esperados - ins_.hechos(), ins_.porTanda);
        if (freno != Freno::no) { frenarPorMemoria(freno, libre, huella); return; }

        char linea[240], kb[40] = "";
        if (medidor_.kbPorObjeto() > 0) std::snprintf(kb, sizeof kb, ", %.1f KB por objeto", medidor_.kbPorObjeto());
        std::snprintf(linea, sizeof linea, "tanda %d: pide %d (llevo %ld de %ld, la anterior tardo %.0f ms, el ultimo guardado %.0f ms%s)",
                      ins_.tandas + 1, ins_.porTanda, ins_.hechos(), ins_.esperados, ultimoMs_, ritmo_.ultimoSeg * 1000.0, kb);
        diario::escribir(linea);
        const sc::Cronometro reloj;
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
        ultimoMs_ = reloj.seg() * 1000.0;
        if (!ins_.aviso.empty()) { diario::escribir("aviso: " + ins_.aviso); ins_.aviso.clear(); }
        if (!bien) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            const std::string motivo = ins_.error;
            const long quitados = long(creados_.size());
            diario::escribir("la insercion fallo: " + motivo + "; se quitan " + std::to_string(quitados));
            deshacerEstaVez();
            poner(("La insercion fallo: " + motivo).c_str(), 0);
            ponerFase(Fase::Listo);
            std::string cola = "\n\nSe quitaron los " + std::to_string(quitados) + " objetos que si se habian creado en esta vez para no dejar el nivel a medias.";
            if (ins_.previos > 0) cola += " Los " + std::to_string(ins_.previos) + " de la insercion anterior siguen en el nivel y \"Continuar\" sigue desde ahi.";
            cola += " Guarda una copia, baja el limite de objetos e intenta de nuevo.";
            FLAlertLayer::create("La insercion no se completo", motivo + cola, "OK")->show();
            return;
        }
        ins_.ajustar(ultimoMs_);
        if (!ins_.fin && ritmo_.toca(relojGuardado_.seg())) {
            guardarEnDisco(true);
        } else if (ritmo_.cadaSeg <= 0 && relojGuardado_.seg() > 0.4) {
            guardarMarca(true);
            relojGuardado_.reiniciar();
        }
        if (ins_.fin) {
            this->unschedule(schedule_selector(ShinyPopup::pasoInsertar));
            const long total = ins_.hechos();
            const long despues = objetosEnEditor();
            std::string extra;
            // el conteo del propio editor sirve de segunda comprobacion; si no coincide se avisa, no se deshace
            if (antesEditor_ >= 0 && despues >= 0 && despues - antesEditor_ != ins_.creados) {
                extra = "\nAviso: el editor cuenta " + std::to_string(despues - antesEditor_) + " objetos nuevos y se crearon " + std::to_string(ins_.creados) + ".";
                diario::escribir("aviso: " + extra);
            }
            creados_.clear();
            // el ultimo guardado deja el nivel completo en el disco; la marca solo se borra si salio bien
            const bool guardaba = ritmo_.cadaSeg > 0;
            const bool guardado = !guardaba || escribirNivelEnDisco();
            if (guardado) borrarMarca(rutaDe("insercion.pendiente")); else guardarMarca(false);
            diario::escribir("insercion terminada: " + std::to_string(total) + " de " + std::to_string(ins_.esperados) + " objetos, " + std::to_string(ins_.tandas) + " tandas, " + std::to_string(guardados_) + " guardados" + (guardado ? "" : " (el ultimo fallo)"));
            if (guardaba && !guardado) extra += "\nNo se pudo guardar el nivel al final: guardalo tu desde el menu de pausa.";
            poner(("Insertado: " + std::to_string(total) + " de " + std::to_string(ins_.esperados) + " objetos" + extra).c_str(), 1);
            ponerFase(Fase::Listo);
            Notification::create("Nivel insertado (" + std::to_string(total) + " objetos)", NotificationIcon::Success)->show();
            return;
        }
        char b[120];
        std::snprintf(b, sizeof b, "Insertando %ld / %ld objetos (tanda de %d)", ins_.hechos(), ins_.esperados, ins_.porTanda);
        poner(b, ins_.esperados > 0 ? double(ins_.hechos()) / double(ins_.esperados) : 1.0);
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
        asegurarIndicador(this);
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
