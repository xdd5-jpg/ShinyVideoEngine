// escritor de GIF para las pruebas. El LZW es propio y no comparte codigo con el decodificador del motor,
// asi que un GIF que se escribe aqui y se lee alla prueba las dos mitades (ademas se comparo una vez con PIL)
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gifw {

struct Cuadro {
    int x = 0, y = 0, w = 0, h = 0;      // sub-rectangulo dentro del lienzo
    std::vector<uint8_t> idx;            // w*h indices
    std::vector<uint8_t> pal;            // paleta local en RGB, vacia = se usa la global
    int retardoCs = 10, disposal = 0, transp = -1;
    bool entrelazado = false;
};

struct Gif {
    int w = 0, h = 0;
    std::vector<uint8_t> global;         // RGB, 2^n colores
    std::vector<Cuadro> cuadros;
    bool conExtensionControl = true;
};

namespace detalle {

struct Bits {
    std::vector<uint8_t>& o;
    uint32_t buf = 0; int n = 0;
    std::vector<uint8_t> bloque;
    explicit Bits(std::vector<uint8_t>& salida) : o(salida) {}
    void soltarBloque() {
        o.push_back(uint8_t(bloque.size()));
        o.insert(o.end(), bloque.begin(), bloque.end());
        bloque.clear();
    }
    void poner(uint32_t codigo, int tam) {
        buf |= codigo << n; n += tam;
        while (n >= 8) {
            bloque.push_back(uint8_t(buf & 255)); buf >>= 8; n -= 8;
            if (bloque.size() == 255) soltarBloque();
        }
    }
    void cerrar() {
        if (n > 0) { bloque.push_back(uint8_t(buf & 255)); buf = 0; n = 0; }
        if (!bloque.empty()) soltarBloque();
        o.push_back(0);
    }
};

inline int bitsPara(size_t colores) {
    int b = 1;
    while ((size_t(1) << b) < colores) b++;
    return b;
}

// LZW del GIF. tabla hash abierta que se vacia con cada codigo de limpieza
inline void lzw(const std::vector<uint8_t>& px, int minBits, std::vector<uint8_t>& o) {
    o.push_back(uint8_t(minBits));
    Bits bits(o);
    const int clear = 1 << minBits, eoi = clear + 1;
    constexpr int TAM = 1 << 13;
    std::vector<uint32_t> clave(TAM);
    std::vector<uint16_t> valor(TAM);
    std::vector<uint8_t> usada(TAM);
    auto vaciar = [&] { std::fill(usada.begin(), usada.end(), 0); };
    int tam = minBits + 1, sig = eoi + 1;
    bits.poner(uint32_t(clear), tam);
    if (px.empty()) { bits.poner(uint32_t(eoi), tam); bits.cerrar(); return; }
    uint32_t prefijo = px[0];
    for (size_t i = 1; i < px.size(); i++) {
        const uint32_t k = (prefijo << 8) | px[i];
        uint32_t h = (k * 2654435761u) >> 19;
        bool hallado = false;
        while (usada[h]) {
            if (clave[h] == k) { prefijo = valor[h]; hallado = true; break; }
            h = (h + 1) & (TAM - 1);
        }
        if (hallado) continue;
        bits.poner(prefijo, tam);
        clave[h] = k; valor[h] = uint16_t(sig); usada[h] = 1;
        sig++;
        if (sig > (1 << tam) && tam < 12) tam++;
        if (sig >= 4096) {
            bits.poner(uint32_t(clear), tam);
            vaciar(); tam = minBits + 1; sig = eoi + 1;
        }
        prefijo = px[i];
    }
    bits.poner(prefijo, tam);
    bits.poner(uint32_t(eoi), tam);
    bits.cerrar();
}

inline void p16(std::vector<uint8_t>& o, int v) { o.push_back(uint8_t(v & 255)); o.push_back(uint8_t((v >> 8) & 255)); }

}  // namespace detalle

// conTrailer = false deja el archivo sin la marca de fin (0x3B)
inline std::vector<uint8_t> escribir(const Gif& g, bool conTrailer = true) {
    using namespace detalle;
    std::vector<uint8_t> o;
    const char* cab = "GIF89a";
    o.insert(o.end(), cab, cab + 6);
    p16(o, g.w); p16(o, g.h);
    const int bg = bitsPara(g.global.size() / 3);
    o.push_back(g.global.empty() ? 0 : uint8_t(0x80 | ((bg - 1) << 4) | (bg - 1)));
    o.push_back(0); o.push_back(0);
    if (!g.global.empty()) {
        o.insert(o.end(), g.global.begin(), g.global.end());
        for (size_t i = g.global.size() / 3; i < (size_t(1) << bg); i++) { o.push_back(0); o.push_back(0); o.push_back(0); }
    }
    // extension de bucle de Netscape, como la ponen los editores
    const uint8_t net[] = {0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00};
    o.insert(o.end(), net, net + sizeof net);
    for (const Cuadro& c : g.cuadros) {
        if (g.conExtensionControl) {
            o.push_back(0x21); o.push_back(0xF9); o.push_back(4);
            o.push_back(uint8_t((c.disposal << 2) | (c.transp >= 0 ? 1 : 0)));
            p16(o, c.retardoCs);
            o.push_back(uint8_t(c.transp >= 0 ? c.transp : 0));
            o.push_back(0);
        }
        o.push_back(0x2C);
        p16(o, c.x); p16(o, c.y); p16(o, c.w); p16(o, c.h);
        const size_t colores = c.pal.empty() ? g.global.size() / 3 : c.pal.size() / 3;
        const int bl = bitsPara(colores);
        o.push_back(uint8_t((c.pal.empty() ? 0 : (0x80 | (bl - 1))) | (c.entrelazado ? 0x40 : 0)));
        if (!c.pal.empty()) {
            o.insert(o.end(), c.pal.begin(), c.pal.end());
            for (size_t i = c.pal.size() / 3; i < (size_t(1) << bl); i++) { o.push_back(0); o.push_back(0); o.push_back(0); }
        }
        std::vector<uint8_t> px;
        if (c.entrelazado) {
            // las filas se guardan en el orden 0,8,16.. 4,12.. 2,6.. 1,3..
            static const int ini[4] = {0, 4, 2, 1}, st[4] = {8, 8, 4, 2};
            px.reserve(c.idx.size());
            for (int p = 0; p < 4; p++)
                for (int y = ini[p]; y < c.h; y += st[p]) px.insert(px.end(), c.idx.begin() + size_t(y) * c.w, c.idx.begin() + size_t(y + 1) * c.w);
        } else {
            px = c.idx;
        }
        lzw(px, std::max(2, bl), o);
    }
    if (conTrailer) o.push_back(0x3B);
    return o;
}

// lienzo RGBA tal como lo deja cada cuadro segun las reglas de la especificacion (modelo independiente del decodificador)
struct Compositor {
    int w, h;
    std::vector<uint8_t> lienzo, guardado;
    explicit Compositor(int ancho, int alto) : w(ancho), h(alto), lienzo(size_t(ancho) * alto * 4, 0) {}
    // devuelve el lienzo visible durante este cuadro
    const std::vector<uint8_t>& aplicar(const Gif& g, const Cuadro& c) {
        if (c.disposal == 3) guardado = lienzo;
        const std::vector<uint8_t>& pal = c.pal.empty() ? g.global : c.pal;
        for (int yy = 0; yy < c.h; yy++)
            for (int xx = 0; xx < c.w; xx++) {
                const int X = c.x + xx, Y = c.y + yy;
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                const int ci = c.idx[size_t(yy) * c.w + xx];
                if (ci == c.transp) continue;
                uint8_t* p = &lienzo[(size_t(Y) * w + X) * 4];
                p[0] = pal[size_t(ci) * 3]; p[1] = pal[size_t(ci) * 3 + 1]; p[2] = pal[size_t(ci) * 3 + 2]; p[3] = 255;
            }
        vista = lienzo;
        if (c.disposal == 2) {
            for (int yy = 0; yy < c.h; yy++)
                for (int xx = 0; xx < c.w; xx++) {
                    const int X = c.x + xx, Y = c.y + yy;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    std::memset(&lienzo[(size_t(Y) * w + X) * 4], 0, 4);
                }
        } else if (c.disposal == 3 && !guardado.empty()) {
            lienzo = guardado;
        }
        return vista;
    }
    std::vector<uint8_t> vista;
};

// paleta RGB332 de 256 colores
inline std::vector<uint8_t> paleta332() {
    std::vector<uint8_t> p;
    for (int i = 0; i < 256; i++) {
        p.push_back(uint8_t(((i >> 5) & 7) * 255 / 7));
        p.push_back(uint8_t(((i >> 2) & 7) * 255 / 7));
        p.push_back(uint8_t((i & 3) * 255 / 3));
    }
    return p;
}

// generador pequeno y determinista (no depende del motor)
struct Azar {
    uint32_t e;
    explicit Azar(uint32_t semilla) : e(semilla * 2654435761u + 12345u) {}
    uint32_t sig() { e = e * 1664525u + 1013904223u; return e >> 8; }
    int rango(int n) { return n <= 0 ? 0 : int(sig() % uint32_t(n)); }
};

// GIF con todo lo que usan los editores: subrectangulos, paletas locales, entrelazado, transparencia y los 4 disposal
inline Gif variado(int w, int h, int cuadros, unsigned semilla) {
    Gif g; g.w = w; g.h = h; g.global = paleta332();
    Azar r(semilla);
    for (int k = 0; k < cuadros; k++) {
        Cuadro c;
        const bool entero = k % 3 == 0;
        c.w = entero ? w : 6 + r.rango(std::max(1, w - 6)); c.h = entero ? h : 5 + r.rango(std::max(1, h - 5));
        c.x = entero ? 0 : r.rango(w - c.w + 1); c.y = entero ? 0 : r.rango(h - c.h + 1);
        c.idx.resize(size_t(c.w) * c.h);
        for (int y = 0; y < c.h; y++)
            for (int x = 0; x < c.w; x++) c.idx[size_t(y) * c.w + x] = uint8_t(((x + k) * 7 + y * 13 + (r.rango(9) == 0 ? r.rango(256) : 0)) & 255);
        c.retardoCs = 2 + k % 9; c.disposal = k % 4; c.transp = k % 2 ? 17 : -1; c.entrelazado = k % 5 == 1;
        if (k % 4 == 2) { c.pal = paleta332(); for (auto& v : c.pal) v = uint8_t(255 - v); }
        g.cuadros.push_back(c);
    }
    return g;
}

// contenido con ruido y movimiento para que el LZW no comprima de mas: fondo que se desplaza, discos y grano,
// con tramado ordenado a la paleta RGB332 (como un GIF sacado de un video)
struct Sintetico {
    int w, h, cuadros;
    void cuadro(int k, std::vector<uint8_t>& idx) const {
        idx.resize(size_t(w) * h);
        static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        const float t = float(k) / float(std::max(1, cuadros - 1));
        float cx[6], cy[6];
        for (int i = 0; i < 6; i++) { cx[i] = 0.5f + 0.38f * std::sin(6.2832f * (t * (1 + i) * 0.7f + i * 0.31f)); cy[i] = 0.5f + 0.34f * std::cos(6.2832f * (t * (1 + i) * 0.55f + i * 0.17f)); }
        uint32_t ruido = 12345u + uint32_t(k) * 2654435761u;
        for (int y = 0; y < h; y++) {
            const float v = float(y) / float(h);
            for (int x = 0; x < w; x++) {
                const float u = float(x) / float(w);
                float r = 0.5f + 0.45f * std::sin(9.f * (u + 0.7f * t) + 3.f * v), g = 0.5f + 0.45f * std::sin(7.f * (v - 0.5f * t) + 5.f * u), b = 0.5f + 0.45f * std::cos(11.f * (u - v) + 6.28f * t);
                for (int i = 0; i < 6; i++) {
                    const float dx = (u - cx[i]) * float(w) / float(h), dy = v - cy[i];
                    if (dx * dx + dy * dy < 0.012f) { r = 0.9f - 0.12f * float(i); g = 0.2f + 0.14f * float(i); b = 0.3f + 0.1f * float(i); }
                }
                ruido = ruido * 1664525u + 1013904223u;
                const float grano = (float((ruido >> 16) & 255) / 255.f - 0.5f) * 0.18f;
                const float um = (float(bayer[y & 3][x & 3]) + 0.5f) / 16.f - 0.5f;
                auto q = [&](float c, int niveles) {
                    const float vv = std::min(1.f, std::max(0.f, c + grano + um / float(niveles))) * float(niveles);
                    return std::min(niveles, int(vv + 0.5f));
                };
                idx[size_t(y) * w + x] = uint8_t((q(r, 7) << 5) | (q(g, 7) << 2) | q(b, 3));
            }
        }
    }
    int retardoCs(int k) const { return k % 3 == 2 ? 5 : 4; }       // 4,4,5 centesimas = 24 fps
    // GIF completo de n cuadros
    Gif gif() const {
        Gif g; g.w = w; g.h = h; g.global = paleta332();
        g.cuadros.resize(size_t(cuadros));
        for (int k = 0; k < cuadros; k++) {
            Cuadro& c = g.cuadros[size_t(k)];
            c.w = w; c.h = h; c.retardoCs = retardoCs(k);
            cuadro(k, c.idx);
            c.entrelazado = k % 7 == 3;
        }
        return g;
    }
};

}  // namespace gifw
