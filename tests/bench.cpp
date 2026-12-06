// benchmark de MAX: todo se mide contra el video ORIGINAL a resolucion de referencia, no contra la rejilla de cada sistema
// compilar:  g++ -std=c++17 -O2 -pthread -I src -o bench tests/bench.cpp
// escenas sinteticas:  ./bench <escena|todas> <presupuesto> <segundos> <periodo> <sistemas>
// un GIF real:         ./bench --archivo ruta.gif <presupuesto> <sistemas>
//   sistemas: u = Ultra, x = MAX, p = modelo Paimbnails (maximo), d = modelo Paimbnails (por defecto)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "escenas.hpp"
using namespace sc;

struct Medida { double ssim = 0, psnr = 0, dE = 0, perdida = 0, espurio = 0; };

static int RW = 320, RH = 180;       // en un archivo real RH sale de la proporcion del video

// un instante del video original (y el cuadro que le sigue) ya a resolucion de referencia
struct Muestra { i64 us = 0, usSig = 0; std::vector<u8> A, B; };

struct Ref {
    const esc::Escena* e; double fps, seg, periodo; int n;
    void original(int k, std::vector<u8>& rgb) const {
        float tt = periodo > 0 ? float(std::fmod(k / fps, periodo) / periodo) : float(k) / std::max(1, n - 1);
        rgb.resize(size_t(RW) * RH * 3);
        float asp = float(RW) / RH;
        for (int y = 0; y < RH; y++)
            for (int x = 0; x < RW; x++) {
                esc::Col c = e->f((x + 0.5f) / RW, (y + 0.5f) / RH, tt, asp);
                u8* o = &rgb[(size_t(y) * RW + x) * 3];
                o[0] = esc::aU8(c.r); o[1] = esc::aU8(c.g); o[2] = esc::aU8(c.b);
            }
    }
};

static void ampliar(const std::vector<u8>& g, int gw, int gh, std::vector<u8>& out) {
    out.resize(size_t(RW) * RH * 3);
    for (int y = 0; y < RH; y++) {
        int gy = std::min(gh - 1, y * gh / RH);
        for (int x = 0; x < RW; x++) {
            int gx = std::min(gw - 1, x * gw / RW);
            std::memcpy(&out[(size_t(y) * RW + x) * 3], &g[(size_t(gy) * gw + gx) * 3], 3);
        }
    }
}

static const int MUESTRAS = 20;

static std::vector<Muestra> muestrasDeEscena(const Ref& r) {
    std::vector<Muestra> v(MUESTRAS);
    for (int j = 0; j < MUESTRAS; j++) {
        int k = int(i64(j) * (r.n - 2) / (MUESTRAS - 1));
        r.original(k, v[size_t(j)].A); r.original(k + 1, v[size_t(j)].B);
        v[size_t(j)].us = i64(std::llround(k * 1e6 / r.fps));
        v[size_t(j)].usSig = i64(std::llround((k + 1) * 1e6 / r.fps));
    }
    return v;
}

// muestras repartidas por el video; cada una con su cuadro siguiente para medir cambios que la fuente no pidio
template <class Mostrar>
static Medida medir(const std::vector<Muestra>& muestras, int gw, int gh, const Mostrar& mostrar) {
    Medida m;
    int cnt = 0; long est = 0, cam = 0;
    std::vector<u8> g0, g1, D0, D1;
    std::vector<float> YA, YD, GA, GD;
    for (const Muestra& mu : muestras) {
        const std::vector<u8>& A = mu.A;
        const std::vector<u8>& B = mu.B;
        mostrar(mu.us, g0); ampliar(g0, gw, gh, D0);
        mostrar(mu.usSig, g1); ampliar(g1, gw, gh, D1);
        size_t N = size_t(RW) * RH;
        lumaDe(A.data(), N, YA); lumaDe(D0.data(), N, YD);
        m.ssim += ssimLuma(YA, YD, RW, RH);
        m.psnr += psnrRgb(A.data(), D0.data(), N * 3);
        double de = 0;
        for (size_t i = 0; i < N; i += 3) de += dist(aLab(A[i * 3], A[i * 3 + 1], A[i * 3 + 2]), aLab(D0[i * 3], D0[i * 3 + 1], D0[i * 3 + 2]));
        m.dE += de / double((N + 2) / 3) * 100.0;
        gradiente(YA, RW, RH, GA); gradiente(YD, RW, RH, GD);
        double sa = 0, sm = 0;
        for (size_t i = 0; i < N; i++) { sa += GA[i]; sm += std::min(GA[i], GD[i]); }
        m.perdida += sa > 1e-6 ? 1.0 - sm / sa : 0.0;
        for (size_t i = 0; i < N; i++) {
            int dS = std::abs(int(A[i * 3]) - B[i * 3]) + std::abs(int(A[i * 3 + 1]) - B[i * 3 + 1]) + std::abs(int(A[i * 3 + 2]) - B[i * 3 + 2]);
            if (dS >= 6) continue;
            est++;
            int dO = std::abs(int(D0[i * 3]) - D1[i * 3]) + std::abs(int(D0[i * 3 + 1]) - D1[i * 3 + 1]) + std::abs(int(D0[i * 3 + 2]) - D1[i * 3 + 2]);
            if (dO >= 12) cam++;
        }
        cnt++;
    }
    m.ssim /= cnt; m.psnr /= cnt; m.dE /= cnt; m.perdida /= cnt;
    m.espurio = est ? double(cam) / double(est) : 0;
    return m;
}

