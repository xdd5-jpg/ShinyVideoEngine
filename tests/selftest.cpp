// pruebas automaticas del motor. compilar y correr (ver README al final de este archivo):
//   g++ -std=c++17 -O2 -pthread -o selftest tests/selftest.cpp && ./selftest [rapido]
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "escenas.hpp"
#include "gifs.hpp"

using namespace sc;

static int ok_ = 0, mal_ = 0;
static void chequear(bool c, const std::string& nombre, const std::string& detalle = "") {
    (c ? ok_ : mal_)++;
    std::printf("  [%s] %s%s%s\n", c ? " ok  " : "FALLA", nombre.c_str(), detalle.empty() ? "" : "  -> ", detalle.c_str());
}
static std::string fmt(const char* f, double a = 0, double b = 0, double c = 0, double d = 0) {
    char s[256]; std::snprintf(s, sizeof s, f, a, b, c, d); return s;
}

struct Fuente {
    std::unique_ptr<Cola> cola;
    InfoFuente inf;
};

static Fuente hacer(const esc::Escena& e, int w, int h, double fps, double seg, const Ajustes& a, bool vfr = false, double periodo = 0) {
    Fuente f;
    Param p = paramDe(a, w, h);
    f.cola.reset(new Cola());
    f.cola->abrirMemoria(p.gw, p.gh);
    Entrada en(*f.cola, p.gw, p.gh, p.fpsTope);
    esc::generar(e, w, h, fps, seg, [&](const u8* px, int ww, int hh, i64 t, i64 d) { en.rgba(px, ww, hh, t, d); }, vfr, periodo);
    f.inf = en.cerrar();
    return f;
}

static const esc::Escena& escena(const char* n) {
    static std::vector<esc::Escena> v = esc::todas();
    for (auto& e : v) if (e.nombre == std::string(n)) return e;
    return v[0];
}


static void t_basicos() {
    std::printf("\n== color, metricas y decodificador ==\n");
    // mismo par que se contrasto con scikit-image: ssim 0.992360933, psnr 26.822264
    int W = 48, H = 30; size_t N = size_t(W) * H;
    Rng r(5);
    std::vector<u8> a(N * 3), b(N * 3);
    for (size_t i = 0; i < N * 3; i++) {
        int base = int(128 + 90 * std::sin(i * 0.013));
        a[i] = u8(std::min(255, std::max(0, base + r.rango(40) - 20)));
        b[i] = u8(std::min(255, std::max(0, int(a[i]) + r.rango(41) - 20)));
    }
    std::vector<float> ya, yb; lumaDe(a.data(), N, ya); lumaDe(b.data(), N, yb);
    chequear(std::fabs(ssimLuma(ya, yb, W, H) - 0.992360933) < 2e-6, "SSIM igual al de scikit-image", fmt("%.9f", ssimLuma(ya, yb, W, H)));
    chequear(std::fabs(psnrRgb(a.data(), b.data(), N * 3) - 26.822264) < 1e-4, "PSNR igual al de numpy", fmt("%.6f", psnrRgb(a.data(), b.data(), N * 3)));
    chequear(ssimLuma(ya, ya, W, H) > 0.999999, "SSIM de una imagen consigo misma = 1");
    Lab l1 = aLab(200, 30, 90), l2 = aLab(10, 220, 140);
    chequear(std::fabs(l1.L - 0.5448720) < 1e-6 && std::fabs(dist(l1, l2) - 0.4450333) < 1e-6, "Oklab igual a la formula de referencia");
    int mal = 0;
    for (int i = 0; i < 2000; i++) { Rgb c{u8(r.rango(256)), u8(r.rango(256)), u8(r.rango(256))}; Lab l = aLab(c[0], c[1], c[2]); if (deLab(l) != c) mal++; }
    chequear(mal == 0, "RGB -> Oklab -> RGB sin perdida en 2000 colores al azar");
    // gif minimo de 1x1 con transparencia
    const u8 gif[] = {0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 1, 0, 1, 0, 0x80, 0, 0, 0xff, 0xff, 0xff, 0, 0, 0, 0x21, 0xf9, 4, 1, 0, 0, 0, 0, 0x2c, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x44, 1, 0, 0x3b};
    int n = 0; std::string err;
    bool d = decodificarGif(gif, sizeof gif, [&](const u8* px, int w, int h, i64, i64 dur) { n++; (void)px; (void)w; (void)h; (void)dur; }, err);
    chequear(d && n == 1, "decodificador GIF lee un GIF minimo");
    std::string basura(200, 'x');
    chequear(!decodificarGif(reinterpret_cast<const u8*>(basura.data()), basura.size(), [](const u8*, int, int, i64, i64) {}, err), "decodificador GIF rechaza basura", err);
}

// ---------------------------------------------------------------- GIF: varios cuadros, truncados, danados y archivos grandes

struct Decodificado { bool ok = false; int cuadros = 0, leidos = -1; std::string err; i64 durUs = 0; };

static Decodificado decodificar(const std::vector<u8>& b, const std::function<void(int, const u8*, int, int)>& ver = nullptr) {
    Decodificado d;
    d.ok = decodificarGif(b.data(), b.size(), [&](const u8* px, int w, int h, i64, i64 dur) {
        if (ver) ver(d.cuadros, px, w, h);
        d.cuadros++; d.durUs += dur;
    }, d.err, &d.leidos);
    return d;
}

