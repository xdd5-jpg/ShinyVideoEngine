// ShinyCons Generator-levels: nucleo de conversion
// C++ puro, sin Geode, para poder probarlo aparte con g++/clang (tambien en termux)
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/resource.h>
#endif

namespace sc {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i64 = std::int64_t;

// ---------------------------------------------------------------- utilidades

inline u32 crc32(const void* d, size_t n, u32 prev = 0) {
    static const std::array<u32, 256> tabla = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    u32 c = ~prev;
    auto p = static_cast<const u8*>(d);
    for (size_t i = 0; i < n; i++) c = tabla[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

inline u64 fnv64(const void* d, size_t n, u64 h = 1469598103934665603ull) {
    auto p = static_cast<const u8*>(d);
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

struct Cronometro {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double seg() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
    void reiniciar() { t0 = std::chrono::steady_clock::now(); }
};

inline long picoRamKb() {
    long kb = 0;
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char l[256];
        while (std::fgets(l, sizeof l, f))
            if (!std::strncmp(l, "VmHWM:", 6)) { kb = std::atol(l + 6); break; }
        std::fclose(f);
    }
#if defined(__linux__) || defined(__ANDROID__)
    if (!kb) { rusage u{}; getrusage(RUSAGE_SELF, &u); kb = u.ru_maxrss; }
#endif
    return kb;
}

inline long ramLibreKb() {
    long kb = 0;
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char l[256];
        while (std::fgets(l, sizeof l, f))
            if (!std::strncmp(l, "MemAvailable:", 13)) { kb = std::atol(l + 13); break; }
        std::fclose(f);
    }
    return kb;
}

inline double cpuSeg() { return double(std::clock()) / CLOCKS_PER_SEC; }

template <class F>
void paraleloFor(int n, int hilos, F&& f) {
    if (hilos <= 1 || n <= 1) { for (int i = 0; i < n; i++) f(i); return; }
    std::atomic<int> sig{0};
    auto trabajo = [&] {
        for (;;) { int i = sig.fetch_add(1); if (i >= n) break; f(i); }
    };
    std::vector<std::thread> v;
    int h = std::min(hilos, n);
    for (int t = 1; t < h; t++) v.emplace_back(trabajo);
    trabajo();
    for (auto& t : v) t.join();
}

struct Rng {
    u64 s;
    explicit Rng(u64 semilla = 88172645463325252ull) : s(semilla ? semilla : 1) {}
    u64 next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    double unit() { return (next() >> 11) * (1.0 / 9007199254740992.0); }
    int rango(int n) { return int(next() % u64(n)); }
};

inline void anexarNum(std::string& s, double v) {
    char b[40];
    int n = std::snprintf(b, sizeof b, "%.3f", v);
    while (n > 0 && b[n - 1] == '0') n--;
    if (n > 0 && b[n - 1] == '.') n--;
    if (n == 0 || (n == 2 && b[0] == '-' && b[1] == '0')) { s += '0'; return; }
    s.append(b, n);
}

// ---------------------------------------------------------------- color (Oklab)

struct Lab { float L = 0, a = 0, b = 0; };
using Rgb = std::array<u8, 3>;

inline float linDe(u8 v) {
    static const std::array<float, 256> t = [] {
        std::array<float, 256> r{};
        for (int i = 0; i < 256; i++) {
            float c = i / 255.f;
            r[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return r;
    }();
    return t[v];
}

inline u8 aSrgb8(float l) {
    l = std::min(1.f, std::max(0.f, l));
    float c = l <= 0.0031308f ? 12.92f * l : 1.055f * std::pow(l, 1.f / 2.4f) - 0.055f;
    return u8(std::lround(std::min(1.f, std::max(0.f, c)) * 255.f));
}

inline Lab aLab(u8 R, u8 G, u8 B) {
    float r = linDe(R), g = linDe(G), b = linDe(B);
    float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
            1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

inline Rgb deLab(const Lab& c) {
    float l = c.L + 0.3963377774f * c.a + 0.2158037573f * c.b;
    float m = c.L - 0.1055613458f * c.a - 0.0638541728f * c.b;
    float s = c.L - 0.0894841775f * c.a - 1.2914855480f * c.b;
    l = l * l * l; m = m * m * m; s = s * s * s;
    return {aSrgb8(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s),
            aSrgb8(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
            aSrgb8(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s)};
}

inline float dist2(const Lab& p, const Lab& q) {
    float a = p.L - q.L, b = p.a - q.a, c = p.b - q.b;
    return a * a + b * b + c * c;
}
inline float dist(const Lab& p, const Lab& q) { return std::sqrt(dist2(p, q)); }

struct Paleta {
    std::vector<Lab> lab;
    std::vector<Rgb> rgb;
    int n() const { return int(lab.size()); }
    void poner(int i, const Rgb& c) { rgb[i] = c; lab[i] = aLab(c[0], c[1], c[2]); }
    int masCercano(const Lab& c, float* d2 = nullptr) const {
        int mejor = 0; float md = 1e9f;
        for (int i = 0; i < n(); i++) {
            float d = dist2(c, lab[i]);
            if (d < md) { md = d; mejor = i; }
        }
        if (d2) *d2 = md;
        return mejor;
    }
};

// vecino mas cercano de la paleta con los colores ordenados por L: desde la posicion de L se avanza hacia los dos lados y se
// corta cuando la diferencia de L sola ya pasa la mejor distancia (dist2 nunca es menor que su termino de L). El resultado es el
// de recorrer todos: la misma dist2 y, en empate, el indice menor
struct BuscaCercano {
    std::vector<float> L, a, b;
    std::vector<int> idx;
    explicit BuscaCercano(const Paleta& p) {
        const int n = p.n();
        std::vector<int> o;
        for (int i = 0; i < n; i++) o.push_back(i);
        std::sort(o.begin(), o.end(), [&](int x, int y) { return p.lab[size_t(x)].L < p.lab[size_t(y)].L || (p.lab[size_t(x)].L == p.lab[size_t(y)].L && x < y); });
        for (int i : o) { L.push_back(p.lab[size_t(i)].L); a.push_back(p.lab[size_t(i)].a); b.push_back(p.lab[size_t(i)].b); idx.push_back(i); }
    }
    int buscar(const Lab& c, float* d2 = nullptr) const {
        const int n = int(L.size());
        int hi = int(std::lower_bound(L.begin(), L.end(), c.L) - L.begin()), lo = hi - 1;
        int mejor = 0; float md = 1e9f;
        while (lo >= 0 || hi < n) {
            const float dlo = lo >= 0 ? c.L - L[size_t(lo)] : 1e9f, dhi = hi < n ? c.L - L[size_t(hi)] : 1e9f;
            const bool izq = lo >= 0 && (hi >= n || dlo * dlo <= dhi * dhi);
            const int k = izq ? lo-- : hi++;
            const float dl = izq ? dlo : dhi;
            if (dl * dl > md) break;
            const float d = dist2(c, Lab{L[size_t(k)], a[size_t(k)], b[size_t(k)]});
            if (d < md || (d == md && idx[size_t(k)] < mejor)) { md = d; mejor = idx[size_t(k)]; }
        }
        if (d2) *d2 = md;
        return mejor;
    }
};

// Lloyd con cotas de Hamerly: cada punto recuerda a que centro pertenecia y cuanto puede haberse alejado de el, asi que solo
// se miran los demas centros cuando el movimiento de los centros lo permite. La asignacion es la misma que recorriendo todos
// (el primer centro mas cercano, con los mismos float): la cota lleva un margen muy por encima del error de redondeo y,
// si no alcanza para descartar, el punto se recorre completo como antes
inline void asignarKMeans(const std::vector<Lab>& pts, const std::vector<float>& w, std::vector<Lab>& c, int vueltas) {
    const int n = int(pts.size()), k = int(c.size());
    const float margen = 3e-5f;
    std::vector<int> asg(n, 0);
    std::vector<float> sup(n, 0.f), inf(n, 0.f), mitad(k, 0.f), mov(k, 0.f);
    for (int it = 0; it < vueltas; it++) {
        const bool primera = it == 0;
        if (!primera) {
            for (int j = 0; j < k; j++) {
                float m = 1e9f;
                for (int q = 0; q < k; q++) if (q != j) m = std::min(m, dist2(c[j], c[q]));
                mitad[j] = k > 1 ? 0.5f * std::sqrt(m) : 1e9f;
            }
        }
        float mov1 = 0, mov2 = 0; int arg1 = -1;
        if (!primera)
            for (int j = 0; j < k; j++) {
                if (mov[j] > mov1) { mov2 = mov1; mov1 = mov[j]; arg1 = j; }
                else if (mov[j] > mov2) mov2 = mov[j];
            }
        std::vector<double> sL(k, 0), sa(k, 0), sb(k, 0), sw(k, 0);
        for (int i = 0; i < n; i++) {
            int m = asg[i];
            bool completo = primera;
            if (!primera) {
                sup[i] += mov[m];
                inf[i] -= (m == arg1) ? mov2 : mov1;
                const float tope = std::max(inf[i], mitad[m]);
                if (sup[i] + margen >= tope) {
                    sup[i] = std::sqrt(dist2(pts[i], c[m]));
                    completo = sup[i] + margen >= tope;
                }
            }
            if (completo) {
                float md = 1e9f, md2 = 1e9f; m = 0;
                for (int j = 0; j < k; j++) {
                    float d = dist2(pts[i], c[j]);
                    if (d < md) { md2 = md; md = d; m = j; }
                    else if (d < md2) md2 = d;
                }
                sup[i] = std::sqrt(md);
                inf[i] = std::sqrt(md2);
                asg[i] = m;
            }
            sL[m] += double(pts[i].L) * w[i]; sa[m] += double(pts[i].a) * w[i]; sb[m] += double(pts[i].b) * w[i]; sw[m] += w[i];
        }
        float mayor = 0;
        for (int j = 0; j < k; j++) {
            mov[j] = 0;
            if (sw[j] <= 0) continue;
            Lab nuevo{float(sL[j] / sw[j]), float(sa[j] / sw[j]), float(sb[j] / sw[j])};
            const float d2 = dist2(nuevo, c[j]);
            mayor = std::max(mayor, d2);
            mov[j] = std::sqrt(d2);
            c[j] = nuevo;
        }
        if (mayor < 1e-8f) break;
    }
}

// k-means en Oklab con semillas tipo k-means++ (semilla fija: el resultado es reproducible)
inline Paleta armarPaleta(const std::vector<Lab>& ptsIn, const std::vector<float>& wIn, int k, u64 semilla = 7) {
    Paleta out;
    if (ptsIn.empty()) { out.lab.push_back({}); out.rgb.push_back({0, 0, 0}); return out; }
    std::vector<Lab> pts; std::vector<float> w;
    size_t paso = std::max<size_t>(1, ptsIn.size() / 40000);
    for (size_t i = 0; i < ptsIn.size(); i += paso) { pts.push_back(ptsIn[i]); w.push_back(wIn[i]); }
    int n = int(pts.size());
    k = std::max(1, std::min(k, n));
    Rng rng(semilla);
    std::vector<Lab> c;
    std::vector<float> dmin(n, 1e9f);
    {
        double tot = 0; for (float x : w) tot += x;
        double r = rng.unit() * tot, acc = 0; int p = 0;
        for (int i = 0; i < n; i++) { acc += w[i]; if (acc >= r) { p = i; break; } }
        c.push_back(pts[p]);
    }
    while (int(c.size()) < k) {
        double tot = 0;
        for (int i = 0; i < n; i++) {
            dmin[i] = std::min(dmin[i], dist2(pts[i], c.back()));
            tot += double(dmin[i]) * w[i];
        }
        if (tot <= 1e-12) break;
        double r = rng.unit() * tot, acc = 0; int p = n - 1;
        for (int i = 0; i < n; i++) { acc += double(dmin[i]) * w[i]; if (acc >= r) { p = i; break; } }
        c.push_back(pts[p]);
    }
    k = int(c.size());
    asignarKMeans(pts, w, c, 14);
    // a 8 bits, y el lab se recalcula del rgb: lo que se ve es exactamente lo que se mide
    for (int j = 0; j < k; j++) {
        Rgb q = deLab(c[j]);
        bool dup = false;
        for (auto& e : out.rgb) if (e == q) { dup = true; break; }
        if (dup) continue;
        out.rgb.push_back(q);
        out.lab.push_back(aLab(q[0], q[1], q[2]));
    }
    return out;
}

// ---------------------------------------------------------------- redimensionado por area

struct Tap { int i; float w; };

inline void armarTaps(std::vector<std::vector<Tap>>& t, int orig, int dest) {
    t.assign(dest, {});
    double esc = double(orig) / dest;
    for (int d = 0; d < dest; d++) {
        double a = d * esc, b = (d + 1) * esc;
        for (int s = int(std::floor(a)); s < int(std::ceil(b)) && s < orig; s++) {
            double ov = std::min(b, double(s + 1)) - std::max(a, double(s));
            if (ov > 1e-9) t[d].push_back({s, float(ov / esc)});
        }
    }
}

// promedia por area en luz lineal; lo transparente se mezcla con el color de fondo antes de promediar
inline void reducirRgba(const u8* px, int sw, int sh, int dw, int dh, const Rgb& fondo, u8* out) {
    std::vector<std::vector<Tap>> tx, ty;
    armarTaps(tx, sw, dw); armarTaps(ty, sh, dh);
    float fl[3] = {linDe(fondo[0]), linDe(fondo[1]), linDe(fondo[2])};
    std::vector<float> tmp(size_t(dw) * sh * 3);
    for (int y = 0; y < sh; y++) {
        const u8* fila = px + size_t(y) * sw * 4;
        for (int x = 0; x < dw; x++) {
            float acc[3] = {0, 0, 0};
            for (auto& t : tx[x]) {
                const u8* p = fila + size_t(t.i) * 4;
                float a = p[3] / 255.f;
                for (int c = 0; c < 3; c++) acc[c] += t.w * (linDe(p[c]) * a + fl[c] * (1 - a));
            }
            float* o = &tmp[(size_t(y) * dw + x) * 3];
            o[0] = acc[0]; o[1] = acc[1]; o[2] = acc[2];
        }
    }
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            float acc[3] = {0, 0, 0};
            for (auto& t : ty[y]) {
                const float* p = &tmp[(size_t(t.i) * dw + x) * 3];
                acc[0] += t.w * p[0]; acc[1] += t.w * p[1]; acc[2] += t.w * p[2];
            }
            u8* o = out + (size_t(y) * dw + x) * 3;
            o[0] = aSrgb8(acc[0]); o[1] = aSrgb8(acc[1]); o[2] = aSrgb8(acc[2]);
        }
}

// ---------------------------------------------------------------- decodificador GIF (propio)

using SumideroRgba = std::function<void(const u8* rgba, int w, int h, i64 ptsUs, i64 durUs)>;

inline bool lzwGif(int minBits, const std::vector<u8>& in, std::vector<u8>& out, size_t esperado) {
    if (minBits < 1 || minBits > 11) return false;
    const int clear = 1 << minBits, eoi = clear + 1;
    std::array<u16, 4096> prefijo{};
    std::array<u8, 4096> sufijo{};
    std::array<u8, 4097> pila{};
    int tam = minBits + 1, sig = eoi + 1, prev = -1;
    u8 primero = 0;
    u32 buf = 0; int nb = 0; size_t pos = 0;
    out.clear(); out.reserve(esperado);
    while (out.size() < esperado) {
        while (nb < tam && pos < in.size()) { buf |= u32(in[pos++]) << nb; nb += 8; }
        if (nb < tam) break;
        int code = int(buf & ((1u << tam) - 1));
        buf >>= tam; nb -= tam;
        if (code == clear) { tam = minBits + 1; sig = eoi + 1; prev = -1; continue; }
        if (code == eoi) break;
        if (prev < 0) {
            if (code >= clear) return false;
            out.push_back(u8(code)); prev = code; primero = u8(code);
            continue;
        }
        int cur = code, sp = 0;
        if (code >= sig) {
            if (code > sig) return false;
            pila[sp++] = primero; cur = prev;
        }
        while (cur >= clear) {
            if (cur >= 4096 || sp >= 4096) return false;
            pila[sp++] = sufijo[cur]; cur = prefijo[cur];
        }
        primero = u8(cur); pila[sp++] = primero;
        while (sp > 0 && out.size() < esperado) out.push_back(pila[--sp]);
        if (sig < 4096) {
            prefijo[sig] = u16(prev); sufijo[sig] = primero; sig++;
            if (sig == (1 << tam) && tam < 12) tam++;
        }
        prev = code;
    }
    return true;
}

// Devuelve true solo si el archivo esta completo: todos los bloques enteros y la marca de fin (0x3B) al final.
// Si se corta o hay datos danados devuelve false y deja en err que paso y cuantos cuadros se alcanzaron a leer;
// esos cuadros ya se entregaron al sumidero, pero quien llama no debe tratarlos como el video completo.
// cancelar se mira entre cuadros y devuelve false con err = "cancelado"; avance recibe la fraccion de bytes leidos
inline bool decodificarGif(const u8* d, size_t n, const SumideroRgba& salida, std::string& err, int* leidos = nullptr,
                           const std::atomic<bool>* cancelar = nullptr, const std::function<void(double)>& avance = nullptr) {
    int nFrames = 0;
    auto falla = [&](const std::string& m) {
        err = m;
        if (nFrames > 0) err += " (se leyeron " + std::to_string(nFrames) + (nFrames == 1 ? " cuadro)" : " cuadros)");
        if (leidos) *leidos = nFrames;
        return false;
    };
    if (leidos) *leidos = 0;
    if (n < 13 || std::memcmp(d, "GIF8", 4) != 0 || (d[4] != '7' && d[4] != '9') || d[5] != 'a') return falla("no parece un GIF");
    int sw = d[6] | (d[7] << 8), sh = d[8] | (d[9] << 8);
    if (sw <= 0 || sh <= 0 || size_t(sw) * sh > 64u * 1024 * 1024) return falla("tamano de GIF invalido");
    u8 emp = d[10];
    size_t i = 13;
    std::vector<u8> gct;
    if (emp & 0x80) {
        size_t sz = size_t(3) << ((emp & 7) + 1);
        if (i + sz > n) return falla("GIF truncado (paleta global)");
        gct.assign(d + i, d + i + sz); i += sz;
    }
    std::vector<u8> lienzo(size_t(sw) * sh * 4, 0), guardado;
    int disposal = 0, transp = -1, delayCs = 10;
    i64 t = 0;
    auto saltarSub = [&] {
        while (i < n) { u8 l = d[i++]; if (!l) return true; i += l; }
        return false;
    };
    bool fin = false;
    while (!fin) {
        if (cancelar && cancelar->load()) return falla("cancelado");
        if (avance && n) avance(double(i) / double(n));
        if (i >= n) return falla("GIF truncado: el archivo termina sin la marca de fin, la descarga o la copia se cortaron");
        u8 b = d[i++];
        if (b == 0x3B) { fin = true; break; }
        if (b == 0x21) {
            if (i >= n) return falla("GIF truncado (extension)");
            u8 et = d[i++];
            if (et == 0xF9 && i + 5 < n && d[i] >= 4) {
                u8 pk = d[i + 1];
                disposal = (pk >> 2) & 7;
                transp = (pk & 1) ? d[i + 4] : -1;
                delayCs = d[i + 2] | (d[i + 3] << 8);
            }
            if (!saltarSub()) return falla("GIF truncado (extension)");
            continue;
        }
        if (b != 0x2C) return falla("GIF danado: bloque desconocido");
        if (i + 9 > n) return falla("GIF truncado (descriptor de cuadro)");
        int fx = d[i] | (d[i + 1] << 8), fy = d[i + 2] | (d[i + 3] << 8);
        int fw = d[i + 4] | (d[i + 5] << 8), fh = d[i + 6] | (d[i + 7] << 8);
        u8 pk = d[i + 8]; i += 9;
        if (size_t(fw) * fh > 64u * 1024 * 1024) return falla("GIF danado: cuadro de tamano invalido");
        std::vector<u8> lct;
        if (pk & 0x80) {
            size_t sz = size_t(3) << ((pk & 7) + 1);
            if (i + sz > n) return falla("GIF truncado (paleta local)");
            lct.assign(d + i, d + i + sz); i += sz;
        }
        const std::vector<u8>& pal = lct.empty() ? gct : lct;
        if (i >= n) return falla("GIF truncado (codigo LZW)");
        int minBits = d[i++];
        std::vector<u8> datos;
        for (;;) {
            if (i >= n) return falla("GIF truncado (datos del cuadro " + std::to_string(nFrames + 1) + ")");
            u8 l = d[i++];
            if (!l) break;
            if (i + l > n) return falla("GIF truncado (datos del cuadro " + std::to_string(nFrames + 1) + ")");
            datos.insert(datos.end(), d + i, d + i + l); i += l;
        }
        std::vector<u8> idx;
        if (!lzwGif(minBits, datos, idx, size_t(fw) * fh) || idx.size() < size_t(fw) * fh)
            return falla("GIF danado: datos LZW incompletos en el cuadro " + std::to_string(nFrames + 1));
        if (disposal == 3) guardado = lienzo;
        auto filaReal = [&](int r) {
            if (!(pk & 0x40)) return r;
            static const int ini[4] = {0, 4, 2, 1}, st[4] = {8, 8, 4, 2};
            int cont = 0;
            for (int p = 0; p < 4; p++) {
                int n2 = fh > ini[p] ? (fh - ini[p] + st[p] - 1) / st[p] : 0;
                if (r < cont + n2) return ini[p] + (r - cont) * st[p];
                cont += n2;
            }
            return r;
        };
        for (int r = 0; r < fh; r++) {
            int y = fy + filaReal(r);
            if (y < 0 || y >= sh) continue;
            for (int x = 0; x < fw; x++) {
                int X = fx + x;
                if (X < 0 || X >= sw) continue;
                int c = idx[size_t(r) * fw + x];
                if (c == transp) continue;
                if (size_t(c) * 3 + 2 >= pal.size()) continue;
                u8* o = &lienzo[(size_t(y) * sw + X) * 4];
                o[0] = pal[c * 3]; o[1] = pal[c * 3 + 1]; o[2] = pal[c * 3 + 2]; o[3] = 255;
            }
        }
        // los navegadores tratan 0 y 1 centesimas como 10
        int cs = delayCs <= 1 ? 10 : delayCs;
        i64 dur = i64(cs) * 10000;
        salida(lienzo.data(), sw, sh, t, dur);
        t += dur; nFrames++;
        if (disposal == 2) {
            for (int y = std::max(0, fy); y < std::min(sh, fy + fh); y++)
                for (int x = std::max(0, fx); x < std::min(sw, fx + fw); x++)
                    std::memset(&lienzo[(size_t(y) * sw + x) * 4], 0, 4);
        } else if (disposal == 3 && !guardado.empty()) {
            lienzo = guardado;
        }
        disposal = 0; transp = -1; delayCs = 10;
    }
    if (leidos) *leidos = nFrames;
    if (!nFrames) return falla("el GIF no tiene cuadros");
    return true;
}

// ---------------------------------------------------------------- cola de cuadros ya reducidos

struct InfoFuente {
    int ancho = 0, alto = 0;
    int nEntrada = 0, nDuplicados = 0, nGuardados = 0;
    i64 duracionUs = 0;
    double fpsMedio = 0, fpsMediana = 0, fpsMin = 0, fpsMax = 0;
    bool vfr = false;
};

// guarda los cuadros reducidos a la rejilla de trabajo (RGB8). en memoria, o en archivo para videos largos
class Cola {
public:
    int W = 0, H = 0;
    std::vector<i64> pts;
    i64 finUs = 0;

    void abrirMemoria(int w, int h) { W = w; H = h; mem_.clear(); pts.clear(); finUs = 0; archivo_ = nullptr; }

    bool abrirArchivo(const std::string& ruta, int w, int h) {
        W = w; H = h; pts.clear(); finUs = 0; mem_.clear();
        archivo_ = std::fopen(ruta.c_str(), "w+b");
        return archivo_ != nullptr;
    }
    ~Cola() { if (archivo_) std::fclose(archivo_); }

    size_t bytesCuadro() const { return size_t(W) * H * 3; }
    int n() const { return int(pts.size()); }

    void anadir(const u8* rgb, i64 t) {
        if (archivo_) {
            std::fseek(archivo_, 0, SEEK_END);
            std::fwrite(rgb, 1, bytesCuadro(), archivo_);
        } else {
            mem_.insert(mem_.end(), rgb, rgb + bytesCuadro());
        }
        pts.push_back(t);
    }
    void leer(int i, u8* dst) const {
        if (archivo_) {
            std::lock_guard<std::mutex> g(mx_);
            std::fseek(archivo_, long(size_t(i) * bytesCuadro()), SEEK_SET);
            if (std::fread(dst, 1, bytesCuadro(), archivo_) != bytesCuadro()) std::memset(dst, 0, bytesCuadro());
        } else {
            std::memcpy(dst, &mem_[size_t(i) * bytesCuadro()], bytesCuadro());
        }
    }
    const u8* ptr(int i) const { return archivo_ ? nullptr : &mem_[size_t(i) * bytesCuadro()]; }
    i64 finDe(int i) const { return i + 1 < n() ? pts[i + 1] : finUs; }
    size_t bytesMemoria() const { return mem_.size(); }

private:
    std::vector<u8> mem_;
    mutable std::mutex mx_;
    mutable std::FILE* archivo_ = nullptr;
};

// recibe cuadros crudos del decodificador, los reduce, quita repetidos y aplica el tope de fps
class Entrada {
public:
    Entrada(Cola& c, int W, int H, double fpsTope, Rgb fondo = {0, 0, 0})
        : cola_(c), W_(W), H_(H), tope_(fpsTope), fondo_(fondo), actual_(size_t(W) * H * 3), ultimo_(size_t(W) * H * 3) {}

    void rgba(const u8* px, int w, int h, i64 pts, i64 dur) {
        if (info_.ancho == 0) { info_.ancho = w; info_.alto = h; t0_ = pts; }
        info_.nEntrada++;
        if (haPrevio_) dts_.push_back(double(pts - ultimoPts_));
        i64 dt = haPrevio_ ? pts - ultimoPts_ : 0;
        haPrevio_ = true; ultimoPts_ = pts;
        finFuente_ = std::max(finFuente_, pts + std::max<i64>(dur, 1));
        // acumulador de fps: deja pasar como mucho `tope` cuadros por segundo respetando los tiempos reales
        if (tope_ > 0 && cola_.n() > 0) {
            acc_ = std::min(acc_ + double(dt) * 1e-6 * tope_, 1.5);
            if (acc_ < 0.999) return;
        }
        reducirRgba(px, w, h, W_, H_, fondo_, actual_.data());
        if (cola_.n() > 0 && std::memcmp(actual_.data(), ultimo_.data(), actual_.size()) == 0) {
            info_.nDuplicados++;
            return;
        }
        if (tope_ > 0 && cola_.n() > 0) acc_ -= 1.0;
        cola_.anadir(actual_.data(), pts - t0_);
        std::swap(actual_, ultimo_);
    }

    InfoFuente cerrar() {
        cola_.finUs = finFuente_ - t0_;
        info_.duracionUs = cola_.finUs;
        info_.nGuardados = cola_.n();
        if (!dts_.empty()) {
            std::vector<double> o = dts_;
            std::sort(o.begin(), o.end());
            double med = o[o.size() / 2];
            double p5 = o[size_t(o.size() * 0.05)], p95 = o[std::min(o.size() - 1, size_t(o.size() * 0.95))];
            double suma = 0; for (double x : o) suma += x;
            info_.fpsMediana = med > 0 ? 1e6 / med : 0;
            info_.fpsMedio = suma > 0 ? 1e6 * o.size() / suma : 0;
            info_.fpsMax = o.front() > 0 ? 1e6 / o.front() : 0;
            info_.fpsMin = o.back() > 0 ? 1e6 / o.back() : 0;
            info_.vfr = p5 > 0 && p95 / p5 > 1.25;
        }
        return info_;
    }

private:
    Cola& cola_;
    int W_, H_;
    double tope_;
    Rgb fondo_;
    std::vector<u8> actual_, ultimo_;
    InfoFuente info_;
    std::vector<double> dts_;
    i64 ultimoPts_ = 0, t0_ = 0, finFuente_ = 0;
    bool haPrevio_ = false;
    double acc_ = 0;
};

// ---------------------------------------------------------------- ajustes y perfiles

enum class Perfil { Baja, Media, Alta, Ultra };

inline const char* nombrePerfil(Perfil p) {
    switch (p) {
        case Perfil::Baja: return "Baja";
        case Perfil::Media: return "Media";
        case Perfil::Alta: return "Alta";
        default: return "Ultra";
    }
}

// lo que elige el usuario. MAX no es un quinto nivel: es cuanto esfuerzo de busqueda se gasta
// para llegar al mismo objetivo del perfil con menos objetos
struct Ajustes {
    Perfil perfil = Perfil::Media;
    bool max = false;
    int fps = 0;             // 0 = auto, o 12 / 24 / 30 / 60
    int ladoLargo = 0;       // 0 = el del perfil
    int colores = 0;         // 0 = el del perfil
    long presupuesto = 80000;
    int iteraciones = -1;    // -1 = el del perfil
    Rgb fondo{0, 0, 0};
    double escalaLambda = 1.0;
    double escalaTol = 1.0;
    double escalaHys = 1.0;
    int hilos = 0;           // 0 = automatico
    // true cuando el usuario fijo a mano resolucion, fps o colores: no se recorta nada por cuenta propia y, si no cabe en el
    // presupuesto, el resultado dice cuantos objetos hacen falta (Resultado::necesarios) para que el usuario decida
    bool fijarManual = false;
};

struct Param {
    int gw = 0, gh = 0;
    double celda = 3.0;      // unidades de GD por celda
    int colores = 24;
    double fpsTope = 12;
    float hys = 0.03f;       // cuanto mejor tiene que ser otro color para que la celda cambie
    float tolCubre = 0.02f;  // cuanto peor que el mejor color puede ser el de un rectangulo
    double lambda = 0.1;     // ganancia minima de error por objeto
    double tau = 0.5;        // segundos: la exigencia baja cuanto mas vieja es la imagen en pantalla
    double wTrig = 2.0;
    int maxCapas = 800;
    double visMult = 4.0;
    int iteraciones = 1;
    bool max = false;
    int hilos = 1;
};

struct PerfilTabla {
    int lado, colores;
    double fps;
    float hys, tol;
    double lambda;
    int iter;
};

inline PerfilTabla tablaPerfil(Perfil p) {
    switch (p) {
        case Perfil::Baja: return {64, 12, 8, 0.050f, 0.040f, 0.30, 0};
        case Perfil::Media: return {96, 20, 12, 0.035f, 0.025f, 0.12, 1};
        case Perfil::Alta: return {128, 48, 30, 0.025f, 0.015f, 0.05, 2};
        default: return {192, 96, 60, 0.018f, 0.008f, 0.02, 3};
    }
}

// MAX es un modo aparte y no se apoya en la tabla de Ultra: rejilla mas fina, mas colores, tolerancias mas
// estrechas y el fps de la fuente. La exigencia por objeto es solo el punto de partida: el motor la ajusta
// para llenar el presupuesto
inline PerfilTabla tablaMax() { return {320, 192, 120, 0.014f, 0.006f, 0.008, 4}; }

inline int hilosDisponibles(int pedido) {
    if (pedido > 0) return pedido;
    unsigned h = std::thread::hardware_concurrency();
    return h > 1 ? int(h) - 1 : 1;   // deja un nucleo libre para el juego
}

// la rejilla tiene el area de una 16:9 de lado largo `lado`; asi un video vertical no pierde celdas
inline void rejillaPara(int sw, int sh, int lado, int& gw, int& gh) {
    double ar = double(std::max(1, sw)) / std::max(1, sh);
    double celdas = double(lado) * lado * 9.0 / 16.0;
    gw = std::max(2, int(std::lround(std::sqrt(celdas * ar))));
    gh = std::max(2, int(std::lround(celdas / gw)));
}

inline Param paramDe(const Ajustes& a, int srcW, int srcH) {
    PerfilTabla t = a.max ? tablaMax() : tablaPerfil(a.perfil);
    Param p;
    // MAX no sube la rejilla por encima de la fuente: no hay detalle que ganar
    int lado = a.ladoLargo > 0 ? a.ladoLargo : t.lado;
    if (a.max && a.ladoLargo <= 0 && srcW > 0 && srcH > 0) lado = std::max(96, std::min(lado, std::max(srcW, srcH)));
    rejillaPara(srcW, srcH, lado, p.gw, p.gh);
    p.celda = std::min(560.0 / p.gw, 312.0 / p.gh);
    p.colores = a.colores > 0 ? a.colores : t.colores;
    p.fpsTope = a.fps > 0 ? a.fps : t.fps;
    p.hys = float(t.hys * a.escalaHys); p.tolCubre = float(t.tol * a.escalaTol);
    p.lambda = t.lambda * a.escalaLambda;
    p.iteraciones = a.iteraciones >= 0 ? a.iteraciones : t.iter;
    p.max = a.max;
    p.hilos = hilosDisponibles(a.hilos);
    return p;
}

// ---------------------------------------------------------------- analisis previo

struct Analisis {
    std::vector<float> cambio;     // diferencia media con el cuadro anterior (0..1)
    std::vector<float> fraccion;   // fraccion de celdas que cambian de verdad
    std::vector<u8> corte;         // 1 si es un corte de escena
    double estatico = 0;           // proporcion de cuadros casi identicos al anterior
    double energia = 0;            // cambio medio
    int nCortes = 0;
};

// prog recibe la fraccion hecha y devuelve false si hay que parar (cancelacion)
inline Analisis analizar(const Cola& c, const std::vector<int>& sel, int hilos = 1, const std::function<bool(double)>& prog = nullptr) {
    Analisis a;
    int n = int(sel.size());
    a.cambio.assign(n, 0); a.fraccion.assign(n, 0); a.corte.assign(n, 0);
    size_t bc = c.bytesCuadro();
    std::atomic<int> hechos{0};
    std::atomic<bool> parar{false};
    paraleloFor(n - 1, hilos, [&](int k) {
        if (parar) return;
        int i = k + 1;
        std::vector<u8> A(bc), B(bc);
        c.leer(sel[i - 1], A.data()); c.leer(sel[i], B.data());
        double suma = 0; size_t cam = 0, cel = bc / 3;
        for (size_t j = 0; j < cel; j++) {
            int d = std::abs(int(A[j * 3]) - B[j * 3]) + std::abs(int(A[j * 3 + 1]) - B[j * 3 + 1]) + std::abs(int(A[j * 3 + 2]) - B[j * 3 + 2]);
            suma += d; if (d > 3 * 38) cam++;
        }
        a.cambio[i] = float(suma / (cel * 3 * 255.0));
        a.fraccion[i] = float(double(cam) / cel);
        if (prog) {
            const int h = ++hechos;
            if (h % 8 == 0 && !prog(double(h) / std::max(1, n - 1))) parar = true;
        }
    });
    int quietos = 0; double s = 0;
    for (int i = 1; i < n; i++) {
        if (a.fraccion[i] >= 0.65f && a.cambio[i] > 0.12f) { a.corte[i] = 1; a.nCortes++; }
        if (a.cambio[i] < 0.002f) quietos++;
        s += a.cambio[i];
    }
    a.estatico = n > 1 ? double(quietos) / (n - 1) : 1.0;
    a.energia = n > 1 ? s / (n - 1) : 0;
    return a;
}

// ---------------------------------------------------------------- cuadro de trabajo (rgb + oklab + importancia)

struct Cuadro {
    std::vector<u8> rgb;
    std::vector<Lab> lab;
    std::vector<float> w;
};

inline void cargarCuadro(const Cola& c, int idx, Cuadro& d, const Cuadro* previo) {
    int W = c.W, H = c.H;
    size_t n = size_t(W) * H;
    d.rgb.resize(n * 3); d.lab.resize(n); d.w.resize(n);
    c.leer(idx, d.rgb.data());
    bool reuso = previo && previo->lab.size() == n;
    for (size_t i = 0; i < n; i++) {
        const u8* p = &d.rgb[i * 3];
        if (reuso && std::memcmp(p, &previo->rgb[i * 3], 3) == 0) d.lab[i] = previo->lab[i];
        else d.lab[i] = aLab(p[0], p[1], p[2]);
    }
    // importancia: bordes y color saturado pesan mas que las zonas lisas
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            size_t i = size_t(y) * W + x;
            const Lab& l0 = d.lab[y * W + std::max(0, x - 1)];
            const Lab& l1 = d.lab[y * W + std::min(W - 1, x + 1)];
            const Lab& l2 = d.lab[std::max(0, y - 1) * W + x];
            const Lab& l3 = d.lab[std::min(H - 1, y + 1) * W + x];
            float g = std::fabs(l1.L - l0.L) + std::fabs(l3.L - l2.L);
            float ch = std::sqrt(d.lab[i].a * d.lab[i].a + d.lab[i].b * d.lab[i].b);
            d.w[i] = 1.f + 3.f * std::min(1.f, g / 0.12f) + std::min(1.f, ch / 0.25f);
        }
}

// ---------------------------------------------------------------- empaquetado en rectangulos

struct Rect { int x, y, w, h; u8 idx; int z; };

struct EntradaPack {
    int W, H;
    const u8* tgt;       // indice objetivo por celda
    const u8* need;      // 1 si la celda hay que corregirla
    const u8* lienzo;    // lo que se ve ahora (255 = nada)
    const Lab* T;        // color real de la celda
    const float* lim2;   // (mejor distancia + tolerancia)^2 para esa celda
    const float* libre2 = nullptr;   // para celdas que no hace falta tocar: cuanto peor pueden quedar (casi nada)
    const Paleta* pal;
};

// cubre con rectangulos de un solo color todas las celdas `need`. un rectangulo puede incluir celdas
// que no hacia falta tocar mientras ese color les valga. devuelve los rectangulos en orden de dibujo
inline std::vector<Rect> empaquetar(const EntradaPack& e, bool transpuesto, std::vector<u8>* lienzoOut) {
    const int W = e.W, H = e.H;
    const int ancho = transpuesto ? H : W, alto = transpuesto ? W : H;
    const int sx = transpuesto ? W : 1, sy = transpuesto ? 1 : W;
    std::vector<u8> cov(size_t(W) * H, 0);
    auto puede = [&](int cel, int c) {
        if (e.tgt[cel] == c) return true;
        if (!e.need[cel]) {
            if (e.lienzo[cel] == c) return true;
            return e.libre2 && dist2(e.pal->lab[c], e.T[cel]) <= e.libre2[cel];
        }
        return dist2(e.pal->lab[c], e.T[cel]) <= e.lim2[cel];
    };
    std::vector<Rect> out;
    std::vector<int> cnt;
    for (int y = 0; y < alto; y++)
        for (int x = 0; x < ancho; x++) {
            int i0 = x * sx + y * sy;
            if (!e.need[i0] || cov[i0]) continue;
            int c = e.tgt[i0];
            int runMin = ancho - x, mejorG = 0, mejorW = 1, mejorH = 1;
            cnt.clear();
            for (int h = 1; y + h - 1 < alto; h++) {
                int yy = y + h - 1, r = 0;
                while (r < runMin && puede((x + r) * sx + yy * sy, c)) r++;
                if (r == 0) break;
                bool achico = r < runMin;
                runMin = r;
                if (achico) {
                    for (int k = 0; k < int(cnt.size()); k++) {
                        int q = 0;
                        for (int j = 0; j < runMin; j++) { int cel = (x + j) * sx + (y + k) * sy; q += e.need[cel] && !cov[cel]; }
                        cnt[k] = q;
                    }
                }
                int q = 0;
                for (int j = 0; j < runMin; j++) { int cel = (x + j) * sx + yy * sy; q += e.need[cel] && !cov[cel]; }
                cnt.push_back(q);
                int g = 0; for (int v : cnt) g += v;
                if (g > mejorG || (g == mejorG && runMin * h > mejorW * mejorH)) { mejorG = g; mejorW = runMin; mejorH = h; }
            }
            for (int yy = y; yy < y + mejorH; yy++)
                for (int xx = x; xx < x + mejorW; xx++) cov[xx * sx + yy * sy] = 1;
            Rect r = transpuesto ? Rect{y, x, mejorH, mejorW, u8(c), 0} : Rect{x, y, mejorW, mejorH, u8(c), 0};
            out.push_back(r);
        }
    if (lienzoOut) {
        lienzoOut->assign(e.lienzo, e.lienzo + size_t(W) * H);
        for (auto& r : out)
            for (int y = r.y; y < r.y + r.h; y++)
                for (int x = r.x; x < r.x + r.w; x++) (*lienzoOut)[size_t(y) * W + x] = r.idx;
    }
    return out;
}

// ---------------------------------------------------------------- plan

struct CambioPaleta { u8 idx; Rgb rgb; };

struct Capa {
    i64 tUs = 0;
    int cuadro = 0;                 // posicion en la seleccion
    std::vector<Rect> rects;
    std::vector<CambioPaleta> pal;
};

struct Trozo {
    int ini = 0, fin = 0;           // posiciones en la seleccion [ini, fin)
    i64 tUs = 0;
    std::vector<Rgb> palIni;
    std::vector<Rect> clave;
    std::vector<Capa> capas;
    long objetos = 0, disparadores = 0;
    double gananciaTotal = 0;
    int omitidas = 0;               // cuadros no aplicados porque no valian lo que costaban
};

struct Plan {
    Param p;
    std::vector<Trozo> trozos;
    std::vector<int> sel;
    long objetos() const { long n = 0; for (auto& t : trozos) n += t.objetos + t.disparadores; return n; }
    long disparadores() const { long n = 0; for (auto& t : trozos) n += t.disparadores; return n; }
    long capasTotal() const { long n = 0; for (auto& t : trozos) n += long(t.capas.size()); return n; }
};

// ---------------------------------------------------------------- planificador temporal

class Planificador {
public:
    Planificador(const Cola& c, const std::vector<int>& sel, const Param& p, const Analisis& an)
        : c_(c), sel_(sel), p_(p), an_(an), W_(c.W), H_(c.H), N_(size_t(c.W) * c.H) {}

    // planea un trozo empezando en la posicion `a` y sin pasar de `tope0`. con `exacto` termina justo en tope0
    // (se usa para rehacer un trozo sin mover a los demas)
    Trozo planearTrozo(int a, int tope0 = -1, bool exacto = false) {
        Trozo t;
        t.ini = a;
        t.tUs = c_.pts[sel_[a]];
        const int n = int(sel_.size());
        const int tope = tope0 > 0 ? std::min(tope0, n) : n;

        // paleta del trozo: se arma con cuadros repartidos en los proximos ~4 s (o hasta el siguiente corte)
        int finVent = tope;
        for (int b = a + 1; b < tope; b++)
            if (an_.corte[b] || c_.pts[sel_[b]] - t.tUs > 4000000) { finVent = b; break; }
        int largo = finVent - a, muestras = std::min(largo, 8);
        std::vector<Lab> pts; std::vector<float> ws;
        {
            Cuadro tmp, prev;
            for (int m = 0; m < muestras; m++) {
                int pos = a + (muestras > 1 ? m * (largo - 1) / (muestras - 1) : 0);
                cargarCuadro(c_, sel_[pos], tmp, m ? &prev : nullptr);
                float peso = m == 0 ? 2.f : 1.f;
                for (size_t i = 0; i < N_; i++) { pts.push_back(tmp.lab[i]); ws.push_back(peso * tmp.w[i]); }
                if (p_.max) {
                    if (m == 0) sal_.assign(N_, 0.f);
                    for (size_t i = 0; i < N_; i++) sal_[i] += tmp.w[i] / float(muestras);
                }
                std::swap(tmp, prev);
            }
        }
        pal_ = armarPaleta(pts, ws, p_.colores, 7 + u64(a));
        K_ = pal_.n();
        t.palIni = pal_.rgb;

        cur_ = Cuadro(); prev_ = Cuadro();
        cargarCuadro(c_, sel_[a], cur_, nullptr);
        estabilizarImportancia();
        valida_ = false;
        buscarMejor(true);

        // cuadro clave: todo hay que pintarlo
        lienzo_.assign(N_, 255);
        std::vector<u8> need(N_, 1), tgt(N_);
        for (size_t i = 0; i < N_; i++) tgt[i] = mejor_[i];
        prepararLim();
        EntradaPack ep{W_, H_, tgt.data(), need.data(), lienzo_.data(), cur_.lab.data(), lim2_.data(), nullptr, &pal_};
        std::vector<u8> nuevo;
        t.clave = mejorPack(ep, nuevo);
        lienzo_ = nuevo;
        topZ_.assign(N_, -1);
        asignarZ(t.clave);
        double areaTot = 0; for (auto& r : t.clave) areaTot += double(r.w) * r.h;
        long objVis = long(t.clave.size());
        const double errClave = errorPaletaMedio();
        i64 ultimoUs = t.tUs;

        int b = a + 1;
        for (; b < tope; b++) {
            if (!exacto && b > a && an_.corte[b]) break;
            std::swap(cur_, prev_);
            cargarCuadro(c_, sel_[b], cur_, &prev_);
            estabilizarImportancia();
            valida_ = valida_ && true;
            buscarMejorIncremental();
            i64 tUs = c_.pts[sel_[b]];
            if (!exacto && errorPaletaMedio() > std::max(0.05, 2.0 * errClave)) break;

            double edad = double(tUs - ultimoUs) * 1e-6;
            double lamEf = p_.lambda / (1.0 + edad / p_.tau);

            // 1) la paleta: cada color pasa a ser el promedio de lo que muestran sus celdas (si vale un disparador)
            double antes = errorTotal(pal_, lienzo_);
            Paleta palNueva = pal_;
            std::vector<CambioPaleta> cambios = centroides(palNueva, lamEf);
            // 2) opcion A: solo cambiar la paleta
            double errA = cambios.empty() ? antes : errorTotal(palNueva, lienzo_);
            double netoA = cambios.empty() ? 0 : (antes - errA) - lamEf * p_.wTrig * double(cambios.size());
            // 3) opcion B: ademas repintar celdas
            std::vector<Rect> rects;
            std::vector<u8> lienzoB;
            double netoB = -1e30, errB = 0;
            {
                Paleta saved = pal_;
                if (!cambios.empty()) { pal_ = palNueva; buscarMejor(false); }
                std::vector<u8> need(N_, 0), tgt(N_);
                int hay = 0;
                const float h2 = p_.hys;
                for (size_t i = 0; i < N_; i++) {
                    u8 ac = lienzo_[i];
                    u8 m = mejor_[i];
                    if (ac < K_) {
                        float d = dist2(pal_.lab[ac], cur_.lab[i]);
                        float lim = std::sqrt(mejorD2_[i]) + h2;
                        if (d <= lim * lim) m = ac;
                    }
                    tgt[i] = m;
                    if (m != ac) { need[i] = 1; hay++; }
                }
                if (hay) {
                    prepararLim();
                    prepararLibre();
                    EntradaPack ep{W_, H_, tgt.data(), need.data(), lienzo_.data(), cur_.lab.data(), lim2_.data(), libre2_.data(), &pal_};
                    rects = mejorPack(ep, lienzoB);
                    errB = errorTotal(pal_, lienzoB);
                    double costo = double(rects.size()) + p_.wTrig * double(cambios.size() + 1);
                    netoB = (antes - errB) - lamEf * costo;
                }
                pal_ = saved;
                if (!cambios.empty()) buscarMejor(false);
            }
            bool usarB = netoB > 0 && netoB >= netoA;
            bool usarA = !usarB && netoA > 0;
            if (!usarA && !usarB) { t.omitidas++; continue; }

            // en este punto el cuadro entra: se decide si conviene cortar el trozo y empezar de cero
            if (usarB && !exacto) {
                double sobre = (areaTot + areaDe(rects)) / double(N_);
                long vis = objVis + long(rects.size());
                bool muchasCapas = int(t.capas.size()) >= p_.maxCapas;
                bool cambioGrande = double(rects.size()) >= 0.7 * double(t.clave.size()) && t.clave.size() > 8;
                bool saturado = vis > std::max<long>(3000, long(p_.visMult * double(t.clave.size())));
                if (muchasCapas || cambioGrande || (saturado && sobre > 6.0)) break;
            }

            Capa cp;
            cp.tUs = tUs; cp.cuadro = b;
            if (!cambios.empty()) { pal_ = palNueva; cp.pal = cambios; buscarMejor(false); }
            if (usarB) {
                cp.rects = rects;
                lienzo_ = lienzoB;
                asignarZ(cp.rects);
                areaTot += areaDe(cp.rects);
                objVis += long(cp.rects.size());
            }
            t.gananciaTotal += usarB ? netoB : netoA;
            ultimoUs = tUs;
            t.capas.push_back(std::move(cp));
        }
        t.fin = b;
        t.objetos = 1 + long(t.clave.size());
        t.disparadores = K_ + 1;
        for (auto& cp : t.capas) {
            t.objetos += long(cp.rects.size());
            t.disparadores += long(cp.pal.size()) + (cp.rects.empty() ? 0 : 1);
        }
        return t;
    }

    const Paleta& paletaActual() const { return pal_; }

private:
    const Cola& c_;
    const std::vector<int>& sel_;
    Param p_;
    const Analisis& an_;
    int W_, H_;
    size_t N_;
    int K_ = 0;
    Paleta pal_;
    Cuadro cur_, prev_;
    std::vector<u8> lienzo_, mejor_;
    std::vector<float> mejorD2_, lim2_, libre2_;
    std::vector<int> topZ_;
    std::vector<float> sal_;     // MAX: importancia media del trozo
    bool valida_ = false;

    // MAX: la importancia de una celda no puede saltar de un cuadro a otro (un borde que parpadea haria cambiar
    // la tolerancia y con ella el color elegido). Nunca baja de lo que el cuadro actual pide
    void estabilizarImportancia() {
        if (!p_.max || sal_.size() != N_) return;
        for (size_t i = 0; i < N_; i++) cur_.w[i] = std::max(cur_.w[i], 0.5f * (cur_.w[i] + sal_[i]));
    }

    static double areaDe(const std::vector<Rect>& r) {
        double a = 0; for (auto& q : r) a += double(q.w) * q.h; return a;
    }

    void buscarMejor(bool todo) {
        (void)todo;
        mejor_.assign(N_, 0); mejorD2_.assign(N_, 0);
        const BuscaCercano bc(pal_);
        for (size_t i = 0; i < N_; i++) {
            float d2; int m = bc.buscar(cur_.lab[i], &d2);
            mejor_[i] = u8(m); mejorD2_[i] = d2;
        }
    }

    // reutiliza lo ya calculado para las celdas cuyo color no cambio respecto al cuadro anterior
    void buscarMejorIncremental() {
        if (mejor_.size() != N_ || prev_.rgb.size() != N_ * 3) { buscarMejor(true); return; }
        const BuscaCercano bc(pal_);
        for (size_t i = 0; i < N_; i++) {
            if (std::memcmp(&cur_.rgb[i * 3], &prev_.rgb[i * 3], 3) == 0) continue;
            float d2; int m = bc.buscar(cur_.lab[i], &d2);
            mejor_[i] = u8(m); mejorD2_[i] = d2;
        }
    }

    double errorPaletaMedio() const {
        double s = 0; for (size_t i = 0; i < N_; i++) s += std::sqrt(mejorD2_[i]);
        return s / double(N_);
    }

    void prepararLim() {
        lim2_.resize(N_);
        for (size_t i = 0; i < N_; i++) {
            float tol = p_.tolCubre * (1.5f - std::min(1.f, (cur_.w[i] - 1.f) / 4.f));
            float l = std::sqrt(mejorD2_[i]) + tol;
            lim2_[i] = l * l;
        }
    }

    // las celdas que ya estan bien solo se pisan si el color nuevo no las deja peor (con un cuarto de tolerancia de margen)
    void prepararLibre() {
        libre2_.assign(N_, 0.f);
        for (size_t i = 0; i < N_; i++) {
            if (lienzo_[i] >= K_) continue;
            float tol = 0.25f * p_.tolCubre * (1.5f - std::min(1.f, (cur_.w[i] - 1.f) / 4.f));
            float l = std::sqrt(dist2(pal_.lab[lienzo_[i]], cur_.lab[i])) + tol;
            libre2_[i] = l * l;
        }
    }

    double errorTotal(const Paleta& pl, const std::vector<u8>& lz) const {
        double e = 0;
        for (size_t i = 0; i < N_; i++) {
            u8 v = lz[i];
            e += double(cur_.w[i]) * (v < pl.n() ? dist2(pl.lab[v], cur_.lab[i]) : 1.0f);
        }
        return e;
    }

    std::vector<CambioPaleta> centroides(Paleta& pl, double lamEf) {
        std::vector<double> sL(K_, 0), sa(K_, 0), sb(K_, 0), sw(K_, 0);
        // cada celda cuenta donde va a quedar despues de repintar, no donde esta ahora: las celdas
        // desactualizadas ensuciarian el promedio del color que van a abandonar
        for (size_t i = 0; i < N_; i++) {
            u8 v = lienzo_[i];
            if (v >= K_) v = mejor_[i];
            else {
                float lim = std::sqrt(mejorD2_[i]) + p_.hys;
                if (dist2(pl.lab[v], cur_.lab[i]) > lim * lim) v = mejor_[i];
            }
            double w = cur_.w[i];
            sL[v] += w * cur_.lab[i].L; sa[v] += w * cur_.lab[i].a; sb[v] += w * cur_.lab[i].b; sw[v] += w;
        }
        std::vector<CambioPaleta> out;
        for (int k = 0; k < K_; k++) {
            if (sw[k] <= 0) continue;
            Lab m{float(sL[k] / sw[k]), float(sa[k] / sw[k]), float(sb[k] / sw[k])};
            Rgb q = deLab(m);
            if (q == pl.rgb[k]) continue;
            Lab nl = aLab(q[0], q[1], q[2]);
            double gan = sw[k] * (double(dist2(m, pl.lab[k])) - double(dist2(m, nl)));
            if (gan >= lamEf * p_.wTrig) { pl.poner(k, q); out.push_back({u8(k), q}); }
        }
        return out;
    }

    std::vector<Rect> mejorPack(const EntradaPack& ep, std::vector<u8>& lz) {
        std::vector<Rect> r1 = empaquetar(ep, false, &lz);
        if (!p_.max) return r1;
        std::vector<u8> lz2;
        std::vector<Rect> r2 = empaquetar(ep, true, &lz2);
        if (r2.size() < r1.size()) { lz = lz2; return r2; }
        return r1;
    }

    // z minimo que deja a cada rectangulo por encima de todo lo que pisa
    void asignarZ(std::vector<Rect>& rs) {
        for (auto& r : rs) {
            int z = -1;
            for (int y = r.y; y < r.y + r.h; y++)
                for (int x = r.x; x < r.x + r.w; x++) z = std::max(z, topZ_[size_t(y) * W_ + x]);
            r.z = z + 1;
            for (int y = r.y; y < r.y + r.h; y++)
                for (int x = r.x; x < r.x + r.w; x++) topZ_[size_t(y) * W_ + x] = r.z;
        }
    }
};

// ---------------------------------------------------------------- disposicion del nivel y objetos

// todo lo que depende de como funciona GD esta en esta tabla, para poder corregirla en un solo lugar
// si alguna cifra resulta distinta en el juego real
struct Disposicion {
    double xInicio = 300;        // x donde empieza el tiempo 0 del video
    double xPrelude = 150;       // x donde se arma el primer trozo (antes de que arranque el video)
    double vel = 311.58;         // unidades por segundo a velocidad 1x
    double lienzoX0 = 700;       // centro del lienzo del trozo 0
    double lienzoY = 600;
    double espacioX = 1400;      // separacion entre lienzos de trozos distintos
    double aparcar = 800;        // las capas esperan esta distancia por encima del lienzo
    int canalBase = 101;         // el color k de la paleta es el canal canalBase + k
    int canalFondo = 1000;       // canal BG
    int idObjeto = 211;          // cuadrado liso de 30x30
    double baseObj = 30.0;
    int idColor = 899, idMover = 901, idCamara = 1914;
    int maxGrupo = 9999;
    double xDe(i64 us) const { return xInicio + vel * double(us) * 1e-6; }
    double lienzoX(int trozo) const { return lienzoX0 + espacioX * trozo; }
};

struct ObjP {
    int id = 0;
    double x = 0, y = 0;
    double sx = 1, sy = 1;
    int z = 0;
    int canal = 0;          // 21, color principal del objeto
    int grupo = 0;          // 57
    int objetivo = 0;       // 23 (canal), 51 (grupo a mover) o 71 (grupo de la camara)
    double dx = 0, dy = 0, dur = 0;
    int r = 0, g = 0, b = 0;
    double opac = 1;
};

inline void serializar(const ObjP& o, std::string& s, const Disposicion& d) {
    auto k = [&](int clave, double v) { s += ','; s += std::to_string(clave); s += ','; anexarNum(s, v); };
    s += "1,"; s += std::to_string(o.id);
    k(2, o.x); k(3, o.y);
    if (o.id == d.idColor) {
        k(7, o.r); k(8, o.g); k(9, o.b); k(10, o.dur); k(23, o.objetivo); k(35, o.opac);
    } else if (o.id == d.idMover) {
        k(51, o.objetivo); k(28, o.dx); k(29, o.dy); k(10, o.dur);
    } else if (o.id == d.idCamara) {
        k(71, o.objetivo); k(10, o.dur);
    } else {
        k(128, o.sx); k(129, o.sy); k(21, o.canal);
        if (o.grupo) k(57, o.grupo);
        k(25, o.z);
    }
    s += ';';
}

inline std::string serializarTodo(const std::vector<ObjP>& v, const Disposicion& d) {
    std::string s;
    s.reserve(v.size() * 56);
    for (auto& o : v) serializar(o, s, d);
    return s;
}

struct TrozoOut {
    int ini = 0, fin = 0, capas = 0;
    i64 tUs = 0;
    long objetos = 0, disparadores = 0, grupos = 0;
    double ganancia = 0;
    int omitidas = 0;
    u32 crc = 0;
    int nSetup = 0;
    std::string texto;           // con grupos locales y lienzo en la posicion 0
    std::vector<ObjP> objs;
};

// convierte un trozo planeado en objetos de GD, sin depender de su lugar en el nivel: el lienzo queda
// en la posicion 0 y los grupos son locales (1..n). al ensamblar se desplazan. `nSetup` = cuantos
// disparadores del principio arman el trozo (paleta + camara)
inline std::vector<ObjP> objetosDeTrozo(const Trozo& t, int& grupo, const Param& p, const Disposicion& d, int* nSetup = nullptr) {
    std::vector<ObjP> out;
    const double cx = d.lienzoX(0), cy = d.lienzoY;
    const double ox = cx - p.gw * p.celda / 2.0, oy = cy + p.gh * p.celda / 2.0;
    const double sangre = std::min(0.25, p.celda * 0.08);
    const double x0 = d.xDe(t.tUs);
    const int ancla = grupo++;

    auto color = [&](double x, int canal, const Rgb& c) {
        ObjP o; o.id = d.idColor; o.x = x; o.y = 45; o.r = c[0]; o.g = c[1]; o.b = c[2]; o.objetivo = canal;
        out.push_back(o);
    };
    for (size_t k = 0; k < t.palIni.size(); k++) color(x0, d.canalBase + int(k), t.palIni[k]);
    {
        ObjP o; o.id = d.idCamara; o.x = x0; o.y = 105; o.objetivo = ancla;
        out.push_back(o);
    }
    if (nSetup) *nSetup = int(out.size());
    {
        ObjP o; o.id = d.idObjeto; o.x = cx; o.y = cy; o.sx = o.sy = 0.04; o.z = -1; o.canal = d.canalFondo; o.grupo = ancla;
        out.push_back(o);
    }
    auto rect = [&](const Rect& r, int grp, double dy) {
        ObjP o; o.id = d.idObjeto;
        o.x = ox + (r.x + r.w / 2.0) * p.celda;
        o.y = oy - (r.y + r.h / 2.0) * p.celda + dy;
        o.sx = (r.w * p.celda + 2 * sangre) / d.baseObj;
        o.sy = (r.h * p.celda + 2 * sangre) / d.baseObj;
        o.z = r.z; o.canal = d.canalBase + r.idx; o.grupo = grp;
        out.push_back(o);
    };
    for (auto& r : t.clave) rect(r, 0, 0);
    for (auto& cp : t.capas) {
        double xl = d.xDe(cp.tUs);
        for (auto& cpal : cp.pal) color(xl, d.canalBase + cpal.idx, cpal.rgb);
        if (cp.rects.empty()) continue;
        int g = grupo++;
        for (auto& r : cp.rects) rect(r, g, d.aparcar);
        ObjP m; m.id = d.idMover; m.x = xl; m.y = 75; m.objetivo = g; m.dy = -d.aparcar;
        out.push_back(m);
    }
    return out;
}

// ---------------------------------------------------------------- lectura estricta del texto de nivel

struct Hallazgo {
    bool error;
    std::string codigo, texto;
};

struct Verificacion {
    std::vector<Hallazgo> items;
    std::map<std::string, int> cuenta;
    int errores = 0, avisos = 0;
    void anota(bool error, const std::string& cod, const std::string& txt) {
        (error ? errores : avisos)++;
        if (cuenta[cod]++ < 3) items.push_back({error, cod, txt});
    }
    bool limpio() const { return errores == 0; }
};

inline bool parsearNivel(const std::string& s, std::vector<ObjP>& out, Verificacion& v) {
    out.clear();
    const char* base = s.c_str();
    size_t n = s.size(), i = 0;
    size_t numObj = 0;
    while (i < n) {
        ObjP o;
        bool tieneId = false, malo = false;
        std::array<bool, 256> vistas{};
        while (i < n && base[i] != ';') {
            char* fin = nullptr;
            long clave = std::strtol(base + i, &fin, 10);
            if (fin == base + i || *fin != ',') { v.anota(true, "formato", "clave ilegible en el objeto " + std::to_string(numObj)); malo = true; break; }
            i = size_t(fin - base) + 1;
            double val = std::strtod(base + i, &fin);
            if (fin == base + i || !(*fin == ',' || *fin == ';')) { v.anota(true, "formato", "valor ilegible en el objeto " + std::to_string(numObj)); malo = true; break; }
            i = size_t(fin - base);
            if (*fin == ',') i++;
            if (!std::isfinite(val)) { v.anota(true, "numero", "valor no finito en el objeto " + std::to_string(numObj)); malo = true; continue; }
            if (clave < 0 || clave > 255) { v.anota(true, "clave", "clave fuera de rango " + std::to_string(clave)); continue; }
            if (vistas[size_t(clave)]) v.anota(true, "clave_repetida", "clave " + std::to_string(clave) + " repetida en el objeto " + std::to_string(numObj));
            vistas[size_t(clave)] = true;
            switch (clave) {
                case 1: o.id = int(val); tieneId = true; break;
                case 2: o.x = val; break;
                case 3: o.y = val; break;
                case 7: o.r = int(val); break;
                case 8: o.g = int(val); break;
                case 9: o.b = int(val); break;
                case 10: o.dur = val; break;
                case 21: o.canal = int(val); break;
                case 23: case 51: case 71: o.objetivo = int(val); break;
                case 25: o.z = int(val); break;
                case 28: o.dx = val; break;
                case 29: o.dy = val; break;
                case 35: o.opac = val; break;
                case 57: o.grupo = int(val); break;
                case 128: o.sx = val; break;
                case 129: o.sy = val; break;
                default: v.anota(true, "clave_desconocida", "clave " + std::to_string(clave) + " no esta en la tabla del emisor"); break;
            }
        }
        if (i < n && base[i] == ';') i++;
        else if (i >= n && !malo && tieneId) { v.anota(true, "formato", "el texto no termina en ';'"); }
        if (malo) { while (i < n && base[i] != ';') i++; if (i < n) i++; numObj++; continue; }
        if (!tieneId) { v.anota(true, "formato", "objeto " + std::to_string(numObj) + " sin id"); numObj++; continue; }
        out.push_back(o);
        numObj++;
    }
    return v.errores == 0;
}

// ---------------------------------------------------------------- validacion del nivel

struct LimitesNivel {
    long maxObjetos = 80000;
    int maxGrupo = 9999;
    int maxCanal = 999;
};

inline void validarObjetos(const std::vector<ObjP>& os, const Disposicion& d, const Param& p, const LimitesNivel& lim, Verificacion& v) {
    std::unordered_map<int, int> porGrupo;        // grupo -> cantidad de objetos de lienzo
    std::unordered_map<int, int> mueve;           // grupo -> cuantos Move lo mueven
    std::unordered_map<int, int> camara;          // grupo -> cuantas veces lo mira la camara
    std::unordered_map<int, double> colorDesde;   // canal -> x del primer trigger de color
    long nObj = 0;
    for (auto& o : os) {
        nObj++;
        if (o.id != d.idObjeto && o.id != d.idColor && o.id != d.idMover && o.id != d.idCamara) {
            v.anota(true, "id", "id de objeto no permitido " + std::to_string(o.id)); continue;
        }
        if (std::fabs(o.x) > 2e6 || std::fabs(o.y) > 2e6) v.anota(true, "posicion", "posicion fuera de rango");
        if (o.id == d.idObjeto) {
            if (!(o.sx > 0 && o.sy > 0 && o.sx < 200 && o.sy < 200)) v.anota(true, "escala", "escala invalida");
            if (o.z < -1000 || o.z > 20000) v.anota(true, "z", "z fuera de rango " + std::to_string(o.z));
            bool canalOk = (o.canal >= 1 && o.canal <= lim.maxCanal) || (o.canal >= 1000 && o.canal <= 1012);
            if (!canalOk) v.anota(true, "canal", "canal de color invalido " + std::to_string(o.canal));
            if (o.grupo < 0 || o.grupo > lim.maxGrupo) v.anota(true, "grupo", "grupo fuera de rango " + std::to_string(o.grupo));
            if (o.grupo) porGrupo[o.grupo]++;
        } else if (o.id == d.idColor) {
            if (o.r < 0 || o.r > 255 || o.g < 0 || o.g > 255 || o.b < 0 || o.b > 255) v.anota(true, "rgb", "componente rgb fuera de 0..255");
            if (o.opac < 0 || o.opac > 1) v.anota(true, "opacidad", "opacidad fuera de 0..1");
            if (o.dur < 0 || o.dur > 60) v.anota(true, "duracion", "duracion invalida");
            bool canalOk = (o.objetivo >= 1 && o.objetivo <= lim.maxCanal) || (o.objetivo >= 1000 && o.objetivo <= 1012);
            if (!canalOk) v.anota(true, "canal", "el trigger de color apunta a un canal invalido " + std::to_string(o.objetivo));
            auto it = colorDesde.find(o.objetivo);
            if (it == colorDesde.end() || o.x < it->second) colorDesde[o.objetivo] = o.x;
        } else if (o.id == d.idMover) {
            if (o.dur < 0 || o.dur > 600) v.anota(true, "duracion", "duracion invalida");
            if (o.objetivo < 1 || o.objetivo > lim.maxGrupo) v.anota(true, "grupo", "el Move apunta a un grupo invalido");
            mueve[o.objetivo]++;
        } else if (o.id == d.idCamara) {
            if (o.objetivo < 1 || o.objetivo > lim.maxGrupo) v.anota(true, "grupo", "la camara apunta a un grupo invalido");
            camara[o.objetivo]++;
        }
    }
    for (auto& kv : mueve) {
        if (!porGrupo.count(kv.first)) v.anota(true, "ref_rota", "Move al grupo " + std::to_string(kv.first) + " que no tiene objetos");
        if (kv.second > 1) v.anota(true, "move_repetido", "el grupo " + std::to_string(kv.first) + " se mueve " + std::to_string(kv.second) + " veces");
    }
    for (auto& kv : camara) {
        auto it = porGrupo.find(kv.first);
        if (it == porGrupo.end()) v.anota(true, "ref_rota", "la camara apunta al grupo " + std::to_string(kv.first) + " que no existe");
        else if (it->second != 1) v.anota(true, "ancla", "el ancla de camara " + std::to_string(kv.first) + " debe ser un solo objeto");
    }
    // un grupo de capa sin Move es una capa que nunca aparece
    for (auto& kv : porGrupo)
        if (!mueve.count(kv.first) && !camara.count(kv.first)) v.anota(false, "capa_muda", "grupo " + std::to_string(kv.first) + " sin trigger que lo use");
    // todo canal usado por un objeto tiene que tener color definido antes de que se vea
    for (auto& o : os) {
        if (o.id != d.idObjeto) continue;
        if (o.canal >= 1000) continue;
        auto it = colorDesde.find(o.canal);
        if (it == colorDesde.end()) { v.anota(true, "canal_sin_color", "canal " + std::to_string(o.canal) + " usado pero nunca coloreado"); break; }
    }
    if (nObj > lim.maxObjetos) v.anota(true, "limite", "el nivel tiene " + std::to_string(nObj) + " objetos y el limite es " + std::to_string(lim.maxObjetos));
    if (int(porGrupo.size()) + 0 > lim.maxGrupo) v.anota(true, "limite_grupos", "demasiados grupos");
    // los rectangulos tienen que caer dentro de su lienzo (ya sea en su sitio o aparcados)
    double mx = p.gw * p.celda / 2.0 + 1.0, my = p.gh * p.celda / 2.0 + 1.0;
    for (auto& o : os) {
        if (o.id != d.idObjeto || o.z < 0) continue;
        double dxl = std::fmod(o.x - d.lienzoX0 + d.espacioX * 0.5 + d.espacioX * 1e6, d.espacioX) - d.espacioX * 0.5;
        double dyl = o.y - d.lienzoY;
        if (o.grupo) dyl -= d.aparcar;
        if (std::fabs(dxl) > mx + 0.5 || std::fabs(dyl) > my + 0.5) { v.anota(true, "fuera_de_lienzo", "rectangulo fuera del lienzo"); break; }
    }
}

// arregla lo que se puede arreglar sin inventar contenido. devuelve cuantos objetos cambio o quito
inline int repararObjetos(std::vector<ObjP>& os, const Disposicion& d, const LimitesNivel& lim) {
    int cambios = 0;
    std::unordered_map<int, int> porGrupo;
    for (auto& o : os) if (o.id == d.idObjeto && o.grupo) porGrupo[o.grupo]++;
    std::unordered_set<int> yaMovido;
    std::vector<ObjP> sal;
    sal.reserve(os.size());
    for (auto o : os) {
        bool tocado = false;
        if (o.id != d.idObjeto && o.id != d.idColor && o.id != d.idMover && o.id != d.idCamara) { cambios++; continue; }
        if (o.id == d.idObjeto) {
            if (!(o.sx > 0 && o.sx < 200)) { o.sx = std::min(200.0, std::max(0.01, std::isfinite(o.sx) ? std::fabs(o.sx) : 0.1)); tocado = true; }
            if (!(o.sy > 0 && o.sy < 200)) { o.sy = std::min(200.0, std::max(0.01, std::isfinite(o.sy) ? std::fabs(o.sy) : 0.1)); tocado = true; }
            if (o.z < -1000 || o.z > 20000) { o.z = std::min(20000, std::max(-1000, o.z)); tocado = true; }
        } else if (o.id == d.idColor) {
            auto cl = [&](int& c) { if (c < 0 || c > 255) { c = std::min(255, std::max(0, c)); tocado = true; } };
            cl(o.r); cl(o.g); cl(o.b);
            if (o.opac < 0 || o.opac > 1) { o.opac = std::min(1.0, std::max(0.0, o.opac)); tocado = true; }
            if (o.dur < 0 || o.dur > 60) { o.dur = std::min(60.0, std::max(0.0, o.dur)); tocado = true; }
        } else if (o.id == d.idMover) {
            if (!porGrupo.count(o.objetivo)) { cambios++; continue; }
            if (!yaMovido.insert(o.objetivo).second) { cambios++; continue; }
        } else if (o.id == d.idCamara) {
            auto it = porGrupo.find(o.objetivo);
            if (it == porGrupo.end() || it->second != 1) { cambios++; continue; }
        }
        if (tocado) cambios++;
        sal.push_back(o);
    }
    (void)lim;
    os.swap(sal);
    return cambios;
}

// ---------------------------------------------------------------- reproduccion del nivel (replica de lo que haria el juego)

class Reproductor {
public:
    Reproductor(const std::vector<ObjP>& os, const Disposicion& d, int gw, int gh, double celda)
        : d_(d), gw_(gw), gh_(gh), celda_(celda) {
        off_.assign(size_t(d.maxGrupo) + 2, {0.0, 0.0});
        canales_.assign(1013, Rgb{0, 0, 0});
        for (size_t i = 0; i < os.size(); i++) {
            const ObjP& o = os[i];
            if (o.id == d.idObjeto) {
                int cub = int(std::floor((o.x - d.lienzoX0 + d.espacioX * 0.5) / d.espacioX));
                cub = std::max(0, cub);
                if (size_t(cub) >= cubos_.size()) cubos_.resize(size_t(cub) + 1);
                cubos_[size_t(cub)].push_back(o);
                if (o.grupo && o.z == -1) ancla_[o.grupo] = {o.x, o.y};
            } else {
                disp_.push_back({o.x, i, o});
            }
        }
        std::stable_sort(disp_.begin(), disp_.end(), [](const Disp& a, const Disp& b) { return a.x < b.x; });
        for (auto& c : cubos_)
            std::stable_sort(c.begin(), c.end(), [](const ObjP& a, const ObjP& b) { return a.z < b.z; });
    }

    // aplica todos los triggers por los que ya pasaria el jugador al llegar a x
    void avanzarA(double x) {
        while (sig_ < disp_.size() && disp_[sig_].x <= x + 0.002) {
            const ObjP& o = disp_[sig_].o;
            if (o.id == d_.idColor) {
                canales_[size_t(std::min(1012, std::max(0, o.objetivo)))] = Rgb{u8(std::min(255, std::max(0, o.r))), u8(std::min(255, std::max(0, o.g))), u8(std::min(255, std::max(0, o.b)))};
            } else if (o.id == d_.idMover) {
                if (o.objetivo > 0 && o.objetivo <= d_.maxGrupo) { off_[size_t(o.objetivo)].first += o.dx; off_[size_t(o.objetivo)].second += o.dy; }
            } else if (o.id == d_.idCamara) {
                auto it = ancla_.find(o.objetivo);
                if (it != ancla_.end()) { camX_ = it->second.first + off_[size_t(o.objetivo)].first; camY_ = it->second.second + off_[size_t(o.objetivo)].second; tieneCam_ = true; }
            }
            sig_++;
        }
    }

    void dibujar(std::vector<u8>& rgb) const {
        rgb.assign(size_t(gw_) * gh_ * 3, 0);
        if (!tieneCam_) return;
        int cub = int(std::floor((camX_ - d_.lienzoX0 + d_.espacioX * 0.5) / d_.espacioX));
        if (cub < 0 || size_t(cub) >= cubos_.size()) return;
        const double ox = camX_ - gw_ * celda_ / 2.0, oy = camY_ + gh_ * celda_ / 2.0;
        for (const ObjP& o : cubos_[size_t(cub)]) {
            double px = o.x, py = o.y;
            if (o.grupo) { px += off_[size_t(o.grupo)].first; py += off_[size_t(o.grupo)].second; }
            double hw = o.sx * d_.baseObj / 2.0, hh = o.sy * d_.baseObj / 2.0;
            // centros de celda dentro del rectangulo
            int i0 = int(std::ceil((px - hw - ox) / celda_ - 0.5)), i1 = int(std::floor((px + hw - ox) / celda_ - 0.5));
            int j0 = int(std::ceil((oy - (py + hh)) / celda_ - 0.5)), j1 = int(std::floor((oy - (py - hh)) / celda_ - 0.5));
            i0 = std::max(0, i0); j0 = std::max(0, j0); i1 = std::min(gw_ - 1, i1); j1 = std::min(gh_ - 1, j1);
            if (i0 > i1 || j0 > j1) continue;
            const Rgb& c = canales_[size_t(std::min(1012, std::max(0, o.canal)))];
            for (int j = j0; j <= j1; j++)
                for (int i = i0; i <= i1; i++) {
                    u8* q = &rgb[(size_t(j) * gw_ + i) * 3];
                    q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
                }
        }
    }

private:
    struct Disp { double x; size_t orden; ObjP o; };
    Disposicion d_;
    int gw_, gh_;
    double celda_;
    std::vector<std::pair<double, double>> off_;
    std::vector<Rgb> canales_;
    std::vector<std::vector<ObjP>> cubos_;
    std::vector<Disp> disp_;
    std::unordered_map<int, std::pair<double, double>> ancla_;
    size_t sig_ = 0;
    double camX_ = 0, camY_ = 0;
    bool tieneCam_ = false;
};

// ---------------------------------------------------------------- reproduccion directa del plan (sin pasar por el texto)

class ReproPlan {
public:
    ReproPlan(const std::vector<Trozo>& t, int gw, int gh) : t_(t), W_(gw), H_(gh), lienzo_(size_t(gw) * gh, 255) {}

    void avanzarA(i64 us) {
        for (;;) {
            if (ti_ >= t_.size()) return;
            const Trozo& tr = t_[ti_];
            if (!empezado_) {
                if (tr.tUs > us) return;
                pal_ = tr.palIni;
                std::fill(lienzo_.begin(), lienzo_.end(), 255);
                pintar(tr.clave);
                empezado_ = true; li_ = 0;
                continue;
            }
            if (li_ < tr.capas.size()) {
                const Capa& c = tr.capas[li_];
                if (c.tUs > us) return;
                for (auto& cp : c.pal) pal_[cp.idx] = cp.rgb;
                pintar(c.rects);
                li_++;
                continue;
            }
            ti_++; empezado_ = false;
        }
    }

    void rgb(std::vector<u8>& out) const {
        out.assign(size_t(W_) * H_ * 3, 0);
        for (size_t i = 0; i < lienzo_.size(); i++) {
            if (lienzo_[i] >= pal_.size()) continue;
            const Rgb& c = pal_[lienzo_[i]];
            out[i * 3] = c[0]; out[i * 3 + 1] = c[1]; out[i * 3 + 2] = c[2];
        }
    }

private:
    const std::vector<Trozo>& t_;
    int W_, H_;
    std::vector<u8> lienzo_;
    std::vector<Rgb> pal_;
    size_t ti_ = 0, li_ = 0;
    bool empezado_ = false;

    void pintar(const std::vector<Rect>& rs) {
        for (auto& r : rs)
            for (int y = r.y; y < r.y + r.h; y++)
                for (int x = r.x; x < r.x + r.w; x++) lienzo_[size_t(y) * W_ + x] = r.idx;
    }
};

// ---------------------------------------------------------------- metricas de calidad

struct MuestraFrame {
    int pos = 0;
    i64 us = 0;
    float ssim = 1, psnr = 99, dE = 0, dE95 = 0, detalle = 1, gmsd = 0, obsoletas = 0, bandas = 0, perdida = 0;
    bool par = false;           // tiene cuadro anterior dentro de la misma ventana
    float parpadeo = 0;         // fraccion de celdas que cambian sin que la fuente lo pida
    float sMov = 0, rMov = 0;   // energia temporal de la fuente y de la reproduccion
    float corr = 0;             // correlacion entre ambos cambios temporales
};

struct Metricas {
    int muestras = 0;
    double ssim = 0, ssimMin = 1, ssimP5 = 1, estabilidad = 0, psnr = 0;
    double dE = 0, dEp95 = 0;
    double detalle = 0, gmsd = 0, perdidaInfo = 0;
    double parpadeo = 0, movCorr = 0, energiaRet = 0, fluidez = 1, paradaMax = 0;
    double bandas = 0, obsoletas = 0;
    double fpsEfectivo = 0;
};

inline void lumaDe(const u8* rgb, size_t n, std::vector<float>& Y) {
    Y.resize(n);
    for (size_t i = 0; i < n; i++) Y[i] = 0.299f * rgb[i * 3] + 0.587f * rgb[i * 3 + 1] + 0.114f * rgb[i * 3 + 2];
}

// SSIM con ventana gaussiana 11x11 (sigma 1.5), solo region valida, rango 0..255
inline double ssimLuma(const std::vector<float>& X, const std::vector<float>& Y, int W, int H) {
    int r = std::min(5, (std::min(W, H) - 1) / 2);
    if (r < 1) {
        double d = 0; for (size_t i = 0; i < X.size(); i++) d += std::fabs(X[i] - Y[i]);
        return d == 0 ? 1.0 : std::max(0.0, 1.0 - d / (255.0 * X.size()));
    }
    double sigma = r == 5 ? 1.5 : r / 3.3;
    std::vector<double> g(2 * r + 1);
    double sg = 0;
    for (int i = -r; i <= r; i++) { g[i + r] = std::exp(-double(i) * i / (2 * sigma * sigma)); sg += g[i + r]; }
    for (auto& v : g) v /= sg;
    const double C1 = (0.01 * 255) * (0.01 * 255), C2 = (0.03 * 255) * (0.03 * 255);
    int w2 = W - 2 * r, h2 = H - 2 * r;
    // horizontal: 5 mapas, filas completas, columnas validas
    std::vector<double> hx(size_t(w2) * H), hy(size_t(w2) * H), hxx(size_t(w2) * H), hyy(size_t(w2) * H), hxy(size_t(w2) * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < w2; x++) {
            double a = 0, b = 0, c = 0, d = 0, e = 0;
            for (int k = -r; k <= r; k++) {
                double p = X[size_t(y) * W + x + r + k], q = Y[size_t(y) * W + x + r + k], wk = g[k + r];
                a += wk * p; b += wk * q; c += wk * p * p; d += wk * q * q; e += wk * p * q;
            }
            size_t o = size_t(y) * w2 + x;
            hx[o] = a; hy[o] = b; hxx[o] = c; hyy[o] = d; hxy[o] = e;
        }
    double suma = 0;
    for (int y = 0; y < h2; y++)
        for (int x = 0; x < w2; x++) {
            double mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0;
            for (int k = -r; k <= r; k++) {
                size_t o = size_t(y + r + k) * w2 + x; double wk = g[k + r];
                mx += wk * hx[o]; my += wk * hy[o]; sxx += wk * hxx[o]; syy += wk * hyy[o]; sxy += wk * hxy[o];
            }
            double vx = sxx - mx * mx, vy = syy - my * my, cxy = sxy - mx * my;
            suma += ((2 * mx * my + C1) * (2 * cxy + C2)) / ((mx * mx + my * my + C1) * (vx + vy + C2));
        }
    return suma / (double(w2) * h2);
}

inline double psnrRgb(const u8* a, const u8* b, size_t n) {
    double e = 0;
    for (size_t i = 0; i < n; i++) { double d = double(a[i]) - b[i]; e += d * d; }
    if (e == 0) return 99.0;
    return std::min(99.0, 10.0 * std::log10(255.0 * 255.0 * double(n) / e));
}

// magnitud de gradiente tipo Prewitt sobre la luma (interior de la imagen)
inline void gradiente(const std::vector<float>& Y, int W, int H, std::vector<float>& G) {
    G.assign(size_t(W) * H, 0);
    for (int y = 1; y < H - 1; y++)
        for (int x = 1; x < W - 1; x++) {
            auto p = [&](int dx, int dy) { return Y[size_t(y + dy) * W + x + dx]; };
            float gx = (p(-1, -1) + p(-1, 0) + p(-1, 1) - p(1, -1) - p(1, 0) - p(1, 1)) / 3.f;
            float gy = (p(-1, -1) + p(0, -1) + p(1, -1) - p(-1, 1) - p(0, 1) - p(1, 1)) / 3.f;
            G[size_t(y) * W + x] = std::sqrt(gx * gx + gy * gy);
        }
}

struct Evaluacion {
    std::vector<MuestraFrame> m;
    double durSeg = 0;
    long actualizaciones = 0;
};

// aLab con memoria de 4096 entradas (por color): devuelve exactamente lo mismo, solo que sin repetir las raices cubicas
struct MemoLab {
    std::vector<u32> clave = std::vector<u32>(4096, 0xFFFFFFFFu);
    std::vector<Lab> valor = std::vector<Lab>(4096);
    const Lab& de(u8 r, u8 g, u8 b) {
        const u32 k = (u32(r) << 16) | (u32(g) << 8) | u32(b);
        const size_t h = size_t((k * 2654435761u) >> 20);
        if (clave[h] != k) { clave[h] = k; valor[h] = aLab(r, g, b); }
        return valor[h];
    }
};

using FuenteRec = std::function<void(i64 us, std::vector<u8>& rgb)>;

// compara lo que reproduce el nivel con los cuadros de la cola. Si hay demasiados cuadros evalua
// ventanas de 8 seguidos repartidas por todo el video (los pares consecutivos hacen falta para parpadeo y movimiento)
inline Evaluacion evaluar(const Cola& c, const FuenteRec& rec, int hilos, int maxEval = 480, int desde = 0, int hasta = -1,
                          const std::function<bool(double)>& prog = nullptr) {
    Evaluacion ev;
    int a0 = std::max(0, desde), b0 = hasta < 0 ? c.n() : std::min(hasta, c.n());
    int n = b0 - a0;
    if (n <= 0) return ev;
    std::vector<int> pos;
    if (n <= maxEval) { for (int i = 0; i < n; i++) pos.push_back(a0 + i); }
    else {
        int ven = std::max(1, maxEval / 8);
        for (int w = 0; w < ven; w++) {
            int ini = a0 + int(i64(w) * (n - 8) / std::max(1, ven - 1));
            for (int k = 0; k < 8; k++) { int q = ini + k; if (q < b0 && (pos.empty() || q > pos.back())) pos.push_back(q); }
        }
    }
    const int W = c.W, H = c.H;
    const size_t N = size_t(W) * H;
    ev.m.resize(pos.size());
    // se procesa por lotes de cuadros seguidos: con rejillas grandes tener todos los cuadros a la vez
    // en memoria pasaba de 1 GB. Del lote anterior solo se guarda el ultimo cuadro para los pares
    struct Cuadro { std::vector<Lab> LS, LR; std::vector<float> YS, YR; };
    Cuadro previo;
    const size_t LOTE = 16;
    for (size_t k0 = 0; k0 < pos.size(); k0 += LOTE) {
        if (prog && !prog(double(k0) / double(pos.size()))) return ev;
        const size_t cnt = std::min(LOTE, pos.size() - k0);
        std::vector<std::vector<u8>> R(cnt), S(cnt);
        for (size_t j = 0; j < cnt; j++) {
            rec(c.pts[pos[k0 + j]], R[j]);
            S[j].resize(N * 3);
            c.leer(pos[k0 + j], S[j].data());
        }
        std::vector<std::vector<Lab>> LS(cnt), LR(cnt);
        std::vector<std::vector<float>> YS(cnt), YR(cnt);
        paraleloFor(int(cnt), hilos, [&](int j) {
            const size_t k = k0 + size_t(j);
            LS[j].resize(N); LR[j].resize(N);
            // un cuadro repite muchisimo los mismos colores y aLab (tres raices cubicas) era lo mas caro de toda la evaluacion
            MemoLab memoS, memoR;
            for (size_t i = 0; i < N; i++) {
                LS[j][i] = memoS.de(S[j][i * 3], S[j][i * 3 + 1], S[j][i * 3 + 2]);
                LR[j][i] = memoR.de(R[j][i * 3], R[j][i * 3 + 1], R[j][i * 3 + 2]);
            }
            lumaDe(S[j].data(), N, YS[j]); lumaDe(R[j].data(), N, YR[j]);
            MuestraFrame& m = ev.m[k];
            m.pos = pos[k]; m.us = c.pts[pos[k]];
            m.ssim = float(ssimLuma(YS[j], YR[j], W, H));
            m.psnr = float(psnrRgb(S[j].data(), R[j].data(), N * 3));
            std::vector<float> d(N);
            double sd = 0; size_t mala = 0;
            for (size_t i = 0; i < N; i++) { d[i] = dist(LS[j][i], LR[j][i]); sd += d[i]; mala += d[i] > 0.12f; }
            m.dE = float(sd / N); m.obsoletas = float(double(mala) / N);
            std::vector<float> ds = d;
            std::nth_element(ds.begin(), ds.begin() + size_t(N * 0.95), ds.end());
            m.dE95 = ds[size_t(N * 0.95)];
            // detalle: gradientes
            std::vector<float> gS, gR;
            gradiente(YS[j], W, H, gS); gradiente(YR[j], W, H, gR);
            double sGms = 0, sGms2 = 0, esS = 0, esR = 0, sBorde = 0; size_t nBorde = 0, nInt = 0;
            for (int y = 1; y < H - 1; y++)
                for (int x = 1; x < W - 1; x++) {
                    size_t i = size_t(y) * W + x;
                    double gms = (2.0 * gS[i] * gR[i] + 170.0) / (double(gS[i]) * gS[i] + double(gR[i]) * gR[i] + 170.0);
                    sGms += gms; sGms2 += gms * gms; nInt++;
                    esS += gS[i]; esR += gR[i];
                    if (gS[i] > 12.f) { sBorde += gms; nBorde++; }
                }
            if (nInt) { double mu = sGms / nInt; m.gmsd = float(std::sqrt(std::max(0.0, sGms2 / nInt - mu * mu))); }
            m.detalle = nBorde ? float(sBorde / nBorde) : 1.f;
            m.perdida = esS > 0 ? float(std::max(0.0, 1.0 - esR / esS)) : 0.f;
            // falsos contornos: pasos grandes en la reproduccion donde la fuente es lisa
            size_t lisos = 0, falsos = 0;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    for (int dir = 0; dir < 2; dir++) {
                        int x2 = x + (dir == 0), y2 = y + (dir == 1);
                        if (x2 >= W || y2 >= H) continue;
                        size_t i = size_t(y) * W + x, jj = size_t(y2) * W + x2;
                        const float ds2 = dist(LS[j][i], LS[j][jj]);
                        if (ds2 < 0.012f) { lisos++; const float dr = dist(LR[j][i], LR[j][jj]); if (dr > 0.03f && dr > 3 * ds2) falsos++; }
                    }
                }
            m.bandas = lisos ? float(double(falsos) / lisos) : 0.f;
        });
        // pares consecutivos
        for (size_t j = 0; j < cnt; j++) {
            const size_t k = k0 + j;
            if (k == 0 || pos[k] != pos[k - 1] + 1) continue;
            const std::vector<float>& ySp = j ? YS[j - 1] : previo.YS;
            const std::vector<float>& yRp = j ? YR[j - 1] : previo.YR;
            const std::vector<Lab>& lRp = j ? LR[j - 1] : previo.LR;
            MuestraFrame& m = ev.m[k];
            m.par = true;
            double sS = 0, sR = 0, sSS = 0, sRR = 0, sSR = 0;
            for (size_t i = 0; i < N; i++) {
                double ds = double(YS[j][i]) - ySp[i], dr = double(YR[j][i]) - yRp[i];
                sS += std::fabs(ds); sR += std::fabs(dr); sSS += ds * ds; sRR += dr * dr; sSR += ds * dr;
            }
            m.sMov = float(sS / N); m.rMov = float(sR / N);
            double den = std::sqrt(sSS * sRR);
            m.corr = den > 1e-9 ? float(sSR / den) : 0.f;
            // parpadeo = la celda cambia de color y el cambio la deja mas lejos de la fuente que si se hubiera quedado como estaba
            size_t fl = 0;
            for (size_t i = 0; i < N; i++) {
                if (dist(LR[j][i], lRp[i]) <= 0.05f) continue;
                if (dist(LR[j][i], LS[j][i]) > dist(lRp[i], LS[j][i]) + 0.02f) fl++;
            }
            m.parpadeo = float(double(fl) / N);
        }
        previo.LS = std::move(LS[cnt - 1]); previo.LR = std::move(LR[cnt - 1]);
        previo.YS = std::move(YS[cnt - 1]); previo.YR = std::move(YR[cnt - 1]);
    }
    int ups = 0;
    for (size_t k = 1; k < ev.m.size(); k++) if (ev.m[k].par && ev.m[k].rMov > 0.02f) ups++;
    ev.actualizaciones = ups;
    ev.durSeg = double(c.finDe(pos.back()) - c.pts[pos.front()]) * 1e-6;
    return ev;
}

inline Metricas agregar(const Evaluacion& ev, size_t desde, size_t hasta, double fpsEf = 0) {
    Metricas r;
    hasta = std::min(hasta, ev.m.size());
    if (desde >= hasta) return r;
    std::vector<float> ss;
    double motionPairs = 0, ok = 0, corrSum = 0, sS = 0, sR = 0, tSin = 0, paradaMax = 0;
    int pares = 0;
    for (size_t k = desde; k < hasta; k++) {
        const MuestraFrame& m = ev.m[k];
        r.muestras++;
        r.ssim += m.ssim; r.psnr += m.psnr; r.dE += m.dE; r.dEp95 += m.dE95;
        r.detalle += m.detalle; r.gmsd += m.gmsd; r.perdidaInfo += m.perdida;
        r.bandas += m.bandas; r.obsoletas += m.obsoletas;
        ss.push_back(m.ssim);
        r.ssimMin = std::min<double>(r.ssimMin, m.ssim);
        if (m.par) {
            pares++;
            r.parpadeo += m.parpadeo;
            bool mov = m.sMov > 0.6f;
            if (mov) {
                motionPairs++;
                corrSum += m.corr; sS += m.sMov; sR += std::min(m.rMov, 2 * m.sMov);
                // se considera servido si la reproduccion respondio en este paso o en el siguiente
                bool resp = m.rMov > 0.2f * m.sMov;
                if (!resp && k + 1 < hasta && ev.m[k + 1].par && ev.m[k + 1].rMov > 0.2f * m.sMov) resp = true;
                ok += resp;
            }
            double dt = k > desde ? double(m.us - ev.m[k - 1].us) * 1e-6 : 0;
            if (mov && m.rMov <= 0.02f) { tSin += dt; paradaMax = std::max(paradaMax, tSin); }
            else if (m.rMov > 0.02f) tSin = 0;
        }
    }
    double n = r.muestras;
    r.ssim /= n; r.psnr /= n; r.dE /= n; r.dEp95 /= n; r.detalle /= n; r.gmsd /= n; r.perdidaInfo /= n; r.bandas /= n; r.obsoletas /= n;
    std::sort(ss.begin(), ss.end());
    r.ssimP5 = ss[size_t(ss.size() * 0.05)];
    double mu = r.ssim, v = 0; for (float x : ss) v += (x - mu) * (x - mu);
    r.estabilidad = std::sqrt(v / n);
    if (pares) r.parpadeo /= pares;
    r.movCorr = motionPairs ? corrSum / motionPairs : 1.0;
    r.energiaRet = sS > 0 ? sR / sS : 1.0;
    r.fluidez = motionPairs ? ok / motionPairs : 1.0;
    r.paradaMax = paradaMax;
    r.fpsEfectivo = fpsEf;
    return r;
}

// ---------------------------------------------------------------- defectos y a quien se le piden

enum class Responsable { Color, Geometria, Temporal, Presupuesto };

inline const char* nombreMotor(Responsable m) {
    switch (m) {
        case Responsable::Color: return "color";
        case Responsable::Geometria: return "geometria";
        case Responsable::Temporal: return "temporal";
        default: return "presupuesto";
    }
}

struct Objetivos {
    double ssimMin, dEp95Max, detalleMin, parpadeoMax, fluidezMin, bandasMax, obsoletasMax;
};

inline Objetivos objetivosDe(Perfil p) {
    switch (p) {
        case Perfil::Baja: return {0.78, 0.10, 0.50, 0.020, 0.50, 0.25, 0.10};
        case Perfil::Media: return {0.88, 0.06, 0.65, 0.015, 0.60, 0.20, 0.06};
        case Perfil::Alta: return {0.92, 0.04, 0.75, 0.010, 0.70, 0.15, 0.04};
        default: return {0.95, 0.03, 0.82, 0.007, 0.80, 0.10, 0.025};
    }
}

// MAX pide mas que Ultra en todo; si algun valor no se alcanza el informe lo dice, no se baja el liston
inline Objetivos objetivosMax() { return {0.97, 0.02, 0.88, 0.005, 0.88, 0.07, 0.015}; }

struct Defecto {
    std::string nombre;
    Responsable motor;
    double severidad;   // cuanto se pasa del objetivo, relativo
    std::string detalle;
};

inline std::vector<Defecto> diagnosticar(const Metricas& m, const Objetivos& o) {
    std::vector<Defecto> d;
    auto cifra = [](double v) { char b[32]; std::snprintf(b, sizeof b, "%.3f", v); return std::string(b); };
    if (m.dEp95 > o.dEp95Max)
        d.push_back({"color_impreciso", Responsable::Color, (m.dEp95 - o.dEp95Max) / o.dEp95Max, "error de color p95 " + cifra(m.dEp95) + " > " + cifra(o.dEp95Max)});
    if (m.bandas > o.bandasMax)
        d.push_back({"bandas", Responsable::Color, (m.bandas - o.bandasMax) / o.bandasMax, "falsos contornos en degradados: " + cifra(m.bandas)});
    if (m.detalle < o.detalleMin)
        d.push_back({"detalle_perdido", Responsable::Geometria, (o.detalleMin - m.detalle) / o.detalleMin, "retencion de bordes " + cifra(m.detalle) + " < " + cifra(o.detalleMin)});
    if (m.ssim < o.ssimMin)
        d.push_back({"similitud_baja", Responsable::Geometria, (o.ssimMin - m.ssim) / o.ssimMin, "SSIM " + cifra(m.ssim) + " < " + cifra(o.ssimMin)});
    if (m.parpadeo > o.parpadeoMax)
        d.push_back({"parpadeo", Responsable::Temporal, (m.parpadeo - o.parpadeoMax) / o.parpadeoMax, "celdas que parpadean: " + cifra(m.parpadeo)});
    if (m.fluidez < o.fluidezMin)
        d.push_back({"poca_fluidez", Responsable::Temporal, (o.fluidezMin - m.fluidez) / o.fluidezMin, "movimiento servido " + cifra(m.fluidez) + " < " + cifra(o.fluidezMin)});
    if (m.obsoletas > o.obsoletasMax)
        d.push_back({"imagen_vieja", Responsable::Temporal, (m.obsoletas - o.obsoletasMax) / o.obsoletasMax, "celdas muy desactualizadas: " + cifra(m.obsoletas)});
    std::sort(d.begin(), d.end(), [](const Defecto& a, const Defecto& b) { return a.severidad > b.severidad; });
    return d;
}

// ---------------------------------------------------------------- recursos y utilidades de la cola

struct Recursos {
    int hilos = 1;
    long ramLibreKb = 0;
    bool colaEnArchivo = false;
    double estimMb = 0;
    std::string aviso;
};

// decide si los cuadros reducidos caben en memoria o se guardan en un archivo, y cuantos hilos usar
inline Recursos planificarRecursos(long frames, int gw, int gh, int hilosPedidos) {
    Recursos r;
    r.ramLibreKb = ramLibreKb();
    r.hilos = hilosDisponibles(hilosPedidos);
    double bytes = double(frames) * gw * gh * 3;
    r.estimMb = bytes / 1048576.0;
    double tope = r.ramLibreKb > 0 ? double(r.ramLibreKb) * 1024.0 / 4.0 : 400.0 * 1048576.0;
    tope = std::min(tope, 400.0 * 1048576.0);
    r.colaEnArchivo = bytes > tope;
    if (r.colaEnArchivo) {
        char b[160];
        std::snprintf(b, sizeof b, "los cuadros ocupan ~%.0f MB y no se guardan en RAM: se usa un archivo temporal", r.estimMb);
        r.aviso = b;
    }
    return r;
}

// elige los cuadros que se usan respetando un tope de fps, sin tocar los tiempos reales de cada uno
inline std::vector<int> seleccionar(const Cola& c, double fpsTope) {
    std::vector<int> s;
    if (c.n() == 0) return s;
    s.push_back(0);
    double acc = 0;
    for (int i = 1; i < c.n(); i++) {
        double dt = double(c.pts[i] - c.pts[i - 1]) * 1e-6;
        if (fpsTope > 0) {
            acc = std::min(acc + dt * fpsTope, 1.5);
            if (acc < 0.999) continue;
            acc -= 1.0;
        }
        s.push_back(i);
    }
    return s;
}

inline void reducirCola(const Cola& src, Cola& dst, int gw, int gh) {
    dst.abrirMemoria(gw, gh);
    std::vector<u8> in(src.bytesCuadro()), rgba(size_t(src.W) * src.H * 4, 255), out(size_t(gw) * gh * 3);
    for (int i = 0; i < src.n(); i++) {
        src.leer(i, in.data());
        for (size_t k = 0; k < size_t(src.W) * src.H; k++) { rgba[k * 4] = in[k * 3]; rgba[k * 4 + 1] = in[k * 3 + 1]; rgba[k * 4 + 2] = in[k * 3 + 2]; }
        reducirRgba(rgba.data(), src.W, src.H, gw, gh, {0, 0, 0}, out.data());
        dst.anadir(out.data(), src.pts[i]);
    }
    dst.finUs = src.finUs;
}

// puntos donde se parte el video en tramos independientes (se pueden planear en paralelo y retomar por separado)
inline std::vector<int> segmentosDe(const Analisis& an, int n, int segMax) {
    std::vector<int> b{0};
    if (segMax <= 0) { b.push_back(n); return b; }
    int ini = 0;
    while (n - ini > segMax + segMax / 4) {
        int corte = -1;
        for (int i = ini + segMax / 2; i <= ini + segMax && i < n; i++) if (an.corte[i]) corte = i;
        int fin = corte > 0 ? corte : ini + segMax;
        b.push_back(fin);
        ini = fin;
    }
    b.push_back(n);
    return b;
}

// ---------------------------------------------------------------- checkpoint

class Checkpoint {
public:
    Checkpoint(std::string ruta, u64 huella) : ruta_(std::move(ruta)), huella_(huella) {}
    ~Checkpoint() { if (f_) std::fclose(f_); }

    // lee los trozos validos del archivo. lo que este roto o sea de otra configuracion se descarta y el archivo se reescribe limpio
    std::vector<TrozoOut> cargar(std::string& info) {
        std::vector<TrozoOut> ok;
        bool limpio = true;
        if (FILE* f = std::fopen(ruta_.c_str(), "rb")) {
            char mg[4]; u64 h = 0; u32 res = 0;
            bool cab = std::fread(mg, 1, 4, f) == 4 && std::memcmp(mg, "SCK1", 4) == 0 && std::fread(&h, 8, 1, f) == 1 && std::fread(&res, 4, 1, f) == 1;
            if (!cab) { info = "checkpoint ilegible: se empieza de cero"; limpio = false; }
            else if (h != huella_) { info = "checkpoint de otra configuracion o de otro video: se descarta"; limpio = false; }
            else {
                for (;;) {
                    u32 mag = 0;
                    if (std::fread(&mag, 4, 1, f) != 1) break;
                    if (mag != 0x5A4F5254u) { limpio = false; break; }
                    TrozoOut t; u32 largo = 0, crc = 0; i64 o64[3]; double g = 0;
                    bool lee = std::fread(&t.ini, 4, 1, f) == 1 && std::fread(&t.fin, 4, 1, f) == 1 && std::fread(&t.capas, 4, 1, f) == 1 &&
                               std::fread(&t.omitidas, 4, 1, f) == 1 && std::fread(&t.nSetup, 4, 1, f) == 1 && std::fread(&t.tUs, 8, 1, f) == 1 &&
                               std::fread(o64, 8, 3, f) == 3 && std::fread(&g, 8, 1, f) == 1 && std::fread(&largo, 4, 1, f) == 1 && std::fread(&crc, 4, 1, f) == 1;
                    if (!lee || largo > (512u << 20)) { limpio = false; break; }
                    t.texto.resize(largo);
                    if (largo && std::fread(&t.texto[0], 1, largo, f) != largo) { limpio = false; break; }
                    if (crc32(t.texto.data(), t.texto.size()) != crc) { limpio = false; break; }
                    t.objetos = o64[0]; t.disparadores = o64[1]; t.grupos = o64[2]; t.ganancia = g; t.crc = crc;
                    Verificacion v;
                    if (!parsearNivel(t.texto, t.objs, v) || t.fin <= t.ini || t.ini < 0) { limpio = false; break; }
                    ok.push_back(std::move(t));
                }
                if (limpio) info = ok.empty() ? "" : "checkpoint valido";
                else if (info.empty()) info = "el final del checkpoint estaba danado: se conserva lo verificado";
            }
            std::fclose(f);
            if (info.find("descarta") != std::string::npos || info.find("ilegible") != std::string::npos) ok.clear();
        }
        // reescribir limpio si hubo algo raro o no existia
        if (!limpio || !archivoExiste()) reescribir(ok);
        f_ = std::fopen(ruta_.c_str(), "ab");
        return ok;
    }

    void anexar(const TrozoOut& t) {
        std::lock_guard<std::mutex> g(mx_);
        if (f_) escribirRegistro(f_, t);
        if (f_) std::fflush(f_);
    }

private:
    std::string ruta_;
    u64 huella_;
    std::FILE* f_ = nullptr;
    std::mutex mx_;

    bool archivoExiste() const {
        FILE* f = std::fopen(ruta_.c_str(), "rb");
        if (!f) return false;
        std::fclose(f);
        return true;
    }
    static void escribirRegistro(FILE* f, const TrozoOut& t) {
        u32 mag = 0x5A4F5254u, largo = u32(t.texto.size()), crc = crc32(t.texto.data(), t.texto.size());
        i64 o64[3] = {t.objetos, t.disparadores, t.grupos};
        std::fwrite(&mag, 4, 1, f); std::fwrite(&t.ini, 4, 1, f); std::fwrite(&t.fin, 4, 1, f); std::fwrite(&t.capas, 4, 1, f);
        std::fwrite(&t.omitidas, 4, 1, f); std::fwrite(&t.nSetup, 4, 1, f); std::fwrite(&t.tUs, 8, 1, f);
        std::fwrite(o64, 8, 3, f); std::fwrite(&t.ganancia, 8, 1, f); std::fwrite(&largo, 4, 1, f); std::fwrite(&crc, 4, 1, f);
        if (largo) std::fwrite(t.texto.data(), 1, largo, f);
    }
    void reescribir(const std::vector<TrozoOut>& ts) {
        FILE* f = std::fopen(ruta_.c_str(), "wb");
        if (!f) return;
        u32 res = 0;
        std::fwrite("SCK1", 1, 4, f); std::fwrite(&huella_, 8, 1, f); std::fwrite(&res, 4, 1, f);
        for (auto& t : ts) escribirRegistro(f, t);
        std::fclose(f);
    }
};

// ---------------------------------------------------------------- resultado, bitacora y benchmark

struct Decision { std::string quien, texto; };

struct Bench {
    std::map<std::string, double> etapas;
    double totalSeg = 0, cpuSeg = 0, usoCpu = 0;
    long picoRamKb = 0;
    long objetos = 0, disparadores = 0, grupos = 0, bytesNivel = 0;
    int nCuadros = 0, nTrozos = 0, nCapas = 0;
    long visiblesPico = 0;          // objetos a la vez en pantalla al final del trozo mas cargado
    double visiblesMedio = 0;
    double msPorCuadro = 0, msTrozoMax = 0;
    double errTemporalMaxUs = 0;
    int errores = 0, reparaciones = 0;
    std::vector<std::string> optimizaciones;
    std::string cuello;
};

struct Resultado {
    bool ok = false, cancelado = false, cabe = true;
    std::string error;
    Ajustes ajustes;
    Param p;
    std::vector<TrozoOut> trozos;
    std::vector<ObjP> objs;
    std::string nivel;
    Metricas met;
    std::vector<Metricas> metTrozo;
    std::vector<Defecto> defectos;
    Verificacion ver;
    long objetos = 0, disparadores = 0, grupos = 0;
    long estimado = 0;                 // solo cuando se pidio estimar
    long necesarios = 0;               // con ajustes fijados a mano: presupuesto que haria falta (0 = no aplica)
    std::vector<Decision> decisiones;
    Bench bench;
    int reanudados = 0;
    int cuadrosUsados = 0;
    double duracionSeg = 0;
};

inline std::string jsonEsc(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if (c == '\n') o += "\\n"; else o += c; }
    return o;
}

inline std::string aJson(const Resultado& r) {
    char b[512];
    std::string j = "{\n";
    auto num = [&](const char* k, double v, const char* fmt = "%.4f") {
        std::snprintf(b, sizeof b, fmt, v);
        j += "  \"" + std::string(k) + "\": " + b + ",\n";
    };
    j += "  \"perfil\": \"" + std::string(nombrePerfil(r.ajustes.perfil)) + "\",\n";
    j += std::string("  \"max\": ") + (r.ajustes.max ? "true" : "false") + ",\n";
    num("rejilla_ancho", r.p.gw, "%.0f"); num("rejilla_alto", r.p.gh, "%.0f");
    num("duracion_s", r.duracionSeg, "%.2f"); num("cuadros_usados", r.cuadrosUsados, "%.0f");
    num("objetos_dibujados", double(r.objetos), "%.0f"); num("disparadores", double(r.disparadores), "%.0f");
    num("objetos_totales", double(r.objetos + r.disparadores), "%.0f"); num("grupos", double(r.grupos), "%.0f");
    num("bytes_nivel", double(r.bench.bytesNivel), "%.0f");
    num("trozos", r.bench.nTrozos, "%.0f"); num("capas", r.bench.nCapas, "%.0f");
    num("visibles_pico", double(r.bench.visiblesPico), "%.0f"); num("visibles_medio", r.bench.visiblesMedio, "%.0f");
    num("ssim", r.met.ssim); num("ssim_min", r.met.ssimMin); num("psnr_db", r.met.psnr, "%.2f");
    num("dE_oklab_medio", r.met.dE); num("dE_oklab_p95", r.met.dEp95);
    num("detalle_bordes", r.met.detalle); num("perdida_info", r.met.perdidaInfo);
    num("parpadeo", r.met.parpadeo); num("fluidez", r.met.fluidez); num("parada_max_s", r.met.paradaMax, "%.3f");
    num("bandas", r.met.bandas); num("celdas_viejas", r.met.obsoletas);
    num("error_temporal_max_us", r.bench.errTemporalMaxUs, "%.1f");
    num("tiempo_total_s", r.bench.totalSeg, "%.3f"); num("cpu_s", r.bench.cpuSeg, "%.3f"); num("uso_cpu", r.bench.usoCpu, "%.2f");
    num("pico_ram_mb", r.bench.picoRamKb / 1024.0, "%.1f"); num("ms_por_cuadro", r.bench.msPorCuadro, "%.2f");
    num("errores_validacion", r.bench.errores, "%.0f"); num("reparaciones", r.bench.reparaciones, "%.0f");
    j += "  \"etapas_s\": {";
    bool prim = true;
    for (auto& kv : r.bench.etapas) { std::snprintf(b, sizeof b, "%s\"%s\": %.3f", prim ? "" : ", ", kv.first.c_str(), kv.second); j += b; prim = false; }
    j += "},\n  \"cuello_de_botella\": \"" + jsonEsc(r.bench.cuello) + "\",\n  \"optimizaciones\": [";
    for (size_t i = 0; i < r.bench.optimizaciones.size(); i++) j += (i ? ", \"" : "\"") + jsonEsc(r.bench.optimizaciones[i]) + "\"";
    j += "]\n}\n";
    return j;
}

struct Opciones {
    std::function<bool(const char* etapa, double frac, double etaSeg)> progreso;   // false = cancelar. se llama desde varios hilos
    std::string checkpoint;
    LimitesNivel lim;
    int maxEval = 480;
    int segMax = 900;
    double maxSegOpt = 0;           // tope de tiempo para la optimizacion (0 = sin tope)
    int abortarTrasTrozos = -1;     // solo pruebas: corta el proceso como si se hubiera caido
    bool soloEstimar = false;
    long limiteRamKb = 0;
    int etapasPrevias = 0;          // etapas que el que llama ya conto antes (por ejemplo decodificar), solo afecta al texto "Etapa x de y"
};

// ---------------------------------------------------------------- el motor

inline Param modificarParam(Param p, const std::string& defecto, double f) {
    if (defecto == "color_impreciso") {
        p.colores = std::min(64, int(std::lround(p.colores * (1 + 0.25 * f)))); p.tolCubre *= float(1 - 0.3 * f); p.hys *= 0.85f;
    } else if (defecto == "bandas") {
        p.colores = std::min(64, int(std::lround(p.colores * (1 + 0.35 * f))));
    } else if (defecto == "detalle_perdido" || defecto == "similitud_baja") {
        p.tolCubre *= float(std::max(0.1, 1 - 0.4 * f)); p.lambda *= std::max(0.2, 1 - 0.3 * f); p.hys *= 0.85f;
    } else if (defecto == "parpadeo") {
        p.hys *= float(1 + 0.5 * f); p.lambda *= 1 + 0.2 * f;
    } else if (defecto == "poca_fluidez" || defecto == "imagen_vieja") {
        p.lambda *= std::max(0.15, 1 - 0.4 * f); p.tau *= std::max(0.2, 1 - 0.3 * f);
    }
    return p;
}

// valor "malo" de cada defecto (menor es mejor) y la escala del objetivo para medir mejoras relativas
inline double maloDe(const Metricas& m, const std::string& d) {
    if (d == "color_impreciso") return m.dEp95;
    if (d == "bandas") return m.bandas;
    if (d == "detalle_perdido") return -m.detalle;
    if (d == "similitud_baja") return -m.ssim;
    if (d == "parpadeo") return m.parpadeo;
    if (d == "poca_fluidez") return -m.fluidez;
    if (d == "imagen_vieja") return m.obsoletas;
    return 0;
}

inline double escalaDe(const Objetivos& o, const std::string& d) {
    if (d == "color_impreciso") return o.dEp95Max;
    if (d == "bandas") return o.bandasMax;
    if (d == "detalle_perdido") return o.detalleMin;
    if (d == "similitud_baja") return o.ssimMin;
    if (d == "parpadeo") return o.parpadeoMax;
    if (d == "poca_fluidez") return o.fluidezMin;
    return o.obsoletasMax;
}

// el cambio solo se conserva si mejora lo pedido sin empeorar lo demas mas alla de una tolerancia
inline bool noEmpeora(const Metricas& a, const Metricas& b, const std::string& salvo) {
    if (salvo != "similitud_baja" && b.ssim < a.ssim - 0.012) return false;
    if (salvo != "color_impreciso" && b.dEp95 > a.dEp95 * 1.06 + 0.002) return false;
    if (salvo != "detalle_perdido" && b.detalle < a.detalle - 0.02) return false;
    if (salvo != "parpadeo" && b.parpadeo > a.parpadeo + 0.003) return false;
    if (salvo != "poca_fluidez" && b.fluidez < a.fluidez - 0.04) return false;
    if (salvo != "imagen_vieja" && b.obsoletas > a.obsoletas + 0.01) return false;
    if (salvo != "bandas" && b.bandas > a.bandas + 0.03) return false;
    return true;
}

class Motor {
public:
    Motor(const Cola& c, const InfoFuente& f, const Ajustes& a, const Opciones& op = Opciones(), const Disposicion& d = Disposicion())
        : cola0_(&c), f_(f), a_(a), op_(op), d_(d) {}

    void cancelar() { cancel_ = true; }

    Resultado correr() {
        reloj_.reiniciar();
        presPasadas_ = 0; gMax_ = 0; estInicial_ = -1;
        const double cpu0 = cpuSeg();
        Resultado& r = r_;
        r.ajustes = a_;
        int sw = f_.ancho > 0 ? f_.ancho : cola0_->W, sh = f_.alto > 0 ? f_.alto : cola0_->H;
        p_ = paramDe(a_, sw, sh);
        p_.gw = cola0_->W; p_.gh = cola0_->H;
        p_.celda = std::min(560.0 / p_.gw, 312.0 / p_.gh);
        ladoActual_ = a_.ladoLargo > 0 ? a_.ladoLargo : (a_.max ? tablaMax() : tablaPerfil(a_.perfil)).lado;
        lamBase_ = p_.lambda;
        if (cola0_->n() == 0) { r.error = "no hay cuadros"; return r; }

        Cronometro et;
        sel_ = seleccionar(cola(), p_.fpsTope);
        an_ = analizar(cola(), sel_, p_.hilos, [&](double f) { return avance("analisis", f); });
        if (cancel_) return fin(cpu0, true);
        r.bench.etapas["analisis"] = et.seg();
        r.duracionSeg = double(cola().finUs) * 1e-6;
        {
            char b[220];
            std::snprintf(b, sizeof b, "%d cuadros usados de %d en la cola, %d cortes de escena, %.0f%% de cuadros casi quietos, fuente %.2f fps (%s)",
                          int(sel_.size()), cola().n(), an_.nCortes, an_.estatico * 100, f_.fpsMediana, f_.vfr ? "frecuencia variable" : "frecuencia constante");
            nota("analizador", b);
        }
        if (!avance("analisis", 1.0)) return fin(cpu0, true);

        et.reiniciar();
        bool cabe = ajustarPresupuesto();
        r.bench.etapas["presupuesto"] = et.seg();
        if (cancel_) return fin(cpu0, true);
        r.p = p_;
        if (!cabe) {
            r.cabe = false;
            char b[420];
            // sin ajustes fijados tampoco se obliga a bajar la calidad: se dice cuantos objetos hacen falta para mantener la del perfil
            if (r.necesarios == 0 && estInicial_ > 0) marcarNecesarios(estInicial_, 0.90);
            if (r.necesarios > 0 && a_.fijarManual)
                std::snprintf(b, sizeof b, "con los ajustes que fijaste se necesitan unos %ld objetos y el limite es %ld (faltan %ld). No se redujo nada por cuenta propia",
                              r.necesarios, a_.presupuesto, std::max(1L, r.necesarios - a_.presupuesto));
            else if (r.necesarios > 0)
                std::snprintf(b, sizeof b, "no cabe en %ld objetos ni con el recorte maximo permitido del perfil (estimado %ld). Para mantener la calidad del perfil harian falta unos %ld objetos (faltan %ld)",
                              a_.presupuesto, r.estimado, r.necesarios, std::max(1L, r.necesarios - a_.presupuesto));
            else
                std::snprintf(b, sizeof b, "no cabe en %ld objetos ni con el recorte maximo permitido del perfil (estimado %ld). Opciones: perfil mas bajo, limite mayor, o un video mas corto",
                              a_.presupuesto, r.estimado);
            r.error = b;
            nota("presupuesto", r.error);
            return fin(cpu0, false);
        }
        if (op_.soloEstimar) { r.ok = true; return fin(cpu0, false); }

        // plan y emision por trozos
        et.reiniciar();
        std::vector<TrozoOut> ts;
        {
            std::unique_ptr<Checkpoint> ck;
            if (!op_.checkpoint.empty()) ck.reset(new Checkpoint(op_.checkpoint, huella()));
            if (!planificarTodo(p_, ck.get(), ts, "plan")) return fin(cpu0, true);
        }
        r.bench.etapas["plan"] = et.seg();
        r.trozos = ts;

        // revision de cada trozo y optimizacion iterativa
        et.reiniciar();
        std::vector<EvTrozo> evs(ts.size());
        std::vector<Param> pcs(ts.size(), p_);
        {
            std::atomic<int> revisados{0};
            const double nT = double(std::max<size_t>(1, ts.size()));
            paraleloFor(int(ts.size()), p_.hilos, [&](int i) {
                if (cancel_) return;
                evs[i] = evaluarTrozo(ts[i]);
                avance("revision", double(++revisados) / nT);
            });
        }
        if (!avance("revision", 1.0)) return fin(cpu0, true);
        r.bench.etapas["revision"] = et.seg();

        et.reiniciar();
        optimizar(ts, evs, pcs);
        r.bench.etapas["optimizacion"] = et.seg();
        if (cancel_) return fin(cpu0, true);
        r.trozos = ts;
        if (a_.fijarManual && contar(ts) > a_.presupuesto) {
            // lo estimado cabia pero el plan real no: con ajustes fijos no se recorta, se pregunta
            marcarNecesarios(contar(ts), 0.97);
            r.cabe = false;
            r.error = "con los ajustes que fijaste el nivel real tiene " + std::to_string(contar(ts)) + " objetos y el limite es " + std::to_string(a_.presupuesto)
                      + " (hace falta un limite de unos " + std::to_string(r.necesarios) + "). No se redujo nada por cuenta propia";
            return fin(cpu0, false);
        }

        // ensamblado, validacion y reparacion
        et.reiniciar();
        avance("validacion", 0.0);
        std::vector<ObjP> objs = ensamblar(ts);
        avance("validacion", 0.15);
        std::string nivel = serializarTodo(objs, d_);
        avance("validacion", 0.45);
        std::vector<ObjP> leidos;
        Verificacion ver;
        parsearNivel(nivel, leidos, ver);
        avance("validacion", 0.7);
        validarObjetos(leidos, d_, p_, op_.lim, ver);
        if (!avance("validacion", 0.9)) return fin(cpu0, true);
        r.bench.errores = ver.errores;
        for (auto& h : ver.items) if (h.error) nota("validador", "[" + h.codigo + "] " + h.texto);
        int pasadas = 0;
        while (!ver.limpio() && pasadas < 3) {
            int cam = repararObjetos(leidos, d_, op_.lim);
            r.bench.reparaciones += cam;
            Verificacion v2;
            validarObjetos(leidos, d_, p_, op_.lim, v2);
            nota("validador", "reparacion " + std::to_string(pasadas + 1) + ": " + std::to_string(cam) + " cambios, quedan " + std::to_string(v2.errores) + " errores");
            ver = v2; pasadas++;
            if (cam == 0) break;
        }
        if (pasadas) nivel = serializarTodo(leidos, d_);
        r.ver = ver;
        r.bench.etapas["validacion"] = et.seg();
        avance("validacion", 1.0);
        if (!ver.limpio()) {
            r.error = "el nivel generado no pasa la validacion y no se pudo reparar";
            r.objs = leidos;
            return fin(cpu0, false);
        }
        r.objs = leidos;
        r.nivel = nivel;
        for (auto& t : ts) { r.objetos += t.objetos; r.disparadores += t.disparadores; r.grupos += t.grupos; }
        r.disparadores += 1;   // el del fondo
        r.bench.bytesNivel = long(nivel.size());

        // revision final sobre el nivel completo, tal como lo reproduciria el juego
        et.reiniciar();
        {
            Reproductor rp(leidos, d_, p_.gw, p_.gh, p_.celda);
            FuenteRec rec = [&](i64 us, std::vector<u8>& out) { rp.avanzarA(d_.xDe(us)); rp.dibujar(out); };
            Evaluacion ev = evaluar(cola(), rec, p_.hilos, op_.maxEval, 0, -1, [&](double f) { return avance("evaluacion", f); });
            if (cancel_) return fin(cpu0, true);
            long capas = 0; for (auto& t : ts) capas += long(t.capas);
            double fpsEf = r.duracionSeg > 0 ? double(capas + long(ts.size())) / r.duracionSeg : 0;
            r.met = agregar(ev, 0, ev.m.size(), fpsEf);
        }
        r.metTrozo.clear();
        for (auto& e : evs) r.metTrozo.push_back(e.met);
        r.defectos = diagnosticar(r.met, a_.max ? objetivosMax() : objetivosDe(a_.perfil));
        r.bench.etapas["evaluacion"] = et.seg();

        // precision temporal: cada disparador de capa tiene que caer en el instante de un cuadro de la fuente
        {
            double peor = 0;
            for (auto& o : leidos) {
                if (o.id != d_.idMover && o.id != d_.idCamara) continue;
                double us = (o.x - d_.xInicio) / d_.vel * 1e6;
                if (o.x < d_.xInicio) continue;
                auto it = std::lower_bound(cola().pts.begin(), cola().pts.end(), i64(std::llround(us)));
                double e = 1e18;
                if (it != cola().pts.end()) e = std::min(e, std::fabs(double(*it) - us));
                if (it != cola().pts.begin()) e = std::min(e, std::fabs(double(*(it - 1)) - us));
                peor = std::max(peor, e);
            }
            r.bench.errTemporalMaxUs = peor;
        }
        r.ok = true;
        return fin(cpu0, false);
    }

private:
    struct EvTrozo { Evaluacion ev; Metricas met; };

    const Cola* cola0_;
    std::unique_ptr<Cola> prop_;
    InfoFuente f_;
    Ajustes a_;
    Opciones op_;
    Disposicion d_;
    Param p_;
    int ladoActual_ = 96;
    double lamBase_ = 0.1;
    std::vector<int> sel_;
    Analisis an_;
    std::atomic<bool> cancel_{false};
    std::mutex mxProg_;
    Cronometro reloj_;
    Resultado r_;
    std::vector<TrozoOut> cache_;
    Param cacheParam_;
    bool cacheValida_ = false;

    const Cola& cola() const { return prop_ ? *prop_ : *cola0_; }

    void nota(const std::string& q, const std::string& t) { r_.decisiones.push_back({q, t}); }

    // Etapas en el orden en que corren. Los pesos son el reparto del tiempo medido con tests/etapas.cpp en GIF reales
    // (ver PRUEBAS.md); en MAX casi todo el tiempo se va en buscar la exigencia que cabe, y eso cambia el reparto.
    struct DefEtapa { const char* clave; const char* texto; double pesoNormal, pesoMax; };
    static constexpr int kEtapas = 7;
    static const DefEtapa* defEtapas() {
        static const DefEtapa t[kEtapas] = {
            {"analisis", "Analizando los cuadros", 1, 0.5},
            {"presupuesto", "Ajustando al limite de objetos", 27, 52},
            {"plan", "Construyendo el nivel", 27, 12},
            {"revision", "Revisando cada trozo", 22, 7},
            {"optimizacion", "Mejorando la calidad", 2, 17},
            {"validacion", "Validando objetos y triggers", 2, 1},
            {"evaluacion", "Comprobando el resultado final", 19, 10.5},
        };
        return t;
    }
    int presPasadas_ = 0;   // estimaciones completas ya hechas en la etapa de presupuesto
    long estInicial_ = -1;  // objetos estimados con la calidad que se pidio, sin recortes
    double gMax_ = 0;       // la barra nunca retrocede

    // no se sabe de antemano cuantas pruebas hacen falta para ajustar el limite: la barra avanza con cada una y se acerca a
    // su tope sin llegar hasta que la etapa termina de verdad
    double localPres(double f) const {
        const double u = presPasadas_ + std::min(1.0, std::max(0.0, f));
        return u / (u + (p_.max ? 2.0 : 1.5));
    }

    // frac es el avance dentro de la etapa; al exterior sale el avance global del motor (0..1) con un texto que dice en que etapa va
    bool avance(const char* etapa, double frac) {
        std::lock_guard<std::mutex> g(mxProg_);
        if (cancel_) return false;
        if (op_.limiteRamKb && picoRamKb() > op_.limiteRamKb) {
            r_.error = "se alcanzo el limite de memoria configurado; el proceso se detiene para no dañar el juego";
            cancel_ = true; return false;
        }
        if (op_.progreso) {
            const DefEtapa* d = defEtapas();
            double total = 0, base = 0, peso = 0;
            int num = 0, cuenta = 0, actual = -1;
            for (int i = 0; i < kEtapas; i++) {
                if (op_.soloEstimar && i >= 2) break;
                cuenta++;
                const double pw = p_.max ? d[i].pesoMax : d[i].pesoNormal;
                total += pw;
                if (actual < 0 && std::strcmp(d[i].clave, etapa) == 0) { actual = i; peso = pw; num = cuenta; }
                else if (actual < 0) base += pw;
            }
            frac = std::min(1.0, std::max(0.0, frac));
            double g = actual >= 0 && total > 0 ? (base + peso * frac) / total : frac;
            g = std::min(0.999, std::max(g, gMax_));
            gMax_ = g;
            char lbl[160];
            if (actual < 0) std::snprintf(lbl, sizeof lbl, "%s", etapa);
            else if (std::strcmp(etapa, "presupuesto") == 0) {
                // frac mezcla las pruebas ya hechas con el avance de la actual (localPres); se separa para mostrar cuanto va de esta prueba
                const double k = p_.max ? 2.0 : 1.5;
                const double u = frac < 0.999 ? k * frac / (1.0 - frac) : double(presPasadas_) + 1.0;
                const double enPrueba = std::min(1.0, std::max(0.0, u - double(presPasadas_)));
                std::snprintf(lbl, sizeof lbl, "Etapa %d de %d: %s (prueba %d, %.0f%%)", num + op_.etapasPrevias, cuenta + op_.etapasPrevias, d[actual].texto, presPasadas_ + 1, enPrueba * 100.0);
            }
            else std::snprintf(lbl, sizeof lbl, "Etapa %d de %d: %s (%.0f%%)", num + op_.etapasPrevias, cuenta + op_.etapasPrevias, d[actual].texto, frac * 100.0);
            const double el = reloj_.seg();
            const double eta = g > 0.04 ? el * (1 - g) / g : -1;
            if (!op_.progreso(lbl, g, eta)) cancel_ = true;
        }
        return !cancel_;
    }

    Resultado fin(double cpu0, bool cancelado) {
        Resultado& r = r_;
        r.cancelado = cancelado && cancel_;
        if (r.cancelado && r.error.empty()) r.error = "cancelado";
        r.p = p_;
        r.cuadrosUsados = int(sel_.size());
        Bench& b = r.bench;
        b.totalSeg = reloj_.seg();
        b.cpuSeg = cpuSeg() - cpu0;
        b.usoCpu = b.totalSeg > 0 ? b.cpuSeg / b.totalSeg : 0;
        b.picoRamKb = picoRamKb();
        b.objetos = r.objetos; b.disparadores = r.disparadores; b.grupos = r.grupos;
        b.nCuadros = int(sel_.size());
        b.nTrozos = int(r.trozos.size());
        for (auto& t : r.trozos) {
            b.nCapas += t.capas;
            b.visiblesPico = std::max(b.visiblesPico, t.objetos);
            b.visiblesMedio += double(t.objetos);
        }
        if (!r.trozos.empty()) b.visiblesMedio /= double(r.trozos.size());
        b.msPorCuadro = sel_.empty() ? 0 : 1000.0 * (b.etapas.count("plan") ? b.etapas["plan"] : 0) / double(sel_.size());
        double mx = 0;
        for (auto& kv : b.etapas) if (kv.second > mx) { mx = kv.second; b.cuello = kv.first; }
        if (mx > 0 && b.totalSeg > 0) {
            char s[96]; std::snprintf(s, sizeof s, " (%.0f%% del tiempo)", 100 * mx / b.totalSeg);
            b.cuello += s;
        }
        return r;
    }

    u64 huella() const {
        char b[640];
        const Cola& c = cola();
        std::snprintf(b, sizeof b, "SC1|%d|%d|%d|%d|%d|%ld|%d|%dx%d|%.5f|%.5f|%.6f|%.5f|%.4f|%.2f|%d|%d|%d|%d|%.2f|%.2f", int(a_.perfil), a_.max, a_.fps, a_.ladoLargo, a_.colores,
                      a_.presupuesto, int(a_.fondo[0]) * 65536 + a_.fondo[1] * 256 + a_.fondo[2], p_.gw, p_.gh, p_.celda, double(p_.hys), double(p_.tolCubre), p_.lambda, p_.tau,
                      p_.wTrig, p_.colores, p_.maxCapas, p_.max, op_.segMax, d_.vel, d_.espacioX);
        u64 h = fnv64(b, std::strlen(b));
        int n = c.n();
        h = fnv64(&n, sizeof n, h);
        h = fnv64(&c.finUs, sizeof c.finUs, h);
        u32 cp = crc32(c.pts.data(), c.pts.size() * sizeof(i64));
        h = fnv64(&cp, sizeof cp, h);
        std::vector<u8> tmp(c.bytesCuadro());
        for (int i : {0, n / 2, n - 1}) { c.leer(i, tmp.data()); u32 cf = crc32(tmp.data(), tmp.size()); h = fnv64(&cf, sizeof cf, h); }
        u32 cs = crc32(sel_.data(), sel_.size() * sizeof(int));
        return fnv64(&cs, sizeof cs, h);
    }

    TrozoOut emitirLocal(const Trozo& t, const Param& p) const {
        TrozoOut o;
        int g = 1, ns = 0;
        o.objs = objetosDeTrozo(t, g, p, d_, &ns);
        o.ini = t.ini; o.fin = t.fin; o.tUs = t.tUs; o.capas = int(t.capas.size());
        o.objetos = t.objetos; o.disparadores = t.disparadores; o.grupos = g - 1;
        o.ganancia = t.gananciaTotal; o.omitidas = t.omitidas; o.nSetup = ns;
        o.texto = serializarTodo(o.objs, d_);
        o.crc = crc32(o.texto.data(), o.texto.size());
        return o;
    }

    std::vector<ObjP> ensamblar(const std::vector<TrozoOut>& ts) const {
        std::vector<ObjP> out;
        size_t tot = 1; for (auto& t : ts) tot += t.objs.size();
        out.reserve(tot);
        { ObjP o; o.id = d_.idColor; o.x = d_.xPrelude; o.y = 45; o.objetivo = d_.canalFondo; out.push_back(o); }
        int base = 0;
        for (size_t i = 0; i < ts.size(); i++) {
            for (size_t k = 0; k < ts[i].objs.size(); k++) {
                ObjP q = ts[i].objs[k];
                if (q.id == d_.idObjeto) { q.x += d_.espacioX * double(i); if (q.grupo) q.grupo += base; }
                else if (q.id == d_.idMover || q.id == d_.idCamara) q.objetivo += base;
                if (i == 0 && int(k) < ts[i].nSetup) q.x = d_.xPrelude;
                out.push_back(q);
            }
            base += int(ts[i].grupos);
        }
        return out;
    }

    EvTrozo evaluarTrozo(const TrozoOut& t) const {
        EvTrozo e;
        const Cola& c = cola();
        Reproductor rp(t.objs, d_, p_.gw, p_.gh, p_.celda);
        FuenteRec rec = [&](i64 us, std::vector<u8>& out) { rp.avanzarA(d_.xDe(us)); rp.dibujar(out); };
        int a = sel_[size_t(t.ini)], b = t.fin < int(sel_.size()) ? sel_[size_t(t.fin)] : c.n();
        e.ev = evaluar(c, rec, 1, 160, a, b);
        double dur = double(c.finDe(b - 1) - c.pts[a]) * 1e-6;
        e.met = agregar(e.ev, 0, e.ev.m.size(), dur > 0 ? double(t.capas + 1) / dur : 0);
        return e;
    }

    // etapa: nombre con el que se informa el avance ("plan" o "presupuesto"); nullptr = sin informar
    bool planificarTodo(const Param& p, Checkpoint* ck, std::vector<TrozoOut>& out, const char* etapa) {
        const Cola& c = cola();
        const int n = int(sel_.size());
        std::vector<int> seg = segmentosDe(an_, n, op_.segMax);
        const int nSeg = int(seg.size()) - 1;
        std::vector<std::vector<TrozoOut>> porSeg;
        porSeg.resize(size_t(nSeg));
        std::atomic<int> hechos{0}, listos{0};
        std::atomic<bool> abortado{false};
        if (ck) {
            std::string info;
            std::vector<TrozoOut> previos = ck->cargar(info);
            if (!info.empty()) nota("checkpoint", info);
            for (int s = 0; s < nSeg; s++) {
                std::vector<TrozoOut*> cand;
                for (auto& t : previos) if (t.ini >= seg[s] && t.ini < seg[s + 1]) cand.push_back(&t);
                std::sort(cand.begin(), cand.end(), [](const TrozoOut* a, const TrozoOut* b) { return a->ini < b->ini; });
                int pos = seg[s];
                for (auto* t : cand) {
                    if (t->ini != pos || t->fin > seg[s + 1]) continue;
                    porSeg[size_t(s)].push_back(*t);
                    pos = t->fin; hechos += t->fin - t->ini; r_.reanudados++;
                }
            }
            if (r_.reanudados) nota("checkpoint", "se retoman " + std::to_string(r_.reanudados) + " trozos ya verificados");
        }
        paraleloFor(nSeg, p.hilos, [&](int s) {
            int pos = porSeg[size_t(s)].empty() ? seg[s] : porSeg[size_t(s)].back().fin;
            Planificador pl(c, sel_, p, an_);
            while (pos < seg[s + 1]) {
                if (cancel_ || abortado) break;
                Trozo t = pl.planearTrozo(pos, seg[s + 1]);
                TrozoOut o = emitirLocal(t, p);
                if (ck) ck->anexar(o);
                pos = t.fin;
                hechos += t.fin - t.ini;
                porSeg[size_t(s)].push_back(std::move(o));
                int k = ++listos;
                if (op_.abortarTrasTrozos >= 0 && k >= op_.abortarTrasTrozos) abortado = true;
                if (etapa && !avance(etapa, std::strcmp(etapa, "plan") == 0 ? double(hechos) / std::max(1, n) : localPres(double(hechos) / std::max(1, n)))) break;
            }
        });
        if (abortado) { cancel_ = true; r_.error = "proceso interrumpido"; return false; }
        if (cancel_) return false;
        out.clear();
        long grupos = 0;
        for (auto& v : porSeg) for (auto& t : v) { grupos += t.grupos; out.push_back(t); }
        int cubierto = 0;
        for (auto& t : out) cubierto += t.fin - t.ini;
        if (cubierto != n) { r_.error = "el plan no cubre todos los cuadros (" + std::to_string(cubierto) + " de " + std::to_string(n) + ")"; return false; }
        if (grupos + 2 > d_.maxGrupo) {
            r_.cabe = false;
            r_.error = "se necesitan " + std::to_string(grupos) + " grupos y GD solo permite " + std::to_string(d_.maxGrupo);
            return false;
        }
        return true;
    }

    long contar(const std::vector<TrozoOut>& ts) const {
        long n = 1;
        for (auto& t : ts) n += t.objetos + t.disparadores;
        return n;
    }

    // cuantos objetos hara falta con estos parametros. si el video es corto se planea entero y queda en cache
    // la primera estimacion es la de lo que pidio el usuario, antes de recortar nada: de ahi sale cuantos objetos hacen falta
    // para conservar esa calidad cuando no cabe en el limite
    long estimarObjetos(const Param& p) {
        const long e = estimarObjetosReal(p);
        if (e > 0 && estInicial_ < 0) estInicial_ = e;
        return e;
    }

    long estimarObjetosReal(const Param& p) {
        const int n = int(sel_.size());
        cacheValida_ = false;
        // MAX estima con sondas desde los 480 cuadros: planear entero en cada prueba costaria demasiado. Antes eran 240,
        // pero cada sonda arranca con un cuadro clave completo y en un GIF de 300 cuadros eso inflaba lo estimado un 55%
        // (74000 contra 47800 reales): MAX bajaba la rejilla de mas y dejaba sin usar casi la mitad del presupuesto
        if (n <= (p_.max ? std::min(op_.segMax, 480) : op_.segMax)) {
            std::vector<TrozoOut> ts;
            Opciones guardada = op_;
            bool ok = planificarTodo(p, nullptr, ts, "presupuesto");
            if (!ok) return -1;
            presPasadas_++;
            cache_ = std::move(ts); cacheParam_ = p; cacheValida_ = true;
            avance("presupuesto", localPres(0));
            return contar(cache_);
        }
        // video largo: sondas repartidas, se extrapola por segundo
        const int nS = 6, ven = std::max(30, std::min(150, n / 10));
        double objs = 0, seg = 0;
        const Cola& c = cola();
        for (int k = 0; k < nS; k++) {
            int ini = int(i64(k) * (n - ven) / (nS - 1)), fin = ini + ven;
            Planificador pl(c, sel_, p, an_);
            int pos = ini;
            while (pos < fin) { Trozo t = pl.planearTrozo(pos, fin); objs += double(t.objetos + t.disparadores); pos = t.fin; }
            seg += double(c.pts[sel_[size_t(fin - 1)]] - c.pts[sel_[size_t(ini)]]) * 1e-6;
            if (cancel_ || !avance("presupuesto", localPres(double(k + 1) / nS))) return -1;
        }
        presPasadas_++;
        double total = double(c.finUs - c.pts[0]) * 1e-6;
        return seg > 0 ? long(objs / seg * total) : -1;
    }

    // si no cabe se va recortando en un orden fijo y cada paso queda anotado: primero tolerancia, luego fps, luego resolucion
    bool bajarFps(double piso, char* b, size_t n) {
        if (p_.fpsTope <= piso + 0.5) return false;
        const double nuevo = std::max(piso, std::floor(p_.fpsTope / 2));
        std::snprintf(b, n, "se baja el tope de fps de %.0f a %.0f (el video conserva su duracion; hay menos cuadros distintos)", p_.fpsTope, nuevo);
        nota("presupuesto", b);
        p_.fpsTope = nuevo;
        sel_ = seleccionar(cola(), p_.fpsTope);
        an_ = analizar(cola(), sel_, p_.hilos, [&](double) { return !cancel_; });
        return true;
    }

    bool bajarResolucion(char* b, size_t n, double factor = 0.8) {
        if (ladoActual_ <= 36) return false;
        const int lado = std::max(32, int(ladoActual_ * factor));
        int gw, gh;
        rejillaPara(f_.ancho > 0 ? f_.ancho : cola().W, f_.alto > 0 ? f_.alto : cola().H, lado, gw, gh);
        if (gw >= cola().W || gh >= cola().H) { ladoActual_ = lado; return true; }
        std::snprintf(b, n, "se baja la resolucion de %dx%d a %dx%d celdas", p_.gw, p_.gh, gw, gh);
        nota("presupuesto", b);
        std::unique_ptr<Cola> nueva(new Cola());
        reducirCola(cola(), *nueva, gw, gh);
        prop_ = std::move(nueva);
        ladoActual_ = lado;
        p_.gw = gw; p_.gh = gh; p_.celda = std::min(560.0 / gw, 312.0 / gh);
        sel_ = seleccionar(cola(), p_.fpsTope);
        an_ = analizar(cola(), sel_, p_.hilos, [&](double) { return !cancel_; });
        return true;
    }

    // MAX: no basta con que quepa, tambien se gasta lo que sobra. Orden de decisiones:
    //  1. con presupuesto de sobra se queda en la rejilla y la paleta mas finas (320 / 192, sin pasar de la fuente); si no
    //     entra a la exigencia base, baja a 256 / 160, 224 / 128 y 192 / 96 (la rejilla y paleta de Ultra) antes de tocar nada mas
    //  2. dentro de ese nivel busca la exigencia por objeto mas baja que entra en el presupuesto. Los objetos bajan
    //     con la exigencia casi como una potencia, asi que bastan 3-5 estimaciones con una secante en log-log
    //  3. si ni con la exigencia maxima cabe, cede como cualquier otro perfil: resolucion (en un salto, segun lo que
    //     falta) hasta 0.65, fps hasta 24, mas resolucion, fps hasta 6. La duracion no se toca nunca
    // Si el usuario fijo rejilla o colores a mano, esos valores se respetan y no hay niveles
    bool ajustarPresupuestoMax() {
        const long B = a_.presupuesto;
        const bool largo = int(sel_.size()) > op_.segMax;
        const double tope = double(B) * (largo ? 0.88 : 0.93);
        const double suelo = double(B) * 0.82;
        const double meta = 0.5 * (tope + suelo);
        // con ajustes fijados no se sube la exigencia por encima de la base de MAX: solo se puede mejorar, nunca recortar
        const double lamPiso = lamBase_ * 0.35, lamTope = lamBase_ * (a_.fijarManual ? 2 : 16);
        char b[300];
        int paso = 0;
        // un tope de fps por encima de los de la fuente no cambia ningun cuadro: se iguala sin gastar una estimacion
        if (f_.fpsMediana > 1 && p_.fpsTope > f_.fpsMediana + 0.5) {
            p_.fpsTope = std::ceil(f_.fpsMediana);
            sel_ = seleccionar(cola(), p_.fpsTope);
            an_ = analizar(cola(), sel_, p_.hilos, [&](double) { return !cancel_; });
        }
        auto estimar = [&](double lam) {
            p_.lambda = lam;
            long e = estimarObjetos(p_);
            if (e >= 0) {
                std::snprintf(b, sizeof b, "paso %d: %ld objetos estimados para %ld permitidos (lambda %.4f, %.0f fps tope, rejilla %dx%d, %d colores)", paso++, e, B, lam, p_.fpsTope, p_.gw, p_.gh, p_.colores);
                nota("presupuesto", b);
            }
            return e;
        };
        // 1. nivel de rejilla y paleta
        const bool libre = !a_.fijarManual && a_.ladoLargo == 0 && a_.colores == 0;
        if (libre) {
            const int lados[4] = {tablaMax().lado, 256, 224, 192}, cols[4] = {tablaMax().colores, 160, 128, 96};
            for (int n = 0; n < 4; n++) {
                if (n > 0) {
                    if (ladoActual_ > lados[n]) { if (!bajarResolucion(b, sizeof b, double(lados[n]) / ladoActual_)) break; }
                }
                p_.colores = std::min(p_.colores, cols[n]);
                if (n == 3) break;
                long e = estimar(std::min(lamTope, lamBase_ * 2));
                if (e < 0) return false;
                if (double(e) <= tope) break;
            }
        }
        const int lado0 = ladoActual_;
        double estUlt = 0;
        for (int ronda = 0; ronda < 14; ronda++) {
            struct Pt { double lam; double est; };
            std::vector<Pt> pts;
            double lam = std::min(lamTope, std::max(lamPiso, lamBase_ * 2));
            double mejorLam = -1, mejorEst = 0, estTope = 0;
            for (int k = 0; k < 5; k++) {
                long e = estimar(lam);
                if (e < 0) return false;
                estUlt = double(e);
                pts.push_back({lam, double(std::max<long>(1, e))});
                if (double(e) <= tope && double(e) > mejorEst) { mejorLam = lam; mejorEst = double(e); }
                if (lam >= lamTope * 0.999) estTope = double(e);
                if (double(e) <= tope && double(e) >= suelo) break;                 // dentro de la ventana
                if (double(e) < suelo && lam <= lamPiso * 1.001) break;             // sobra presupuesto aun con la exigencia minima
                if (double(e) > tope && lam >= lamTope * 0.999) break;              // ni con la maxima cabe
                double alfa = 0.7;                                                  // pendiente log-log: de los dos ultimos puntos
                if (pts.size() >= 2) {
                    const Pt& p0 = pts[pts.size() - 2]; const Pt& p1 = pts.back();
                    if (std::fabs(std::log(p1.lam / p0.lam)) > 1e-3) {
                        double al = -(std::log(p1.est) - std::log(p0.est)) / (std::log(p1.lam) - std::log(p0.lam));
                        if (al > 0.15 && al < 3.0) alfa = al;
                    }
                }
                double sig = lam * std::pow(double(e) / meta, 1.0 / alfa);
                sig = std::min(lam * 4.0, std::max(lam / 4.0, sig));
                sig = std::min(lamTope, std::max(lamPiso, sig));
                if (std::fabs(std::log(sig / lam)) < 0.01) break;
                lam = sig;
            }
            if (mejorLam > 0) {
                p_.lambda = mejorLam;
                r_.estimado = long(mejorEst);
                std::snprintf(b, sizeof b, "MAX: exigencia por objeto %.4f (la base es %.4f), rejilla %dx%d, %d colores; se usa el %.0f%% del presupuesto", mejorLam, lamBase_, p_.gw, p_.gh, p_.colores, 100.0 * mejorEst / double(B));
                nota("presupuesto", b);
                return true;
            }
            p_.lambda = lamBase_;
            if (a_.fijarManual) {
                marcarNecesarios(long(estTope > 0 ? estTope : pts.back().est), 0.90);
                r_.estimado = long(estTope > 0 ? estTope : pts.back().est);
                return false;
            }
            const double falta = std::max(1.05, (estTope > 0 ? estTope : pts.back().est) / meta);
            const double f = std::min(0.9, std::max(0.6, std::sqrt(1.0 / falta) * 1.05));
            if (ladoActual_ > lado0 * 0.65 && bajarResolucion(b, sizeof b, f)) continue;
            if (bajarFps(24.0, b, sizeof b)) continue;
            if (bajarResolucion(b, sizeof b, f)) continue;
            if (bajarFps(6.0, b, sizeof b)) continue;
            break;
        }
        r_.estimado = long(estUlt);
        return false;
    }

    // objetos de presupuesto que harian falta para que lo estimado entre con holgura (margen: parte del limite que se usa como mucho)
    void marcarNecesarios(long est, double margen = 0.95) {
        r_.necesarios = ((long(double(est) / margen) + 999) / 1000) * 1000;
        r_.cabe = false;
    }

    // ajustes fijados a mano: se estima una vez con lo elegido y no se toca nada
    bool ajustarFijo() {
        const long est = estimarObjetos(p_);
        if (est < 0) return false;
        r_.estimado = est;
        char b[300];
        std::snprintf(b, sizeof b, "ajustes fijados por el usuario: %ld objetos estimados para %ld permitidos (rejilla %dx%d, %.0f fps tope, %d colores); no se reduce nada",
                      est, a_.presupuesto, p_.gw, p_.gh, p_.fpsTope, p_.colores);
        nota("presupuesto", b);
        if (est <= long(double(a_.presupuesto) * 0.97)) return true;
        marcarNecesarios(est, 0.90);   // la estimacion suele quedarse un poco corta frente al plan real; asi la primera cifra que se pide suele bastar
        return false;
    }

    bool ajustarPresupuesto() {
        if (a_.fijarManual && !p_.max) return ajustarFijo();
        if (p_.max) return ajustarPresupuestoMax();
        double lamMax = lamBase_ * 8;
        const int lado0 = ladoActual_;
        long estPrevio = -1;
        bool lambdaUtil = true, pasoFueLambda = false;
        for (int paso = 0; paso < 14; paso++) {
            long est = estimarObjetos(p_);
            if (est < 0) return false;
            r_.estimado = est;
            if (pasoFueLambda && est > estPrevio * 0.97) {
                lambdaUtil = false;
                nota("presupuesto", "subir la exigencia por objeto ya no reduce lo estimado (menos de 3%); se pasa al siguiente recurso");
            }
            estPrevio = est;
            pasoFueLambda = false;
            char b[260];
            std::snprintf(b, sizeof b, "paso %d: %ld objetos estimados para %ld permitidos (lambda %.3f, %.0f fps tope, rejilla %dx%d)", paso, est, a_.presupuesto, p_.lambda, p_.fpsTope, p_.gw, p_.gh);
            nota("presupuesto", b);
            if (est <= long(double(a_.presupuesto) * 0.97)) return true;
            double razon = double(est) / double(a_.presupuesto);
            if (lambdaUtil && p_.lambda < lamMax * 0.999) {
                // un exceso pequeno se absorbe de una vez con la exigencia maxima: sale mas barato en calidad que bajar fps
                double f = razon < 1.15 ? lamMax / p_.lambda : std::min(4.0, std::max(2.5, std::pow(razon, 1.3)));
                double nuevo = std::min(lamMax, p_.lambda * f);
                std::snprintf(b, sizeof b, "se sube la exigencia por objeto de %.3f a %.3f (menos actualizaciones pequenas)", p_.lambda, nuevo);
                nota("presupuesto", b);
                p_.lambda = nuevo;
                pasoFueLambda = true;
                continue;
            }
            // primero se cede un poco de resolucion (se nota menos), despues fps hasta 12, y solo al final lo que queda
            if (ladoActual_ > lado0 * 0.65 && bajarResolucion(b, sizeof b)) continue;
            if (bajarFps(12.0, b, sizeof b)) continue;
            if (bajarResolucion(b, sizeof b)) continue;
            if (bajarFps(6.0, b, sizeof b)) continue;
            if (p_.lambda < lamMax * 0.999) {
                std::snprintf(b, sizeof b, "ultimo recurso: exigencia por objeto al maximo (%.3f)", lamMax);
                nota("presupuesto", b);
                p_.lambda = lamMax;
                continue;
            }
            return false;
        }
        return false;
    }

    // ---- optimizacion iterativa: pedir al motor responsable una correccion puntual, rehacer solo esos trozos, quedarse con lo que mejora

    long totalObjetos(const std::vector<TrozoOut>& ts) const { return contar(ts); }

    Metricas global(const std::vector<EvTrozo>& evs, double fpsEf) const {
        Evaluacion todo;
        for (auto& e : evs) todo.m.insert(todo.m.end(), e.ev.m.begin(), e.ev.m.end());
        return agregar(todo, 0, todo.m.size(), fpsEf);
    }

    void optimizar(std::vector<TrozoOut>& ts, std::vector<EvTrozo>& evs, std::vector<Param>& pcs) {
        if (p_.iteraciones <= 0 && !p_.max) return;
        const Objetivos ob = a_.max ? objetivosMax() : objetivosDe(a_.perfil);
        std::set<std::string> agotados;
        Cronometro cr;
        long total = totalObjetos(ts);
        const int limiteTrozos = p_.max ? 1 << 30 : 16;
        const double parteIter = p_.max ? 0.8 : 1.0;   // en MAX el ultimo tramo de la etapa es la compactacion
        const int nIter = std::max(1, p_.iteraciones);
        for (int it = 0; it < p_.iteraciones; it++) {
            if (cancel_) return;
            avance("optimizacion", parteIter * double(it) / nIter);
            if (op_.maxSegOpt > 0 && cr.seg() > op_.maxSegOpt) { nota("optimizador", "se detiene por el tope de tiempo"); break; }
            Metricas g = global(evs, 0);
            std::vector<Defecto> defs = diagnosticar(g, ob);
            const Defecto* d = nullptr;
            for (auto& x : defs) if (!agotados.count(x.nombre)) { d = &x; break; }
            if (!d) break;
            const std::string nombre = d->nombre;
            std::vector<std::pair<double, int>> malos;
            for (size_t i = 0; i < ts.size(); i++)
                for (auto& dd : diagnosticar(evs[i].met, ob)) if (dd.nombre == nombre) { malos.push_back({-dd.severidad, int(i)}); break; }
            std::sort(malos.begin(), malos.end());
            if (int(malos.size()) > limiteTrozos) malos.resize(size_t(limiteTrozos));
            struct Prop { bool hay = false; TrozoOut t; EvTrozo ev; Param pc; double mejora = 0; };
            std::vector<Prop> props(malos.size());
            std::vector<double> fuerzas = p_.max ? std::vector<double>{0.5, 1.0, 2.0} : std::vector<double>{1.0};
            std::atomic<int> hechosK{0};
            paraleloFor(int(malos.size()), p_.hilos, [&](int k) {
                if (cancel_) return;
                int i = malos[size_t(k)].second;
                for (double f : fuerzas) {
                    Param pc = modificarParam(pcs[size_t(i)], nombre, f);
                    Planificador pl(cola(), sel_, pc, an_);
                    Trozo tr = pl.planearTrozo(ts[size_t(i)].ini, ts[size_t(i)].fin, true);
                    TrozoOut nuevo = emitirLocal(tr, pc);
                    EvTrozo ev = evaluarTrozo(nuevo);
                    double mejora = (maloDe(evs[size_t(i)].met, nombre) - maloDe(ev.met, nombre)) / std::max(1e-6, escalaDe(ob, nombre));
                    if (mejora < 0.03 || !noEmpeora(evs[size_t(i)].met, ev.met, nombre)) continue;
                    Prop& pr = props[size_t(k)];
                    if (!pr.hay || mejora > pr.mejora) { pr.hay = true; pr.t = std::move(nuevo); pr.ev = std::move(ev); pr.pc = pc; pr.mejora = mejora; }
                }
                // cada trozo revisado mueve la barra: una pasada de MAX puede tardar varios segundos
                avance("optimizacion", parteIter * (double(it) + double(++hechosK) / double(std::max<size_t>(1, malos.size()))) / nIter);
            });
            if (cancel_) return;
            int aceptados = 0;
            double sumaMejora = 0;
            for (size_t k = 0; k < props.size(); k++) {
                if (!props[k].hay) continue;
                size_t i = size_t(malos[k].second);
                long delta = (props[k].t.objetos + props[k].t.disparadores) - (ts[i].objetos + ts[i].disparadores);
                if (delta > 0 && total + delta > a_.presupuesto) continue;
                total += delta;
                ts[i] = std::move(props[k].t); evs[i] = std::move(props[k].ev); pcs[i] = props[k].pc;
                aceptados++; sumaMejora += props[k].mejora;
            }
            char b[240];
            std::snprintf(b, sizeof b, "pasada %d: defecto '%s' (%s), %d trozos candidatos, %d mejorados (mejora media %.0f%% del objetivo), objetos totales %ld",
                          it + 1, nombre.c_str(), nombreMotor(d->motor), int(malos.size()), aceptados, aceptados ? 100 * sumaMejora / aceptados : 0.0, total);
            r_.bench.optimizaciones.push_back(b);
            nota("optimizador", b);
            if (!aceptados) agotados.insert(nombre);
        }
        if (p_.max) compactar(ts, evs, pcs, total, ob);
    }

    // MAX: con el objetivo del perfil ya cumplido, busca versiones mas baratas del mismo trozo
    void compactar(std::vector<TrozoOut>& ts, std::vector<EvTrozo>& evs, std::vector<Param>& pcs, long& total, const Objetivos& ob) {
        long antes = total;
        for (int ronda = 0; ronda < 2; ronda++) {
            if (cancel_) return;
            struct Prop { bool hay = false; TrozoOut t; EvTrozo ev; Param pc; };
            std::vector<Prop> props(ts.size());
            std::atomic<int> hechosC{0};
            paraleloFor(int(ts.size()), p_.hilos, [&](int i) {
                if (cancel_) return;
                struct Avanza {
                    Motor& m; std::atomic<int>& h; int ronda; size_t n;
                    ~Avanza() { m.avance("optimizacion", 0.8 + 0.1 * (ronda + double(++h) / double(std::max<size_t>(1, n)))); }
                } avanza{*this, hechosC, ronda, ts.size()};
                if (!diagnosticar(evs[size_t(i)].met, ob).empty()) return;
                if (ts[size_t(i)].objetos < 40) return;
                Param pc = pcs[size_t(i)];
                pc.lambda *= 1.6; pc.tolCubre *= 1.4f; pc.hys *= 1.15f;
                Planificador pl(cola(), sel_, pc, an_);
                Trozo tr = pl.planearTrozo(ts[size_t(i)].ini, ts[size_t(i)].fin, true);
                TrozoOut nuevo = emitirLocal(tr, pc);
                if (nuevo.objetos + nuevo.disparadores > long(0.95 * double(ts[size_t(i)].objetos + ts[size_t(i)].disparadores))) return;
                EvTrozo ev = evaluarTrozo(nuevo);
                if (!diagnosticar(ev.met, ob).empty()) return;
                // en MAX solo vale si no se pierde nada medible
                const Metricas& m0 = evs[size_t(i)].met;
                if (ev.met.ssim < m0.ssim - 0.002 || ev.met.dEp95 > m0.dEp95 * 1.02 + 0.0005 || ev.met.detalle < m0.detalle - 0.01 || ev.met.parpadeo > m0.parpadeo + 0.001) return;
                props[size_t(i)].hay = true; props[size_t(i)].t = std::move(nuevo); props[size_t(i)].ev = std::move(ev); props[size_t(i)].pc = pc;
            });
            int ac = 0;
            for (size_t i = 0; i < props.size(); i++) {
                if (!props[i].hay) continue;
                total += (props[i].t.objetos + props[i].t.disparadores) - (ts[i].objetos + ts[i].disparadores);
                ts[i] = std::move(props[i].t); evs[i] = std::move(props[i].ev); pcs[i] = props[i].pc; ac++;
            }
            char b[200];
            std::snprintf(b, sizeof b, "compactacion %d: %d trozos rehechos con menos objetos manteniendo el objetivo, objetos totales %ld", ronda + 1, ac, total);
            r_.bench.optimizaciones.push_back(b); nota("optimizador", b);
            if (!ac) break;
        }
        if (total < antes) {
            char b[160]; std::snprintf(b, sizeof b, "MAX ahorro %.1f%% de objetos con el mismo objetivo de calidad", 100.0 * double(antes - total) / double(antes));
            r_.bench.optimizaciones.push_back(b); nota("optimizador", b);
        }
    }
};

// ---------------------------------------------------------------- modelos del pipeline de Paimbnails (solo para comparar)

// OJO: ninguno de los dos es el mod de Paimbnails; aqui no se puede ejecutar el mod real.
//  - modeloPaimbnails: lo que documenta su paper (cuadros enteros, paleta global, rectangulos planos), con los mismos
//    cuadros que el motor propio. Es la comparacion mas favorable para ellos en fps.
//  - modeloPaimbnailsReal: sigue las reglas que aparecen en su codigo (FlozWerDev/Paimbnails, src/features/gif-import):
//    maxFrames 1..120 (90 por defecto), objectBudget 100..50000 (12000), maxColors 1..64 (24); selectFrames reparte la
//    fuente en `limite` grupos y toma el cuadro central de cada uno sumando sus retardos (la duracion se conserva, los
//    fps no); si no entra en el presupuesto reduce los cuadros con floor(limite * clamp(razon*0.94, 0.5, 0.9));
//    la paleta no se reduce para ajustar el presupuesto. Cada cuadro se emite solo en lo que cambia y los
//    rectangulos son de un solo color. La salida del emisor real (alpha + spawn por cuadro) se idealiza como
//    2 disparadores por cuadro. Lo que no se reproduce: los modos vectoriales, el seguimiento de siluetas y el brillo
struct ResultadoBase {
    long objetos = 0, disparadores = 0;
    int distintos = 0;
    int cuadrosElegidos = 0;
    Metricas met;
    int W = 0, H = 0;
    std::vector<std::vector<u8>> imgs;
    std::vector<i64> desde;
    void mostrar(i64 us, std::vector<u8>& out) const {
        size_t k = size_t(std::upper_bound(desde.begin(), desde.end(), us) - desde.begin());
        out = imgs[k ? k - 1 : 0];
    }
};

// `diferencial`: solo se pintan las celdas que cambian respecto a lo que ya se ve (si no, cada cuadro se emite entero)
inline ResultadoBase emitirModelo(const Cola& c, const std::vector<int>& sel, const std::vector<i64>& desdeUs, int colores, bool diferencial) {
    ResultadoBase rb;
    const int W = c.W, H = c.H;
    const size_t N = size_t(W) * H;
    rb.W = W; rb.H = H;
    int n = int(sel.size());
    std::vector<Lab> pts; std::vector<float> ws;
    {
        Cuadro tmp;
        int m = std::min(n, 8);
        for (int k = 0; k < m; k++) {
            cargarCuadro(c, sel[size_t(m > 1 ? k * (n - 1) / (m - 1) : 0)], tmp, nullptr);
            for (size_t i = 0; i < N; i++) { pts.push_back(tmp.lab[i]); ws.push_back(1.f); }
        }
    }
    Paleta pal = armarPaleta(pts, ws, colores, 7);
    std::vector<u8> idxPrev, visto(N, 255);
    Cuadro cur;
    std::vector<u8> need(N, 1), tgt(N);
    std::vector<float> lim2(N);
    for (int k = 0; k < n; k++) {
        cargarCuadro(c, sel[size_t(k)], cur, nullptr);
        std::vector<u8> idx(N);
        for (size_t i = 0; i < N; i++) { float d2; idx[i] = u8(pal.masCercano(cur.lab[i], &d2)); lim2[i] = d2; }
        if (!idxPrev.empty() && idx == idxPrev) continue;
        std::vector<u8> lienzo(N, 255);
        if (diferencial) {
            lienzo = visto;
            for (size_t i = 0; i < N; i++) need[i] = idx[i] != visto[i];
        }
        idxPrev = idx;
        for (size_t i = 0; i < N; i++) tgt[i] = idx[i];
        EntradaPack ep{W, H, tgt.data(), need.data(), lienzo.data(), cur.lab.data(), lim2.data(), nullptr, &pal};
        rb.objetos += long(empaquetar(ep, false, nullptr).size());
        visto = idx;
        std::vector<u8> rgb(N * 3);
        for (size_t i = 0; i < N; i++) { rgb[i * 3] = pal.rgb[idx[i]][0]; rgb[i * 3 + 1] = pal.rgb[idx[i]][1]; rgb[i * 3 + 2] = pal.rgb[idx[i]][2]; }
        rb.imgs.push_back(std::move(rgb));
        rb.desde.push_back(desdeUs[size_t(k)]);
        rb.distintos++;
    }
    rb.cuadrosElegidos = n;
    rb.disparadores = diferencial ? 2L * rb.distintos : long(pal.n()) + rb.distintos;
    return rb;
}

inline void evaluarBase(const Cola& c, ResultadoBase& rb, int hilos) {
    FuenteRec rec = [&](i64 us, std::vector<u8>& out) { rb.mostrar(us, out); };
    Evaluacion ev = evaluar(c, rec, hilos, 480);
    double dur = double(c.finUs) * 1e-6;
    rb.met = agregar(ev, 0, ev.m.size(), dur > 0 ? rb.distintos / dur : 0);
}

inline ResultadoBase modeloPaimbnails(const Cola& c, const std::vector<int>& sel, const Param& p, int hilos) {
    std::vector<i64> desde;
    for (int s : sel) desde.push_back(c.pts[size_t(s)]);
    ResultadoBase rb = emitirModelo(c, sel, desde, p.colores, false);
    evaluarBase(c, rb, hilos);
    return rb;
}

inline ResultadoBase modeloPaimbnailsReal(const Cola& c, int colores, long presupuesto, int maxCuadros, int hilos) {
    const int n = c.n();
    int limite = std::max(1, std::min(120, maxCuadros));
    colores = std::max(1, std::min(64, colores));
    presupuesto = std::max(100L, std::min(50000L, presupuesto));
    ResultadoBase mejor;
    for (int intento = 0; intento < 32; intento++) {
        const int L = std::max(1, std::min(limite, n));
        std::vector<int> sel; std::vector<i64> desde;
        for (int b = 0; b < L; b++) {
            int ini = int(i64(b) * n / L), fin = int(i64(b + 1) * n / L);
            if (fin <= ini) fin = ini + 1;
            sel.push_back(ini + (fin - ini - 1) / 2);
            desde.push_back(c.pts[size_t(ini)]);
        }
        mejor = emitirModelo(c, sel, desde, colores, true);
        long total = mejor.objetos + mejor.disparadores;
        if (total <= presupuesto || L <= 2) break;
        double razon = double(presupuesto) / double(total);
        int nuevo = int(std::floor(L * std::min(0.9, std::max(0.5, razon * 0.94))));
        limite = std::max(2, std::min(L - 1, nuevo));
    }
    evaluarBase(c, mejor, hilos);
    return mejor;
}
}
