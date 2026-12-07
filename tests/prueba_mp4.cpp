// pruebas del lector MP4 de Android (src/main.cpp, mp4::) con una imitacion del NDK en tests/fake_ndk. Solo ejercita la logica
// propia (tablas, conversion YUV, fin de flujo); el decodificador de hardware real solo se puede probar en un telefono.
//   g++ -std=c++20 -O2 -pthread -I src -I tests/fake_ndk -o prueba_mp4 tests/prueba_mp4.cpp && ./prueba_mp4
#define SC_SIN_GEODE 1
#define SC_PROBAR_MP4 1
#include "../src/main.cpp"
static int mal = 0;
static std::string rutaFalsa;   // el lector ahora abre el archivo de verdad, aunque el NDK imitado no lo lea
static void chequear(bool c, const std::string& n) { std::printf("  [%s] %s\n", c ? " ok  " : "FALLA", n.c_str()); if (!c) mal++; }
static void esperar(Trabajo& t) { while (!t.terminado) std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
// referencia independiente: BT.601 limitado en coma flotante
static void ref601(int y, int u, int v, int out[3]) {
    double c = (y - 16) * 1.164383, d = u - 128, e = v - 128;
    double r = c + 1.596027 * e, g = c - 0.391762 * d - 0.812968 * e, b = c + 2.017232 * d;
    auto cl = [](double x) { return int(std::min(255.0, std::max(0.0, x)) + 0.5); };
    out[0] = cl(r); out[1] = cl(g); out[2] = cl(b);
}
static void probar(int fmt) {
    std::printf("\n== decodificador MP4 (imitacion del NDK), formato de color %d ==\n", fmt);
    fakeCfg().colorFormat = fmt;
    auto d = mp4::sondear(rutaFalsa);
    chequear(d.err.empty() && d.w == 100 && d.h == 60, "lee tamano y salta la pista de audio");
    chequear(std::fabs(d.seg - 0.4) < 1e-6, "lee la duracion");
    struct F { std::vector<unsigned char> px; sc::i64 pts, dur; int w, h; };
    std::vector<F> fr;
    std::atomic<bool> cancelar{false};
    std::string err;
    bool ok = mp4::decodificar(rutaFalsa, 0, [&](const unsigned char* p, int w, int h, sc::i64 pts, sc::i64 dur) { fr.push_back({std::vector<unsigned char>(p, p + size_t(w) * h * 4), pts, dur, w, h}); }, cancelar, [](double) {}, err);
    chequear(ok, "decodifica hasta el final (EOS)");
    chequear(fr.size() == 10, "entrega los 10 cuadros: " + std::to_string(fr.size()));
    if (fr.size() != 10) return;
    chequear(fr[0].w == 100 && fr[0].h == 60, "recorta al area visible aunque el buffer sea de 128x64");
    bool pts = fr[0].pts == 0;
    for (size_t i = 1; i < fr.size(); i++) pts = pts && fr[i].pts == sc::i64(i) * 40000;
    chequear(pts, "tiempos relativos al primer cuadro, cada 40 ms");
    int peor = 0;
    for (int f = 0; f < 10; f++)
        for (int y = 0; y < 60; y += 3)
            for (int x = 0; x < 100; x += 3) {
                int e[3]; ref601(fakeY(x, y, f), fakeU(f), fakeV(f), e);
                const unsigned char* q = &fr[size_t(f)].px[(size_t(y) * 100 + x) * 4];
                for (int k = 0; k < 3; k++) peor = std::max(peor, std::abs(int(q[k]) - e[k]));
            }
    chequear(peor <= 2, "colores iguales a la referencia en coma flotante (diferencia maxima " + std::to_string(peor) + ")");
    // corte por tramo
    fr.clear();
    mp4::decodificar(rutaFalsa, 0.1, [&](const unsigned char*, int, int, sc::i64 pts, sc::i64) { fr.push_back({{}, pts, 0, 0, 0}); }, cancelar, [](double) {}, err);
    chequear(fr.size() == 3, "tramo de 0.1 s: " + std::to_string(fr.size()) + " cuadros (0, 40, 80 ms)");
    // cancelar
    std::atomic<bool> ya{true}; fr.clear();
    mp4::decodificar(rutaFalsa, 0, [&](const unsigned char*, int, int, sc::i64 pts, sc::i64) { fr.push_back({{}, pts, 0, 0, 0}); }, ya, [](double) {}, err);
    chequear(fr.empty(), "cancelar antes de empezar no entrega cuadros");
}
int main() {
    // el NDK imitado no lee el archivo, pero el trabajo comprueba que exista
    const auto dir = std::filesystem::temp_directory_path() / ("shinycons_mp4_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    { std::ofstream f(dir / "falso.mp4", std::ios::binary); f << "mp4 de mentira"; }
    rutaFalsa = (dir / "falso.mp4").string();
    probar(21);
    probar(19);
    probar(0x7F420888);
    {   // como se abre el archivo: descriptor primero, ruta si el sistema lo rechaza, y el motivo real si todo falla
        std::string err; std::atomic<bool> c{false}; int n = 0;
        auto sink = [&](const unsigned char*, int, int, sc::i64, sc::i64) { n++; };
        fakeCfg().usosFd = fakeCfg().usosRuta = 0;
        bool ok = mp4::decodificar(rutaFalsa, 0, sink, c, [](double) {}, err);
        std::printf("\n"); chequear(ok && fakeCfg().usosFd >= 1 && fakeCfg().usosRuta == 0, "se abre por descriptor y no hace falta la ruta");
        fakeCfg().rechazaFd = true; fakeCfg().usosFd = fakeCfg().usosRuta = 0; n = 0;
        ok = mp4::decodificar(rutaFalsa, 0, sink, c, [](double) {}, err);
        std::printf("\n"); chequear(ok && n == 10 && fakeCfg().usosRuta >= 1, "si el sistema rechaza el descriptor, prueba con la ruta");
        fakeCfg().rechazaRuta = true;
        ok = mp4::decodificar(rutaFalsa, 0, sink, c, [](double) {}, err);
        std::printf("\n"); chequear(!ok && err.find("no reconoce") != std::string::npos && err.find("-10000") != std::string::npos && err.find(rutaFalsa) != std::string::npos,
                              "si rechaza las dos formas, el error dice el codigo y la ruta  -> " + err);
        fakeCfg().rechazaFd = fakeCfg().rechazaRuta = false;
        ok = mp4::decodificar((std::filesystem::path(rutaFalsa).parent_path() / "no_existe.mp4").string(), 0, sink, c, [](double) {}, err);
        std::printf("\n"); chequear(!ok && err.find("no se pudo abrir el archivo") != std::string::npos && err.find("No such file") != std::string::npos,
                              "archivo inexistente: dice el motivo del sistema  -> " + err);
        mp4::Dim d = mp4::sondear((std::filesystem::path(rutaFalsa).parent_path() / "no_existe.mp4").string());
        chequear(!d.err.empty() && d.err.find("no se pudo abrir el archivo") != std::string::npos, "sondear tambien da el motivo real  -> " + d.err);
    }
    fakeCfg().colorFormat = 0x7FA30C04;
    { std::string err; std::atomic<bool> c{false};
      bool ok = mp4::decodificar(rutaFalsa, 0, [](const unsigned char*, int, int, sc::i64, sc::i64) {}, c, [](double) {}, err);
      std::printf("\n"); chequear(!ok && err.find("no soportado") != std::string::npos, "formato de color desconocido: error claro  -> " + err); }
    fakeCfg().colorFormat = 21;
    {   // la cabecera dice 60 cuadros y el archivo solo trae 10: no puede dar por bueno un video a la mitad
        fakeCfg().declarados = 60;
        std::string err; std::atomic<bool> c{false}; int n = 0;
        bool ok = mp4::decodificar(rutaFalsa, 0, [&](const unsigned char*, int, int, sc::i64, sc::i64) { n++; }, c, [](double) {}, err);
        std::printf("\n"); chequear(!ok && n == 10 && err.find("cortado") != std::string::npos, "mp4 cortado (trae 10 de 60 cuadros): se rechaza  -> " + err);
        bool ok2 = mp4::decodificar(rutaFalsa, 0.1, [&](const unsigned char*, int, int, sc::i64, sc::i64) {}, c, [](double) {}, err);
        chequear(ok2, "con un tramo de prueba no se exige la duracion completa");
        fakeCfg().declarados = 0;
    }
    { auto t = std::make_shared<Trabajo>(); t->ruta = dir / "falso.mp4"; t->aj.perfil = sc::Perfil::Baja;
      std::thread(correr, t).detach(); esperar(*t);
      chequear(!t->falla && t->res.ok, "trabajo completo con un .mp4 (archivo -> decodificador -> motor -> nivel)");
      std::printf("      %ld objetos, rejilla %dx%d, %.2f s\n", t->res.objetos, t->res.p.gw, t->res.p.gh, t->res.duracionSeg); }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::printf("%s\n", mal ? "HAY FALLAS" : "todo ok");
    return mal ? 1 : 0;
}