static void t_gif() {
    std::printf("\n== decodificador GIF: varios cuadros, truncados, danados y archivos grandes ==\n");
    // 1. composicion de cuadros contra un modelo independiente
    {
        int mal = 0, total = 0, retardos = 0;
        for (unsigned semilla = 1; semilla <= 6; semilla++) {
            gifw::Gif g = gifw::variado(41 + int(semilla) * 7, 29 + int(semilla) * 3, 18, semilla);
            auto bytes = gifw::escribir(g);
            gifw::Compositor comp(g.w, g.h);
            std::vector<std::vector<u8>> esp;
            for (auto& c : g.cuadros) esp.push_back(comp.aplicar(g, c));
            Decodificado d = decodificar(bytes, [&](int k, const u8* px, int w, int h) {
                if (size_t(w) * h * 4 != esp[size_t(k)].size() || std::memcmp(px, esp[size_t(k)].data(), esp[size_t(k)].size()) != 0) mal++;
                total++;
            });
            i64 durEsp = 0; for (auto& c : g.cuadros) durEsp += i64(c.retardoCs <= 1 ? 10 : c.retardoCs) * 10000;
            if (!d.ok || d.cuadros != int(g.cuadros.size()) || d.durUs != durEsp) retardos++;
        }
        chequear(mal == 0 && total == 6 * 18, "GIF de varios cuadros: cada cuadro igual al modelo (subrectangulos, paletas locales, entrelazado, transparencia, disposal 0-3)", fmt("%.0f cuadros comparados", total));
        chequear(retardos == 0, "GIF de varios cuadros: cantidad de cuadros y duracion total exactas");
    }
    // 2. truncado en cualquier punto: nunca puede dar true
    {
        gifw::Gif g = gifw::variado(37, 23, 9, 11);
        auto bytes = gifw::escribir(g);
        int aceptados = 0, sinMensaje = 0, mintio = 0;
        std::string primero;
        for (size_t corte = 0; corte < bytes.size(); corte++) {
            std::vector<u8> t(bytes.begin(), bytes.begin() + long(corte));
            Decodificado d = decodificar(t);
            if (d.ok) { aceptados++; if (primero.empty()) primero = "corte en " + std::to_string(corte); }
            else if (d.err.empty()) sinMensaje++;
            if (d.cuadros != d.leidos && !d.ok && d.leidos >= 0) mintio++;
        }
        chequear(aceptados == 0, "GIF cortado en cualquier byte: nunca se acepta", fmt("%.0f cortes probados", double(bytes.size())) + (primero.empty() ? "" : ", " + primero));
        chequear(sinMensaje == 0, "GIF cortado: siempre explica que paso");
        chequear(mintio == 0, "GIF cortado: dice cuantos cuadros alcanzo a leer y coincide con los entregados");
        Decodificado completo = decodificar(bytes);
        chequear(completo.ok && completo.cuadros == 9, "el mismo GIF completo si se acepta");
        std::vector<u8> sinFin(bytes.begin(), bytes.end() - 1);
        Decodificado sf = decodificar(sinFin);
        chequear(!sf.ok && sf.cuadros == 9 && sf.err.find("marca de fin") != std::string::npos, "GIF sin la marca de fin: se rechaza aunque los 9 cuadros esten enteros", sf.err);
    }
    // 3. datos danados: no se cuelga ni se sale de memoria, y si falla lo dice
    {
        gifw::Gif g = gifw::variado(45, 31, 10, 21);
        auto bytes = gifw::escribir(g);
        Rng r(99);
        int falsosOk = 0, sinMensaje = 0;
        for (int i = 0; i < 600; i++) {
            auto t = bytes;
            const int golpes = 1 + r.rango(4);
            for (int k = 0; k < golpes; k++) t[size_t(r.rango(int(t.size())))] ^= u8(1 + r.rango(255));
            Decodificado d = decodificar(t);
            if (!d.ok && d.err.empty()) sinMensaje++;
            if (d.ok && d.cuadros != 10) falsosOk++;      // un golpe en pixeles puede dar otra imagen, pero no otra cantidad de cuadros
        }
        chequear(sinMensaje == 0, "600 GIF con bytes alterados: ninguno falla sin explicar");
        chequear(falsosOk <= 12, "600 GIF con bytes alterados: casi ninguno se acepta con otra cantidad de cuadros", fmt("%.0f de 600", falsosOk));
        std::vector<u8> enorme = bytes;
        // descriptor con 65535 x 65535: no debe reservar memoria a ciegas
        size_t pos = 13 + 3 * 256 + 19 + 8;
        while (pos + 9 < enorme.size() && enorme[pos] != 0x2C) pos++;
        for (int k = 5; k <= 8; k++) enorme[pos + size_t(k)] = 0xFF;
        Decodificado d = decodificar(enorme);
        chequear(!d.ok && !d.err.empty(), "cuadro de 65535x65535: se rechaza sin reservar 4 GB", d.err);
    }
}

static void t_gif_grande() {
    std::printf("\n== GIF grande: 576 cuadros de 480x270 (24 s a 24 fps) con ruido ==\n");
    gifw::Sintetico gg{480, 270, 576};
    Cronometro reloj;
    const int quiero[] = {0, 1, 100, 287, 400, 575};
    gifw::Gif g = gg.gif();
    std::vector<u8> bytes = gifw::escribir(g);
    const double mb = double(bytes.size()) / 1048576.0;
    g.cuadros.clear(); g.cuadros.shrink_to_fit();
    std::printf("  archivo generado: %.1f MB, %d cuadros, %.1f s\n", mb, gg.cuadros, reloj.seg());
    chequear(mb >= 25.0, "el GIF de prueba es grande (>= 25 MB)", fmt("%.1f MB", mb));
    i64 durEsp = 0; for (int k = 0; k < gg.cuadros; k++) durEsp += i64(gg.retardoCs(k)) * 10000;

    // decodificacion completa y cuadros sueltos contra el generador
    reloj.reiniciar();
    int mal = 0, comparados = 0;
    Decodificado d = decodificar(bytes, [&](int k, const u8* px, int w, int h) {
        if (w != gg.w || h != gg.h) { mal++; return; }
        for (int q : quiero) if (q == k) {
            std::vector<u8> idx; gg.cuadro(k, idx);
            const auto pal = gifw::paleta332();
            comparados++;
            for (size_t i = 0; i < idx.size(); i++)
                if (px[i * 4] != pal[idx[i] * 3] || px[i * 4 + 1] != pal[idx[i] * 3 + 1] || px[i * 4 + 2] != pal[idx[i] * 3 + 2] || px[i * 4 + 3] != 255) { mal++; break; }
        }
    });
    std::printf("  decodificacion: %.1f s\n", reloj.seg());
    chequear(d.ok && d.cuadros == gg.cuadros && d.leidos == gg.cuadros, "GIF grande: se leen los 576 cuadros", fmt("%.0f cuadros", d.cuadros));
    chequear(d.durUs == durEsp, "GIF grande: la duracion suma lo mismo que los retardos", fmt("%.2f s", double(d.durUs) * 1e-6));
    chequear(mal == 0 && comparados == 6, "GIF grande: seis cuadros repartidos (primero, medio y ultimo) iguales al generador", fmt("%.0f comparados", comparados));

    // truncados en tres puntos: ningun intento puede dar true ni entregar el video como completo
    for (double fr : {0.5, 0.97}) {
        std::vector<u8> t(bytes.begin(), bytes.begin() + long(double(bytes.size()) * fr));
        Decodificado dt = decodificar(t);
        chequear(!dt.ok && dt.cuadros > 0 && dt.cuadros < gg.cuadros && !dt.err.empty(), fmt("GIF grande cortado al %.0f%%: se rechaza", fr * 100), dt.err);
    }
    {
        std::vector<u8> t(bytes.begin(), bytes.end() - 1);
        Decodificado dt = decodificar(t);
        chequear(!dt.ok && dt.cuadros == gg.cuadros, "GIF grande sin el ultimo byte: se rechaza", dt.err);
    }

    // de punta a punta: cola, motor y duracion completa
    reloj.reiniciar();
    Ajustes a; a.perfil = Perfil::Media; a.presupuesto = 60000;
    Param p = paramDe(a, gg.w, gg.h);
    Cola cola; cola.abrirMemoria(p.gw, p.gh);
    Entrada en(cola, p.gw, p.gh, p.fpsTope);
    std::string err;
    bool lee = decodificarGif(bytes.data(), bytes.size(), [&](const u8* px, int w, int h, i64 t, i64 dd) { en.rgba(px, w, h, t, dd); }, err);
    InfoFuente inf = en.cerrar();
    chequear(lee && cola.n() > 100, "GIF grande: pasa por la cola sin perder el video", fmt("%.0f cuadros en la cola, fuente %.1f fps", cola.n(), inf.fpsMedio));
    Opciones op; op.lim.maxObjetos = a.presupuesto;
    Motor m(cola, inf, a, op);
    Resultado r = m.correr();
    std::printf("  motor Media: %.1f s, %ld objetos, rejilla %dx%d\n", reloj.seg(), r.objetos + r.disparadores, r.p.gw, r.p.gh);
    chequear(r.ok, "GIF grande: el motor termina con un nivel valido", r.ok ? "" : r.error);
    if (r.ok) chequear(std::fabs(r.duracionSeg - double(durEsp) * 1e-6) < 0.15, "GIF grande: el nivel dura lo mismo que el GIF", fmt("%.2f s de %.2f", r.duracionSeg, double(durEsp) * 1e-6));
}


