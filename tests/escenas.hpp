// escenas sinteticas para las pruebas del motor
#pragma once
#include <cmath>
#include <functional>
#include <string>
#include <vector>
#include "../src/engine.hpp"

namespace esc {

using sc::u8;

struct Col { float r, g, b; };
inline Col mez(Col a, Col b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline float suave(float a, float b, float x) { float t = std::min(1.f, std::max(0.f, (x - a) / (b - a))); return t * t * (3 - 2 * t); }
inline unsigned hash2(int x, int y) { unsigned h = unsigned(x) * 374761393u + unsigned(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }

using Pix = std::function<Col(float u, float v, float t, float asp)>;

struct Escena {
    std::string nombre;
    Pix f;
    double seg;
};

inline Col fondoGrad(float v) { return mez({0.10f, 0.14f, 0.30f}, {0.25f, 0.35f, 0.55f}, v); }

inline std::vector<Escena> todas() {
    std::vector<Escena> e;
    e.push_back({"estatica", [](float u, float v, float, float) {
        Col c = fondoGrad(v);
        if (u > 0.1f && u < 0.4f && v > 0.2f && v < 0.5f) c = {0.85f, 0.15f, 0.15f};
        float dx = u - 0.7f, dy = v - 0.6f;
        if (dx * dx + dy * dy < 0.04f) c = {0.15f, 0.75f, 0.30f};
        if (v > 0.85f && int(u * 12) % 2 == 0) c = {0.9f, 0.9f, 0.9f};
        return c;
    }, 3.0});
    e.push_back({"mov_rapido", [](float u, float v, float t, float) {
        Col c = {0.12f, 0.12f, 0.14f};
        float x = std::fmod(t * 3.f, 1.2f) - 0.1f;
        if (std::fabs(u - x) < 0.06f && std::fabs(v - 0.4f) < 0.08f) c = {0.95f, 0.8f, 0.1f};
        float y2 = std::fmod(t * 2.f, 1.1f) - 0.05f;
        if (std::fabs(u - 0.8f) < 0.03f && std::fabs(v - y2) < 0.05f) c = {0.2f, 0.8f, 0.9f};
        return c;
    }, 3.0});
    e.push_back({"mov_complejo", [](float u, float v, float t, float) {
        Col c = fondoGrad(v);
        const Col cs[5] = {{0.9f, 0.2f, 0.2f}, {0.2f, 0.9f, 0.3f}, {0.95f, 0.85f, 0.2f}, {0.9f, 0.4f, 0.9f}, {0.3f, 0.8f, 0.95f}};
        for (int k = 0; k < 5; k++) {
            float cx = 0.5f + 0.35f * std::sin(t * (2.f + k) * 3.14159f + k);
            float cy = 0.5f + 0.3f * std::cos(t * (1.5f + 0.7f * k) * 3.14159f + 2 * k);
            float r = 0.05f + 0.01f * k;
            if ((u - cx) * (u - cx) + (v - cy) * (v - cy) < r * r) c = cs[k];
        }
        float ang = t * 6.28f * 2, dx = u - 0.5f, dy = v - 0.5f;
        float d = std::fabs(-std::sin(ang) * dx + std::cos(ang) * dy);
        if (d < 0.008f && std::sqrt(dx * dx + dy * dy) < 0.3f) c = {1, 1, 1};
        return c;
    }, 3.0});
    e.push_back({"multi_objetos", [](float u, float v, float t, float) {
        Col c = {0.08f, 0.08f, 0.1f};
        for (int k = 0; k < 8; k++) {
            float x = std::fmod(t * (0.4f + 0.15f * k) + k * 0.13f, 1.f);
            float y = 0.1f + 0.1f * k;
            if (std::fabs(u - x) < 0.04f && std::fabs(v - y) < 0.04f) c = {0.3f + 0.08f * k, 0.9f - 0.1f * k, 0.4f + 0.05f * k};
        }
        return c;
    }, 3.0});
    e.push_back({"camara_pan", [](float u, float v, float t, float) {
        float x = (u + t * 0.8f) * 10.f, y = v * 6.f;
        int cx = int(std::floor(x)), cy = int(std::floor(y));
        Col a = ((cx + cy) & 1) ? Col{0.8f, 0.7f, 0.5f} : Col{0.3f, 0.4f, 0.6f};
        float sh = 0.15f * std::sin(x * 0.7f);
        return Col{a.r + sh, a.g + sh, a.b + sh};
    }, 3.0});
    e.push_back({"zoom", [](float u, float v, float t, float asp) {
        float s = 1.f + t * 2.5f;
        float dx = (u - 0.5f) * asp, dy = v - 0.5f;
        float r = std::sqrt(dx * dx + dy * dy) / s;
        int k = int(r * 14);
        return (k & 1) ? Col{0.9f, 0.3f, 0.2f} : Col{0.15f, 0.2f, 0.5f};
    }, 3.0});
    e.push_back({"rotacion", [](float u, float v, float t, float asp) {
        float dx = (u - 0.5f) * asp, dy = v - 0.5f;
        float a = std::atan2(dy, dx) + t * 6.28f * 1.5f;
        float r = std::sqrt(dx * dx + dy * dy);
        if (r > 0.45f) return Col{0.1f, 0.1f, 0.12f};
        return std::sin(a * 4.f) > 0 ? Col{0.95f, 0.85f, 0.2f} : Col{0.2f, 0.25f, 0.6f};
    }, 3.0});
    e.push_back({"sombras", [](float u, float v, float t, float asp) {
        Col c = mez({0.55f, 0.5f, 0.45f}, {0.25f, 0.22f, 0.2f}, v);
        float cx = 0.5f + 0.2f * std::sin(t * 3.14f), cy = 0.45f;
        float dx = (u - cx) * asp, dy = v - cy;
        float r2 = dx * dx + dy * dy, R = 0.2f;
        float sx = (u - cx - 0.08f) * asp, sy = (v - 0.72f) * 2.5f;
        float sd = std::sqrt(sx * sx + sy * sy);
        c = mez(c, {0.05f, 0.05f, 0.06f}, 0.6f * (1.f - suave(0.1f, 0.3f, sd)));
        if (r2 < R * R) {
            float z = std::sqrt(1.f - r2 / (R * R));
            float l = std::max(0.f, (-dx / R) * 0.5f + (-dy / R) * 0.5f + z * 0.7f);
            c = {0.2f + 0.7f * l, 0.3f + 0.5f * l, 0.9f * l + 0.1f};
        }
        return c;
    }, 3.0});
    e.push_back({"gradientes", [](float u, float v, float t, float) {
        float h = std::fmod(u + t * 0.5f, 1.f) * 6.28f;
        float k = 0.25f + 0.75f * (1.f - v);
        return Col{k * (0.5f + 0.5f * std::cos(h)), k * (0.5f + 0.5f * std::cos(h - 2.09f)), k * (0.5f + 0.5f * std::cos(h + 2.09f))};
    }, 3.0});
    e.push_back({"cambio_luz", [](float u, float v, float t, float) {
        Col c = fondoGrad(v);
        if (u > 0.2f && u < 0.5f && v > 0.3f && v < 0.8f) c = {0.9f, 0.5f, 0.2f};
        float dx = u - 0.72f, dy = v - 0.5f;
        if (dx * dx + dy * dy < 0.03f) c = {0.4f, 0.85f, 0.4f};
        float b = 0.15f + 0.85f * std::sin(t * 3.14159f);
        return Col{c.r * b, c.g * b, c.b * b};
    }, 3.0});
    e.push_back({"transicion", [](float u, float v, float t, float asp) {
        auto A = [&](float uu, float vv) { return (int(uu * 10) % 2) ? Col{0.9f, 0.3f, 0.3f} : Col{0.2f, 0.2f, 0.6f}; (void)vv; };
        auto B = [&](float uu, float vv) { float dx = (uu - 0.5f) * asp, dy = vv - 0.5f; return (int(std::sqrt(dx * dx + dy * dy) * 12) & 1) ? Col{0.2f, 0.8f, 0.4f} : Col{0.9f, 0.9f, 0.2f}; };
        auto C = [&](float uu, float vv) { return Col{0.1f + 0.5f * uu, 0.6f - 0.4f * vv, 0.3f}; };
        if (t < 0.25f) return A(u, v);
        if (t < 0.5f) return mez(A(u, v), B(u, v), suave(0.25f, 0.5f, t));
        if (t < 0.75f) return B(u, v);
        return C(u, v);
    }, 4.0});
    e.push_back({"detallada", [](float u, float v, float t, float) {
        int bx = int(u * 60), by = int(v * 34);
        unsigned h = esc::hash2(bx + int(t * 8), by);
        Col c = {0.2f + 0.6f * ((h & 255) / 255.f), 0.2f + 0.6f * (((h >> 8) & 255) / 255.f), 0.2f + 0.6f * (((h >> 16) & 255) / 255.f)};
        if (((bx / 4) + (by / 4)) & 1) c = {c.r * 0.5f, c.g * 0.5f, c.b * 0.5f};
        return c;
    }, 3.0});
    return e;
}

inline u8 aU8(float x) { return u8(std::lround(std::min(1.f, std::max(0.f, x)) * 255.f)); }

// genera la escena como si fuera un decodificador: cuadros RGBA de w x h con tiempos (pts en us)
inline void generar(const Escena& e, int w, int h, double fps, double segundos, const std::function<void(const u8*, int, int, sc::i64, sc::i64)>& sink,
                    bool vfr = false, double periodo = 0) {
    int n = int(std::lround(segundos * fps));
    std::vector<u8> px(size_t(w) * h * 4);
    sc::i64 t = 0;
    sc::Rng rng(99);
    float asp = float(w) / h;
    for (int k = 0; k < n; k++) {
        float tt = periodo > 0 ? float(std::fmod(k / fps, periodo) / periodo) : float(k) / std::max(1, n - 1);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                Col c = e.f((x + 0.5f) / w, (y + 0.5f) / h, tt, asp);
                u8* o = &px[(size_t(y) * w + x) * 4];
                o[0] = aU8(c.r); o[1] = aU8(c.g); o[2] = aU8(c.b); o[3] = 255;
            }
        sc::i64 dur = sc::i64(1e6 / fps);
        if (vfr) dur = sc::i64(dur * (0.5 + 1.5 * rng.unit()));
        sink(px.data(), w, h, t, dur);
        t += dur;
    }
}

}  // namespace esc