struct F { std::unique_ptr<Cola> cola; InfoFuente inf; };
static F hacer(const esc::Escena& e, int w, int h, double fps, double seg, const Ajustes& a, double periodo, int ladoForzado = 0, int fpsTope = 0) {
    F f; Param p = paramDe(a, w, h);
    int gw = p.gw, gh = p.gh, tope = int(p.fpsTope);
    if (ladoForzado) { rejillaPara(w, h, ladoForzado, gw, gh); tope = fpsTope; }
    f.cola.reset(new Cola()); f.cola->abrirMemoria(gw, gh);
    Entrada en(*f.cola, gw, gh, tope);
    esc::generar(e, w, h, fps, seg, [&](const u8* px, int ww, int hh, i64 t, i64 d) { en.rgba(px, ww, hh, t, d); }, false, periodo);
    f.inf = en.cerrar(); return f;
}

static void linea(const char* esc_, const char* sis, long B, long obj, long trig, double fpsEf, int gw, int gh, const Medida& m, double parp, double fluid, double seg, double ram, long vis, const char* nota) {
    std::printf("%-13s %-9s %7ld | %7ld %6ld %5.1f %3dx%-3d | ssim %.3f psnr %5.1f dE %5.2f perdDet %.3f espurio %.4f | parp %.4f fluid %.2f | %6.1fs %4.0fMB vis %ld %s\n",
                esc_, sis, B, obj, trig, fpsEf, gw, gh, m.ssim, m.psnr, m.dE, m.perdida, m.espurio, parp, fluid, seg, ram, vis, nota);
    std::fflush(stdout);
}

// ---------------------------------------------------------------- archivo real
static std::vector<u8> reducirRgb(const u8* rgba, int w, int h, int ow, int oh) {
    std::vector<u8> o(size_t(ow) * oh * 3);
    for (int y = 0; y < oh; y++) {
        const int y0 = y * h / oh, y1 = std::max(y0 + 1, (y + 1) * h / oh);
        for (int x = 0; x < ow; x++) {
            const int x0 = x * w / ow, x1 = std::max(x0 + 1, (x + 1) * w / ow);
            double a[3] = {0, 0, 0}; int n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    const u8* p = rgba + (size_t(yy) * w + xx) * 4;
                    if (p[3] == 0) { a[0] += 0; a[1] += 0; a[2] += 0; }       // sin color: negro, igual que hace el motor
                    else { a[0] += p[0]; a[1] += p[1]; a[2] += p[2]; }
                    n++;
                }
            for (int k = 0; k < 3; k++) o[(size_t(y) * ow + x) * 3 + size_t(k)] = u8(std::lround(a[k] / n));
        }
    }
    return o;
}

struct Archivo {
    std::string nombre;
    std::vector<unsigned char> bytes;
    int w = 0, h = 0, n = 0;
    std::vector<i64> inicio;          // microsegundos de cada cuadro
    i64 durUs = 0;
};

static bool leerGif(const char* ruta, Archivo& a) {
    std::ifstream in(ruta, std::ios::binary);
    if (!in) return false;
    a.bytes.assign(std::istreambuf_iterator<char>(in), {});
    a.nombre = std::filesystem::path(ruta).filename().string();
    std::string err;
    bool ok = decodificarGif(a.bytes.data(), a.bytes.size(), [&](const u8*, int w, int h, i64 t, i64 d) {
        a.w = w; a.h = h; a.inicio.push_back(t); a.durUs = t + d; a.n++;
    }, err);
    if (!ok) std::fprintf(stderr, "%s: %s\n", ruta, err.c_str());
    return ok;
}