// recorre los bloques de un GIF sin decodificar el LZW: cuadros y duracion esperados, independiente del decodificador
static bool escanearGif(const std::vector<u8>& b, int& cuadros, i64& durUs, int& w, int& h) {
    cuadros = 0; durUs = 0;
    if (b.size() < 13) return false;
    w = b[6] | (b[7] << 8); h = b[8] | (b[9] << 8);
    size_t i = 13;
    if (b[10] & 0x80) i += size_t(3) << ((b[10] & 7) + 1);
    int cs = 10;
    auto subbloques = [&] { while (i < b.size()) { u8 l = b[i++]; if (!l) return true; i += l; } return false; };
    while (i < b.size()) {
        u8 t = b[i++];
        if (t == 0x3B) return true;
        if (t == 0x21) {
            if (i >= b.size()) return false;
            u8 et = b[i++];
            if (et == 0xF9 && i + 4 < b.size()) cs = b[i + 2] | (b[i + 3] << 8);
            if (!subbloques()) return false;
        } else if (t == 0x2C) {
            if (i + 9 > b.size()) return false;
            u8 pk = b[i + 8]; i += 9;
            if (pk & 0x80) i += size_t(3) << ((pk & 7) + 1);
            i++;
            if (!subbloques()) return false;
            cuadros++; durUs += i64(cs <= 1 ? 10 : cs) * 10000; cs = 10;
        } else return false;
    }
    return false;
}

// GIF reales (no generados): se buscan en SC_MEDIOS o en tests/medios. Sin ellos la prueba se omite y se dice, no cuenta como superada
static void t_gif_reales() {
    namespace fs = std::filesystem;
    std::printf("\n== GIF reales ==\n");
    std::vector<fs::path> lista;
    std::vector<fs::path> dirs;
    if (const char* e = std::getenv("SC_MEDIOS")) dirs.push_back(e);
    dirs.push_back("medios"); dirs.push_back("tests/medios");
    for (auto& d : dirs) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (auto& it : fs::directory_iterator(d, ec)) if (it.path().extension() == ".gif") lista.push_back(it.path());
        if (!lista.empty()) break;
    }
    std::sort(lista.begin(), lista.end());
    if (lista.empty()) {
        std::printf("  OMITIDA: no hay GIF reales (pon archivos .gif en tests/medios o apunta SC_MEDIOS a una carpeta). No cuenta como superada\n");
        return;
    }
    for (auto& ruta : lista) {
        std::ifstream in(ruta, std::ios::binary);
        std::vector<u8> bytes((std::istreambuf_iterator<char>(in)), {});
        const std::string nom = ruta.filename().string();
        int esperados = 0, w = 0, h = 0; i64 durEsp = 0;
        const bool escan = escanearGif(bytes, esperados, durEsp, w, h);
        Cronometro reloj;
        Decodificado d = decodificar(bytes);
        std::printf("  %s: %.2f MB, %dx%d, %d cuadros, %.2f s, decodificado en %.2f s\n", nom.c_str(), double(bytes.size()) / 1048576.0, w, h, esperados, double(durEsp) * 1e-6, reloj.seg());
        chequear(escan && d.ok && d.cuadros == esperados && d.durUs == durEsp, nom + ": cuadros y duracion iguales a los que dice el propio archivo", fmt("%.0f cuadros", d.cuadros));
        if (esperados > 1) {
            std::vector<u8> t(bytes.begin(), bytes.begin() + long(double(bytes.size()) * 0.6));
            Decodificado dt = decodificar(t);
            chequear(!dt.ok && dt.cuadros < esperados, nom + ": cortado al 60% se rechaza", dt.err);
        }
        Ajustes a; a.perfil = Perfil::Media; a.presupuesto = 80000;
        Param p = paramDe(a, w, h);
        Cola cola; cola.abrirMemoria(p.gw, p.gh);
        Entrada en(cola, p.gw, p.gh, p.fpsTope);
        std::string err;
        decodificarGif(bytes.data(), bytes.size(), [&](const u8* px, int ww, int hh, i64 tt, i64 dd) { en.rgba(px, ww, hh, tt, dd); }, err);
        InfoFuente inf = en.cerrar();
        Opciones op; op.lim.maxObjetos = a.presupuesto;
        reloj.reiniciar();
        Motor m(cola, inf, a, op);
        Resultado r = m.correr();
        std::printf("    motor Media: %.1f s, %ld objetos + %ld triggers, rejilla %dx%d, ssim %.3f\n", reloj.seg(), r.objetos, r.disparadores, r.p.gw, r.p.gh, r.met.ssim);
        chequear(r.ok && std::fabs(r.duracionSeg - double(durEsp) * 1e-6) < 0.2, nom + ": el nivel dura lo mismo que el GIF", fmt("%.2f s de %.2f", r.duracionSeg, double(durEsp) * 1e-6));
    }
}

static void t_escenas(const Perfil pf) {
    std::printf("\n== escenas sinteticas, perfil %s ==\n", nombrePerfil(pf));
    std::printf("  %-14s %6s %6s %5s %5s %6s %6s %5s %5s %7s\n", "escena", "obj", "trig", "ssim", "dE95", "detal", "fluid", "viej", "band", "seg");
    for (auto& e : esc::todas()) {
        Ajustes a; a.perfil = pf;
        Fuente f = hacer(e, 320, 180, 24, e.seg, a);
        Motor m(*f.cola, f.inf, a);
        Resultado r = m.correr();
        bool det = true;
        {
            Motor m2(*f.cola, f.inf, a);
            Resultado r2 = m2.correr();
            det = r.nivel == r2.nivel;
        }
        std::printf("  %-14s %6ld %6ld %5.3f %5.3f %6.3f %6.3f %5.3f %5.3f %6.2fs\n", e.nombre.c_str(), r.objetos, r.disparadores, r.met.ssim, r.met.dEp95, r.met.detalle, r.met.fluidez, r.met.obsoletas, r.met.bandas, r.bench.totalSeg);
        chequear(r.ok && r.ver.errores == 0, e.nombre + ": nivel valido", r.ok ? "" : r.error);
        chequear(det, e.nombre + ": resultado reproducible (dos corridas iguales)");
        chequear(r.bench.errTemporalMaxUs < 5.0, e.nombre + ": disparadores en el instante exacto del cuadro", fmt("max %.2f us", r.bench.errTemporalMaxUs));
        chequear(r.objetos + r.disparadores <= a.presupuesto, e.nombre + ": respeta el presupuesto");
        chequear(std::fabs(r.duracionSeg - f.cola->finUs * 1e-6) < 1e-6, e.nombre + ": el nivel dura lo mismo que el video (no se recorta)", fmt("%.3f s", r.duracionSeg));
    }
}

static void t_perfiles() {
    std::printf("\n== perfiles y modo MAX (escena mov_complejo, 4 s) ==\n");
    std::printf("  %-8s %6s %6s %5s %5s %6s %7s %9s\n", "perfil", "obj", "trig", "ssim", "dE95", "detal", "seg", "rejilla");
    double ssimPrev = 0;
    int ultraGw = 0;
    for (int pf = 0; pf < 5; pf++) {
        const bool mx = pf == 4;
        Ajustes a; a.perfil = mx ? Perfil::Ultra : Perfil(pf); a.max = mx; a.fps = 24;
        if (mx) a.presupuesto = 150000;
        Fuente f = hacer(escena("mov_complejo"), 320, 180, 24, 4.0, a);
        Motor m(*f.cola, f.inf, a);
        Resultado r = m.correr();
        std::printf("  %-8s %6ld %6ld %5.3f %5.3f %6.3f %6.2fs %5dx%-3d %s\n", mx ? "MAX" : nombrePerfil(Perfil(pf)), r.objetos, r.disparadores, r.met.ssim, r.met.dEp95, r.met.detalle, r.bench.totalSeg, r.p.gw, r.p.gh, r.ok ? "" : r.error.c_str());
        if (!mx) {
            chequear(r.ok, std::string("perfil ") + nombrePerfil(Perfil(pf)) + " genera nivel valido");
            if (pf > 0) chequear(r.met.ssim >= ssimPrev - 0.01, std::string("la similitud no baja al subir de perfil (") + nombrePerfil(Perfil(pf)) + ")", fmt("%.3f -> %.3f", ssimPrev, r.met.ssim));
            ssimPrev = r.met.ssim;
            if (pf == 3) ultraGw = r.p.gw;
        } else {
            chequear(r.ok, "MAX genera nivel valido");
            chequear(r.p.gw > ultraGw, "MAX no es Ultra con otro nombre: parte de una rejilla mas fina", fmt("%.0f contra %.0f columnas", r.p.gw, ultraGw));
            chequear(r.met.ssim >= ssimPrev - 0.01, "MAX no queda por debajo de Ultra", fmt("%.3f contra %.3f", r.met.ssim, ssimPrev));
        }
    }
}

static void t_presupuesto() {
    std::printf("\n== presupuesto de objetos ==\n");
    Ajustes a; a.perfil = Perfil::Alta; a.presupuesto = 9000; a.fps = 24;
    Fuente f = hacer(escena("zoom"), 320, 180, 24, 4.0, a);
    Motor m(*f.cola, f.inf, a);
    Resultado r = m.correr();
    chequear(r.ok && r.objetos + r.disparadores <= a.presupuesto, "zoom 4 s con tope de 9000 objetos entra", fmt("%.0f objetos, ssim %.3f", double(r.objetos + r.disparadores), r.met.ssim));
    int pasos = 0; for (auto& d : r.decisiones) if (d.quien == "presupuesto" && d.texto.find("paso") == 0) pasos++;
    chequear(pasos >= 2, "cada recorte queda anotado en la bitacora", fmt("%.0f pasos", pasos));
    int iRes = -1, iFps = -1, k = 0;
    for (auto& d : r.decisiones) {
        if (d.quien != "presupuesto") continue;
        if (iRes < 0 && d.texto.find("se baja la resolucion") == 0) iRes = k;
        if (iFps < 0 && d.texto.find("se baja el tope de fps") == 0) iFps = k;
        k++;
    }
    chequear(iRes >= 0 && (iFps < 0 || iRes < iFps), "para ahorrar objetos se cede resolucion antes que fps", fmt("resolucion en paso %.0f, fps en paso %.0f", iRes, iFps));
    chequear(std::fabs(r.duracionSeg - f.cola->finUs * 1e-6) < 1e-6, "aun recortando calidad, el video se conserva completo", fmt("%.3f s", r.duracionSeg));
    Ajustes b; b.perfil = Perfil::Ultra; b.presupuesto = 300;
    Fuente g = hacer(escena("detallada"), 320, 180, 24, 3.0, b);
    Motor m2(*g.cola, g.inf, b);
    Resultado r2 = m2.correr();
    chequear(!r2.ok && !r2.cabe && r2.nivel.empty(), "si no cabe lo dice y no entrega un nivel degradado en silencio", r2.error.substr(0, 120));
}