static std::unique_ptr<Cola> colaDeArchivo(const Archivo& a, int gw, int gh, int tope, InfoFuente& inf) {
    std::unique_ptr<Cola> c(new Cola());
    c->abrirMemoria(gw, gh);
    Entrada en(*c, gw, gh, tope);
    std::string err;
    decodificarGif(a.bytes.data(), a.bytes.size(), [&](const u8* px, int w, int h, i64 t, i64 d) { en.rgba(px, w, h, t, d); }, err);
    inf = en.cerrar();
    return c;
}

static int modoArchivo(int argc, char** argv) {
    const char* ruta = argc > 2 ? argv[2] : "";
    const long B = argc > 3 ? std::atol(argv[3]) : 80000;
    const std::string sis = argc > 4 ? argv[4] : "uxpd";
    Archivo a;
    if (!leerGif(ruta, a)) { std::fprintf(stderr, "no se pudo leer %s como GIF completo\n", ruta); return 1; }
    if (a.n < 3) { std::fprintf(stderr, "%s tiene %d cuadro(s): para medir hacen falta al menos 3, no se mide\n", ruta, a.n); return 2; }
    RW = 320; RH = std::max(2, int(std::lround(320.0 * a.h / a.w)));
    std::printf("archivo %s: %.2f MB, %dx%d, %d cuadros, %.2f s, fuente %.1f fps; referencia %dx%d, presupuesto %ld\n", a.nombre.c_str(),
                double(a.bytes.size()) / 1048576.0, a.w, a.h, a.n, double(a.durUs) * 1e-6, a.n / (double(a.durUs) * 1e-6), RW, RH, B);
    // cuadros de referencia a resolucion reducida: solo los que se miden
    std::vector<Muestra> muestras(MUESTRAS);
    std::vector<int> quiero(MUESTRAS);
    for (int j = 0; j < MUESTRAS; j++) quiero[size_t(j)] = int(i64(j) * (a.n - 2) / (MUESTRAS - 1));
    {
        int k = 0; std::string err;
        decodificarGif(a.bytes.data(), a.bytes.size(), [&](const u8* px, int w, int h, i64 t, i64) {
            for (int j = 0; j < MUESTRAS; j++) {
                if (quiero[size_t(j)] == k) { muestras[size_t(j)].us = t; muestras[size_t(j)].A = reducirRgb(px, w, h, RW, RH); }
                if (quiero[size_t(j)] + 1 == k) { muestras[size_t(j)].usSig = t; muestras[size_t(j)].B = reducirRgb(px, w, h, RW, RH); }
            }
            k++;
        }, err);
    }
    const char* nom = a.nombre.c_str();
    for (char s : sis) {
        if (s == 'u' || s == 'x') {
            Ajustes aj; aj.perfil = Perfil::Ultra; aj.max = s == 'x'; aj.presupuesto = B;
            Param p = paramDe(aj, a.w, a.h);
            InfoFuente inf;
            auto cola = colaDeArchivo(a, p.gw, p.gh, int(p.fpsTope), inf);
            Opciones op; op.lim.maxObjetos = B; Motor m(*cola, inf, aj, op);
            Resultado r = m.correr();
            if (!r.ok) { std::printf("%-13s %-9s %7ld | sin nivel: %s\n", nom, s == 'x' ? "MAX" : "Ultra", B, r.error.substr(0, 90).c_str()); continue; }
            if (std::getenv("SC_NOTAS"))
                for (const Decision& dc : r.decisiones) std::fprintf(stderr, "  [%s] %s\n", dc.quien.c_str(), dc.texto.c_str());
            Disposicion d;
            Reproductor rp(r.objs, d, r.p.gw, r.p.gh, r.p.celda);
            auto mostrar = [&](i64 us, std::vector<u8>& out) { rp.avanzarA(d.xDe(us)); rp.dibujar(out); };
            Medida md = medir(muestras, r.p.gw, r.p.gh, mostrar);
            double fpsEf = r.duracionSeg > 0 ? double(r.cuadrosUsados) / r.duracionSeg : 0;
            char nota[96]; std::snprintf(nota, sizeof nota, "dur %.2f s lam %.3f", r.duracionSeg, r.p.lambda);
            linea(nom, s == 'x' ? "MAX" : "Ultra", B, r.objetos, r.disparadores, r.met.fpsEfectivo > 0 ? r.met.fpsEfectivo : fpsEf, r.p.gw, r.p.gh, md, r.met.parpadeo, r.met.fluidez, r.bench.totalSeg, r.bench.picoRamKb / 1024.0, r.bench.visiblesPico, nota);
        }
        if (s == 'p' || s == 'd') {
            int gw = 0, gh = 0; rejillaPara(a.w, a.h, 320, gw, gh);
            InfoFuente inf;
            auto cola = colaDeArchivo(a, gw, gh, 120, inf);
            ResultadoBase rb = s == 'p' ? modeloPaimbnailsReal(*cola, 64, std::min(B, 50000L), 120, 1) : modeloPaimbnailsReal(*cola, 24, 12000, 90, 1);
            auto mostrar = [&](i64 us, std::vector<u8>& out) { rb.mostrar(us, out); };
            Medida md = medir(muestras, rb.W, rb.H, mostrar);
            double seg2 = double(cola->finUs) * 1e-6;
            char nota[64]; std::snprintf(nota, sizeof nota, "%d cuadros", rb.distintos);
            linea(nom, s == 'p' ? "PB-max" : "PB-def", s == 'p' ? std::min(B, 50000L) : 12000, rb.objetos, rb.disparadores, seg2 > 0 ? rb.distintos / seg2 : 0, rb.W, rb.H, md, rb.met.parpadeo, rb.met.fluidez, 0, 0, 0, nota);
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--archivo") return modoArchivo(argc, argv);
    // uso: bench_max <escena|todas> <presupuesto> <segundos> <periodo> <sistemas: u=ultra x=max p=pb-max d=pb-defecto>
    std::string que = argc > 1 ? argv[1] : "todas";
    long B = argc > 2 ? std::atol(argv[2]) : 20000;
    double seg = argc > 3 ? std::atof(argv[3]) : 0;
    double periodo = argc > 4 ? std::atof(argv[4]) : 0;
    std::string sis = argc > 5 ? argv[5] : "uxpd";
    auto escenas = esc::todas();
    for (auto& e : escenas) {
        if (que != "todas" && e.nombre != que) continue;
        double dur = seg > 0 ? seg : e.seg;
        const double fps = 24;
        Ref ref{&e, fps, dur, periodo, int(std::lround(dur * fps))};
        const std::vector<Muestra> muestras = muestrasDeEscena(ref);
        for (char s : sis) {
            if (s == 'u' || s == 'x') {
                Ajustes a; a.perfil = Perfil::Ultra; a.max = s == 'x'; a.presupuesto = B;
                F f = hacer(e, RW, RH, fps, dur, a, periodo);
                Opciones op; op.lim.maxObjetos = B; Motor m(*f.cola, f.inf, a, op);
                Resultado r = m.correr();
                if (!r.ok) { std::printf("%-13s %-9s %7ld | sin nivel: %s\n", e.nombre.c_str(), s == 'x' ? "MAX" : "Ultra", B, r.error.substr(0, 90).c_str()); continue; }
                Disposicion d;
                Reproductor rp(r.objs, d, r.p.gw, r.p.gh, r.p.celda);
                auto mostrar = [&](i64 us, std::vector<u8>& out) { rp.avanzarA(d.xDe(us)); rp.dibujar(out); };
                Medida md = medir(muestras, r.p.gw, r.p.gh, mostrar);
                double fpsEf = r.duracionSeg > 0 ? double(r.cuadrosUsados) / r.duracionSeg : 0;
                char nota[64]; std::snprintf(nota, sizeof nota, "lam %.3f", r.p.lambda);
                linea(e.nombre.c_str(), s == 'x' ? "MAX" : "Ultra", B, r.objetos, r.disparadores, r.met.fpsEfectivo > 0 ? r.met.fpsEfectivo : fpsEf, r.p.gw, r.p.gh, md, r.met.parpadeo, r.met.fluidez, r.bench.totalSeg, r.bench.picoRamKb / 1024.0, r.bench.visiblesPico, nota);
            }
            if (s == 'p' || s == 'd') {
                Ajustes a; a.perfil = Perfil::Ultra;
                F f = hacer(e, RW, RH, fps, dur, a, periodo, 320, 120);
                ResultadoBase rb = s == 'p' ? modeloPaimbnailsReal(*f.cola, 64, std::min(B, 50000L), 120, 1) : modeloPaimbnailsReal(*f.cola, 24, 12000, 90, 1);
                auto mostrar = [&](i64 us, std::vector<u8>& out) { rb.mostrar(us, out); };
                Medida md = medir(muestras, rb.W, rb.H, mostrar);
                double seg2 = double(f.cola->finUs) * 1e-6;
                char nota[64]; std::snprintf(nota, sizeof nota, "%d cuadros", rb.distintos);
                linea(e.nombre.c_str(), s == 'p' ? "PB-max" : "PB-def", s == 'p' ? std::min(B, 50000L) : 12000, rb.objetos, rb.disparadores, seg2 > 0 ? rb.distintos / seg2 : 0, rb.W, rb.H, md, rb.met.parpadeo, rb.met.fluidez, 0, 0, 0, nota);
            }
        }
    }
}