static void t_validador() {
    std::printf("\n== validador con errores inyectados ==\n");
    Ajustes a; a.perfil = Perfil::Media;
    Fuente f = hacer(escena("multi_objetos"), 320, 180, 24, 3.0, a);
    Motor m(*f.cola, f.inf, a);
    Resultado r = m.correr();
    Disposicion d; Param p = r.p; LimitesNivel lim;
    chequear(r.ok && r.ver.limpio(), "nivel base limpio");
    auto verifica = [&](std::vector<ObjP> v) { Verificacion x; validarObjetos(v, d, p, lim, x); return x; };

    {   // grupo con objetos borrados -> Move apunta a la nada
        std::vector<ObjP> v = r.objs; int g = 0;
        for (auto& o : v) if (o.id == d.idMover) { g = o.objetivo; break; }
        v.erase(std::remove_if(v.begin(), v.end(), [&](const ObjP& o) { return o.id == d.idObjeto && o.grupo == g; }), v.end());
        Verificacion x = verifica(v);
        chequear(x.cuenta.count("ref_rota"), "detecta un Move sin objetos en el grupo");
        repararObjetos(v, d, lim);
        chequear(verifica(v).limpio(), "lo repara quitando el trigger huerfano");
    }
    {   // trigger duplicado
        std::vector<ObjP> v = r.objs;
        for (auto& o : r.objs) if (o.id == d.idMover) { v.push_back(o); break; }
        chequear(verifica(v).cuenta.count("move_repetido"), "detecta un grupo movido dos veces");
        repararObjetos(v, d, lim);
        chequear(verifica(v).limpio(), "lo repara");
    }
    {   // escala invalida y rgb fuera de rango
        std::vector<ObjP> v = r.objs;
        for (auto& o : v) if (o.id == d.idObjeto) { o.sx = -2; break; }
        for (auto& o : v) if (o.id == d.idColor) { o.r = 300; break; }
        Verificacion x = verifica(v);
        chequear(x.cuenta.count("escala") && x.cuenta.count("rgb"), "detecta escala y color invalidos");
        repararObjetos(v, d, lim);
        chequear(verifica(v).limpio(), "los corrige a valores validos");
    }
    {   // canal sin color: no se puede inventar
        std::vector<ObjP> v = r.objs;
        for (auto& o : v) if (o.id == d.idObjeto && o.z >= 0) { o.canal = 777; break; }
        chequear(verifica(v).cuenta.count("canal_sin_color"), "detecta un canal que nunca recibe color");
        repararObjetos(v, d, lim);
        chequear(!verifica(v).limpio(), "y no lo da por bueno al reparar (no inventa contenido)");
    }
    {   // texto danado
        std::string t = r.nivel;
        std::vector<ObjP> sal; Verificacion x;
        std::string cortado = t.substr(0, t.size() / 2 + 7);
        parsearNivel(cortado, sal, x);
        chequear(x.errores > 0, "detecta un texto de nivel cortado a la mitad");
        Verificacion y; std::string nan = t; nan.replace(nan.find(",2,") + 3, 1, "nan,x");
        parsearNivel(nan, sal, y);
        chequear(y.errores > 0, "detecta valores no numericos");
        Verificacion z; std::string clave = "1,211,2,10,3,10,99,5;";
        parsearNivel(clave, sal, z);
        chequear(z.cuenta.count("clave_desconocida"), "detecta claves que el emisor no produce");
    }
    {   // limite de objetos
        LimitesNivel chico; chico.maxObjetos = 100;
        Verificacion x; validarObjetos(r.objs, d, p, chico, x);
        chequear(x.cuenta.count("limite"), "avisa cuando se pasa el limite de objetos");
    }
}

static void t_temporal() {
    std::printf("\n== tiempo: fps variables y distintas frecuencias ==\n");
    Ajustes a; a.perfil = Perfil::Alta;
    Fuente v = hacer(escena("mov_rapido"), 320, 180, 30, 4.0, a, true);
    chequear(v.inf.vfr, "detecta frecuencia variable", fmt("fps medio %.1f, min %.1f, max %.1f", v.inf.fpsMedio, v.inf.fpsMin, v.inf.fpsMax));
    Motor m(*v.cola, v.inf, a);
    Resultado r = m.correr();
    chequear(r.ok && r.bench.errTemporalMaxUs < 5.0, "con fps variables cada cambio cae en su instante real", fmt("%.2f us de error maximo", r.bench.errTemporalMaxUs));
    // duracion total conservada: el ultimo cuadro de la cola termina donde terminaba la fuente
    chequear(std::fabs(v.cola->finUs * 1e-6 - v.inf.duracionUs * 1e-6) < 1e-6, "la duracion del video se conserva", fmt("%.3f s", v.cola->finUs * 1e-6));
    const double fpsList[] = {10, 24, 30, 60};
    for (double fps : fpsList) {
        Ajustes b; b.perfil = Perfil::Media; b.fps = 0;
        Fuente g = hacer(escena("multi_objetos"), 160, 90, fps, 2.0, b);
        Motor mm(*g.cola, g.inf, b);
        Resultado rr = mm.correr();
        chequear(rr.ok && rr.ver.limpio(), fmt("fuente a %.0f fps", fps) + ": nivel valido", fmt("%.0f cuadros usados, tope %.0f fps", rr.cuadrosUsados, rr.p.fpsTope));
        chequear(std::fabs(g.inf.fpsMediana - fps) < 0.6, fmt("fuente a %.0f fps", fps) + ": fps detectados", fmt("%.2f", g.inf.fpsMediana));
    }
    const int dims[][2] = {{640, 360}, {320, 240}, {90, 160}, {100, 100}, {48, 27}};
    for (auto& dm : dims) {
        Ajustes b; b.perfil = Perfil::Media;
        Fuente g = hacer(escena("estatica"), dm[0], dm[1], 12, 1.5, b);
        Motor mm(*g.cola, g.inf, b);
        Resultado rr = mm.correr();
        double aspF = double(dm[0]) / dm[1], aspG = double(rr.p.gw) / rr.p.gh;
        chequear(rr.ok && std::fabs(aspF - aspG) / aspF < 0.06, fmt("fuente %.0fx", dm[0]) + std::to_string(dm[1]) + ": nivel valido y proporcion conservada", fmt("rejilla %.0fx%.0f", rr.p.gw, rr.p.gh));
    }
}

static void t_checkpoint() {
    std::printf("\n== checkpoints y recuperacion ==\n");
    const char* ruta = "selftest_ck.bin";
    std::remove(ruta);
    Ajustes a; a.perfil = Perfil::Media; a.fps = 12;
    Fuente f = hacer(escena("mov_complejo"), 160, 90, 12, 24.0, a, false, 3.0);
    Opciones op; op.segMax = 60;
    Resultado ref;
    { Motor m(*f.cola, f.inf, a, op); ref = m.correr(); }
    chequear(ref.ok, "corrida de referencia sin checkpoint", fmt("%.0f trozos", double(ref.trozos.size())));
    op.checkpoint = ruta;
    op.abortarTrasTrozos = 3;
    { Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr(); chequear(r.cancelado, "corte simulado tras 3 trozos"); }
    op.abortarTrasTrozos = -1;
    {
        Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr();
        chequear(r.ok && r.reanudados >= 3, "retoma lo ya hecho", fmt("%.0f trozos reutilizados", r.reanudados));
        chequear(r.nivel == ref.nivel, "el nivel retomado es identico al de una corrida sin interrupcion", fmt("%.0f bytes", double(r.nivel.size())));
    }
    {   // dano en medio del archivo
        std::ifstream in(ruta, std::ios::binary);
        std::string datos((std::istreambuf_iterator<char>(in)), {});
        in.close();
        datos[datos.size() / 2] ^= 0x5A;
        std::ofstream out(ruta, std::ios::binary | std::ios::trunc); out.write(datos.data(), std::streamsize(datos.size())); out.close();
        Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr();
        bool avisa = false; for (auto& d : r.decisiones) if (d.quien == "checkpoint" && d.texto.find("danado") != std::string::npos) avisa = true;
        chequear(avisa, "detecta el archivo danado y lo avisa");
        chequear(r.ok && r.nivel == ref.nivel, "rehace solo lo dañado y el resultado sigue siendo identico", fmt("%.0f trozos reutilizados", r.reanudados));
    }
    {   // otra configuracion no debe reutilizar nada
        Ajustes b = a; b.perfil = Perfil::Alta;
        Fuente g = hacer(escena("mov_complejo"), 160, 90, 12, 24.0, b, false, 3.0);
        Motor m(*g.cola, g.inf, b, op); Resultado r = m.correr();
        chequear(r.ok && r.reanudados == 0, "un checkpoint de otra configuracion se descarta");
    }
    std::remove(ruta);
}

// lo mismo que t_checkpoint pero con MAX: el plan por presupuesto tiene que dar los mismos trozos al retomar
static void t_checkpoint_max() {
    std::printf("\n== MAX: checkpoints y recuperacion ==\n");
    const char* ruta = "selftest_ck_max.bin";
    std::remove(ruta);
    Ajustes a; a.perfil = Perfil::Ultra; a.max = true; a.fps = 12; a.presupuesto = 60000;
    Fuente f = hacer(escena("mov_complejo"), 160, 90, 12, 24.0, a, false, 3.0);
    Opciones op; op.segMax = 60; op.lim.maxObjetos = a.presupuesto;
    Resultado ref;
    { Motor m(*f.cola, f.inf, a, op); ref = m.correr(); }
    chequear(ref.ok, "MAX: corrida de referencia", fmt("%.0f trozos", double(ref.trozos.size())));
    op.checkpoint = ruta;
    op.abortarTrasTrozos = 3;
    { Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr(); chequear(r.cancelado, "MAX: corte simulado tras 3 trozos"); }
    op.abortarTrasTrozos = -1;
    {
        Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr();
        chequear(r.ok && r.reanudados >= 3, "MAX: retoma lo ya hecho", fmt("%.0f trozos reutilizados", r.reanudados));
        chequear(r.nivel == ref.nivel, "MAX: el nivel retomado es identico al de una corrida sin interrupcion");
    }
    {
        std::ifstream in(ruta, std::ios::binary);
        std::string datos((std::istreambuf_iterator<char>(in)), {});
        in.close();
        datos[datos.size() / 2] ^= 0x5A;
        std::ofstream out(ruta, std::ios::binary | std::ios::trunc); out.write(datos.data(), std::streamsize(datos.size())); out.close();
        Motor m(*f.cola, f.inf, a, op); Resultado r = m.correr();
        bool avisa = false; for (auto& d : r.decisiones) if (d.quien == "checkpoint" && d.texto.find("danado") != std::string::npos) avisa = true;
        chequear(avisa, "MAX: detecta el archivo danado y lo avisa");
        chequear(r.ok && r.nivel == ref.nivel, "MAX: rehace lo danado y el resultado sigue siendo identico", fmt("%.0f trozos reutilizados", r.reanudados));
    }
    {
        Ajustes b = a; b.max = false;
        Fuente g = hacer(escena("mov_complejo"), 160, 90, 12, 24.0, b, false, 3.0);
        Motor m(*g.cola, g.inf, b, op); Resultado r = m.correr();
        chequear(r.ok && r.reanudados == 0, "un checkpoint de MAX no se reutiliza en Ultra");
    }
    std::remove(ruta);
}

// MAX con videos de 241 a 480 cuadros: lo que estima para ajustar el presupuesto tiene que parecerse a lo que sale.
// Con sondas cortas (cada una arranca con un cuadro clave entero) se inflaba mucho: en un GIF real de 300 cuadros
// se estimaban 74000 objetos y salian 47800, y MAX bajaba la rejilla de mas
static void t_estimacion_max() {
    std::printf("\n== MAX: lo estimado contra lo real (videos de 300 cuadros) ==\n");
    const char* nombres[2] = {"mov_complejo", "multi_objetos"};
    for (const char* nom : nombres) {
        Ajustes a; a.perfil = Perfil::Ultra; a.max = true; a.fps = 12; a.presupuesto = 60000; a.ladoLargo = 72; a.colores = 32;
        Fuente f = hacer(escena(nom), 160, 90, 12, 25.0, a, false, 3.0);
        Opciones op; op.lim.maxObjetos = a.presupuesto;
        Motor m(*f.cola, f.inf, a, op);
        Resultado r = m.correr();
        const double real = double(r.objetos + r.disparadores);
        chequear(r.ok, std::string(nom) + ": MAX termina con 300 cuadros", fmt("%.0f cuadros, %.0f objetos", double(r.cuadrosUsados), real));
        if (!r.ok || r.estimado <= 0) continue;
        const double desv = std::fabs(double(r.estimado) - real) / real;
        chequear(desv <= 0.10, std::string(nom) + ": lo estimado se parece a lo real (10 % o menos)", fmt("estimado %.0f, real %.0f, desviacion %.1f %%", double(r.estimado), real, desv * 100));
    }
}

static void t_comparacion(bool rapido) {
    std::printf("\n== comparacion con el modelo del pipeline de Paimbnails (mismo video, misma rejilla, mismos cuadros, mismas metricas) ==\n");
    std::printf("  OJO: el modelo sigue lo que documenta su paper (cuadros enteros, paleta global, rectangulos sin tolerancia). No es el mod real.\n");
    std::printf("  %-14s %-6s | %7s %5s %5s | %7s %5s %5s | %6s %6s\n", "escena", "perfil", "modelo", "ssim", "dE95", "propio", "ssim", "dE95", "obj", "dssim");
    int menosYIgual = 0, menosPeor = 0, masObjetos = 0, total = 0;
    std::vector<Perfil> perfiles = rapido ? std::vector<Perfil>{Perfil::Media} : std::vector<Perfil>{Perfil::Baja, Perfil::Media, Perfil::Alta};
    for (Perfil pf : perfiles) {
        for (auto& e : esc::todas()) {
            Ajustes a; a.perfil = pf;
            Fuente f = hacer(e, 320, 180, 24, e.seg, a);
            Motor m(*f.cola, f.inf, a);
            Resultado r = m.correr();
            if (!r.ok) { std::printf("  %-14s %-6s | propio no genero nivel: %s\n", e.nombre.c_str(), nombrePerfil(pf), r.error.substr(0, 80).c_str()); continue; }
            std::vector<int> sel = seleccionar(*f.cola, r.p.fpsTope);
            ResultadoBase b = modeloPaimbnails(*f.cola, sel, r.p, 1);
            long ob = b.objetos + b.disparadores, op = r.objetos + r.disparadores;
            double rel = double(op) / std::max<long>(1, ob), dss = r.met.ssim - b.met.ssim;
            std::printf("  %-14s %-6s | %7ld %5.3f %5.3f | %7ld %5.3f %5.3f | %5.2fx %+6.3f\n", e.nombre.c_str(), nombrePerfil(pf), ob, b.met.ssim, b.met.dEp95, op, r.met.ssim, r.met.dEp95, rel, dss);
            total++;
            if (rel <= 0.9 && dss >= -0.01) menosYIgual++;
            else if (rel <= 0.9) menosPeor++;
            else masObjetos++;
        }
    }
    std::printf("  de %d pares: %d con <=0.9x objetos y similitud igual (-0.01 o mejor); %d con menos objetos pero menos similitud; %d sin ahorro\n", total, menosYIgual, menosPeor, masObjetos);
}

static void t_largo() {
    std::printf("\n== video largo: 5 minutos a 12 fps con movimiento continuo ==\n");
    Ajustes a; a.perfil = Perfil::Media; a.fps = 12;
    Cronometro cr;
    Fuente f = hacer(escena("mov_complejo"), 128, 72, 12, 300.0, a, false, 3.0);
    std::printf("  decodificacion sintetica: %.1f s, %d cuadros en la cola\n", cr.seg(), f.cola->n());
    Opciones op; op.maxEval = 240;
    Motor m(*f.cola, f.inf, a, op);
    Resultado r = m.correr();
    for (auto& d : r.decisiones) if (d.quien == "presupuesto") std::printf("  [presupuesto] %s\n", d.texto.c_str());
    std::printf("  ok=%d objetos=%ld disparadores=%ld grupos=%ld trozos=%zu ssim=%.3f dE95=%.3f tiempo=%.1fs ram_pico=%.0fMB cuello=%s\n", r.ok, r.objetos, r.disparadores, r.grupos, r.trozos.size(),
                r.met.ssim, r.met.dEp95, r.bench.totalSeg, r.bench.picoRamKb / 1024.0, r.bench.cuello.c_str());
    chequear(r.ok || !r.cabe, "termina con un nivel valido o con un 'no cabe' explicado", r.ok ? "" : r.error.substr(0, 140));
    if (r.ok) {
        chequear(r.objetos + r.disparadores <= a.presupuesto, "respeta el limite de objetos");
        chequear(std::fabs(r.duracionSeg - 300.0) < 0.2, "cubre los 300 s completos sin recortar", fmt("%.2f s", r.duracionSeg));
    }
}

// ---------------------------------------------------------------- MAX contra el video original
// Todo se mide contra la fuente a 320x180 y no contra la rejilla de cada sistema: una rejilla mas fina no puede salir
// "peor" solo porque se compara consigo misma. El nivel se muestra como lo vera el jugador: celdas cuadradas ampliadas
namespace refmax {
struct Medida { double ssim = 0, psnr = 0, dE = 0, perdida = 0, espurio = 0; };
static const int RW = 320, RH = 180;

struct Ref {
    const esc::Escena* e; double fps; int n;
    void original(int k, std::vector<u8>& rgb) const {
        float tt = float(k) / std::max(1, n - 1);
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

// 20 instantes repartidos; cada uno con su cuadro siguiente para contar los cambios que la fuente no pidio
template <class Mostrar>
static Medida medir(const Ref& r, int gw, int gh, const Mostrar& mostrar) {
    Medida m;
    const int M = 20;
    long est = 0, cam = 0;
    std::vector<u8> A, B, g0, g1, D0, D1;
    std::vector<float> YA, YD, GA, GD;
    const size_t N = size_t(RW) * RH;
    for (int j = 0; j < M; j++) {
        int k = int(i64(j) * (r.n - 2) / (M - 1));
        r.original(k, A); r.original(k + 1, B);
        mostrar(i64(std::llround(k * 1e6 / r.fps)), g0); ampliar(g0, gw, gh, D0);
        mostrar(i64(std::llround((k + 1) * 1e6 / r.fps)), g1); ampliar(g1, gw, gh, D1);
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
    }
    m.ssim /= M; m.psnr /= M; m.dE /= M; m.perdida /= M;
    m.espurio = est ? double(cam) / double(est) : 0;
    return m;
}

struct Corrida { bool ok = false; Medida m; long obj = 0, trig = 0; double fps = 0, seg = 0, ramMb = 0; int gw = 0, gh = 0; long visiblesPico = 0, ancho = 0; Resultado r; };

static Corrida correr(const esc::Escena& e, double dur, double periodo, const Ajustes& a) {
    Corrida c;
    Fuente f = hacer(e, RW, RH, 24, dur, a, false, periodo);
    Opciones op; op.lim.maxObjetos = a.presupuesto;      // en la app el limite del nivel es el presupuesto elegido
    Motor mo(*f.cola, f.inf, a, op);
    c.r = mo.correr();
    c.ok = c.r.ok;
    if (!c.ok) return c;
    Ref ref{&e, 24.0, int(std::lround(dur * 24))};
    Disposicion d;
    Reproductor rp(c.r.objs, d, c.r.p.gw, c.r.p.gh, c.r.p.celda);
    auto mostrar = [&](i64 us, std::vector<u8>& out) { rp.avanzarA(d.xDe(us)); rp.dibujar(out); };
    c.m = medir(ref, c.r.p.gw, c.r.p.gh, mostrar);
    c.obj = c.r.objetos; c.trig = c.r.disparadores;
    c.fps = c.r.duracionSeg > 0 ? double(c.r.cuadrosUsados) / c.r.duracionSeg : 0;
    c.seg = c.r.bench.totalSeg; c.ramMb = c.r.bench.picoRamKb / 1024.0;
    c.gw = c.r.p.gw; c.gh = c.r.p.gh; c.visiblesPico = c.r.bench.visiblesPico;
    return c;
}

static Corrida modeloPB(const esc::Escena& e, double dur, double periodo, long presupuesto, int colores, int maxCuadros) {
    Corrida c;
    Ajustes a; a.perfil = Perfil::Ultra;
    Fuente f;
    int gw = 0, gh = 0;
    rejillaPara(RW, RH, 320, gw, gh);
    f.cola.reset(new Cola());
    f.cola->abrirMemoria(gw, gh);
    Entrada en(*f.cola, gw, gh, 120);
    esc::generar(e, RW, RH, 24, dur, [&](const u8* px, int ww, int hh, i64 t, i64 d) { en.rgba(px, ww, hh, t, d); }, false, periodo);
    f.inf = en.cerrar();
    ResultadoBase rb = modeloPaimbnailsReal(*f.cola, colores, presupuesto, maxCuadros, 1);
    Ref ref{&e, 24.0, int(std::lround(dur * 24))};
    auto mostrar = [&](i64 us, std::vector<u8>& out) { rb.mostrar(us, out); };
    c.m = medir(ref, rb.W, rb.H, mostrar);
    c.ok = true; c.obj = rb.objetos; c.trig = rb.disparadores;
    double seg = double(f.cola->finUs) * 1e-6;
    c.fps = seg > 0 ? rb.distintos / seg : 0;
    c.gw = rb.W; c.gh = rb.H;
    return c;
}

static void fila(const char* esc_, const char* sis, const Corrida& c) {
    if (!c.ok) { std::printf("  %-13s %-8s sin nivel: %s\n", esc_, sis, c.r.error.substr(0, 70).c_str()); return; }
    std::printf("  %-13s %-8s %7ld %6ld %5.1f %3dx%-3d  %.3f %5.1f %5.2f %.3f %.4f  %6.1fs %4.0fMB\n", esc_, sis, c.obj, c.trig, c.fps, c.gw, c.gh, c.m.ssim, c.m.psnr, c.m.dE, c.m.perdida, c.m.espurio, c.seg, c.ramMb);
}

static void t_max(bool rapido) {
    std::printf("\n== MAX contra el video original (fuente 320x180, 24 fps, 3 s, tope 100000 objetos) ==\n");
    std::printf("  ssim/psnr/dE contra la fuente original; dE en Oklab x100; perd = detalle de bordes perdido; esp = cambios que la fuente no pidio\n");
    std::printf("  %-13s %-8s %7s %6s %5s %-8s  %-5s %5s %5s %5s %6s  %7s %6s\n", "escena", "sistema", "obj", "trig", "fps", "rejilla", "ssim", "psnr", "dE", "perd", "esp", "seg", "ram");
    std::vector<std::string> nombres = rapido ? std::vector<std::string>{"detallada", "cambio_luz"} : std::vector<std::string>{"estatica", "mov_rapido", "mov_complejo", "multi_objetos", "camara_pan", "zoom", "rotacion", "sombras", "gradientes", "cambio_luz", "transicion", "detallada"};
    double sU = 0, sX = 0, sP = 0, eU = 0, eX = 0, eP = 0;
    int ganaUltra = 0, ganaPB = 0, n = 0;
    for (auto& nom : nombres) {
        const esc::Escena& e = escena(nom.c_str());
        Ajustes u; u.perfil = Perfil::Ultra; u.presupuesto = 100000;
        Ajustes x; x.perfil = Perfil::Ultra; x.max = true; x.presupuesto = 100000;
        Corrida cu = correr(e, e.seg, 0, u), cx = correr(e, e.seg, 0, x);
        Corrida cp = modeloPB(e, e.seg, 0, 50000, 64, 120);
        fila(nom.c_str(), "Ultra", cu); fila(nom.c_str(), "MAX", cx); fila(nom.c_str(), "PB-real*", cp);
        chequear(cx.ok, "MAX genera nivel en " + nom);
        if (!cx.ok || !cu.ok) continue;
        chequear(cx.obj + cx.trig <= x.presupuesto, "MAX respeta el tope de objetos en " + nom, fmt("%.0f de %.0f", double(cx.obj + cx.trig), double(x.presupuesto)));
        chequear(std::fabs(cx.r.duracionSeg - e.seg) < 0.1, "MAX conserva la duracion completa en " + nom, fmt("%.2f s de %.2f", cx.r.duracionSeg, e.seg));
        chequear(cx.m.ssim >= cu.m.ssim - 0.003 && cx.m.dE <= cu.m.dE * 1.05 + 0.05, "MAX no queda por debajo de Ultra contra el original en " + nom, fmt("ssim %.3f contra %.3f, dE %.2f contra %.2f", cx.m.ssim, cu.m.ssim, cx.m.dE, cu.m.dE));
        n++; sU += cu.m.ssim; sX += cx.m.ssim; sP += cp.m.ssim; eU += cu.m.dE; eX += cx.m.dE; eP += cp.m.dE;
        if (cx.m.ssim > cu.m.ssim + 0.002) ganaUltra++;
        if (cx.m.ssim > cp.m.ssim + 0.002) ganaPB++;
    }
    if (n > 0) {
        std::printf("  promedio de %d escenas:  Ultra ssim %.3f dE %.2f | MAX ssim %.3f dE %.2f | PB-real* ssim %.3f dE %.2f\n", n, sU / n, eU / n, sX / n, eX / n, sP / n, eP / n);
        std::printf("  MAX supera a Ultra en %d escenas y al modelo de Paimbnails en %d (margen de 0.002 de ssim)\n", ganaUltra, ganaPB);
        std::printf("  * modelo con las reglas del codigo real de Paimbnails, no el mod ejecutado: ver modeloPaimbnailsReal en src/engine.hpp\n");
        chequear(sX / n >= sU / n + 0.005, "en promedio MAX supera a Ultra contra el original", fmt("%.3f contra %.3f", sX / n, sU / n));
    }
    if (rapido) return;

    // presupuesto justo: MAX tiene que entrar igual que los demas, cediendo en el orden anunciado
    std::printf("\n  -- presupuesto ajustado (25000 objetos, mov_complejo) --\n");
    {
        const esc::Escena& e = escena("mov_complejo");
        Ajustes u; u.perfil = Perfil::Ultra; u.presupuesto = 25000;
        Ajustes x = u; x.max = true;
        Corrida cu = correr(e, e.seg, 0, u), cx = correr(e, e.seg, 0, x);
        fila("mov_complejo", "Ultra", cu); fila("mov_complejo", "MAX", cx);
        chequear(cx.ok && cx.obj + cx.trig <= x.presupuesto, "MAX entra en un presupuesto ajustado", cx.ok ? fmt("%.0f de %.0f", double(cx.obj + cx.trig), double(x.presupuesto)) : cx.r.error);
        if (cx.ok) chequear(std::fabs(cx.r.duracionSeg - e.seg) < 0.1, "con presupuesto ajustado MAX tampoco recorta la duracion", fmt("%.2f s", cx.r.duracionSeg));
        if (cx.ok && cu.ok) chequear(cx.m.ssim >= cu.m.ssim - 0.01, "con presupuesto ajustado MAX no queda por debajo de Ultra", fmt("%.3f contra %.3f", cx.m.ssim, cu.m.ssim));
    }
}

}  // namespace refmax

int main(int argc, char** argv) {
    bool rapido = argc > 1 && std::string(argv[1]) == "rapido";
    const bool soloGif = argc > 1 && std::string(argv[1]) == "gif";       // solo los GIF, para iterar rapido
    if (argc > 1 && std::string(argv[1]) == "estimacion") { t_estimacion_max(); return mal_ ? 1 : 0; }
    Cronometro total;
    t_basicos();
    t_gif();
    t_gif_grande();
    t_gif_reales();
    if (soloGif) {
        std::printf("\nresumen: %d ok, %d fallas, %.1f s\n", ok_, mal_, total.seg());
        return mal_ ? 1 : 0;
    }
    t_escenas(Perfil::Media);
    t_perfiles();
    t_presupuesto();
    t_validador();
    t_temporal();
    t_checkpoint();
    if (!rapido) t_checkpoint_max();
    if (!rapido) t_estimacion_max();
    t_comparacion(rapido);
    refmax::t_max(rapido);
    if (!rapido) t_largo();
    std::printf("\nresumen: %d ok, %d fallas, %.1f s\n", ok_, mal_, total.seg());
    return mal_ ? 1 : 0;
}
