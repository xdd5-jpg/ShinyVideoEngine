// Mide como se comporta la barra de progreso con archivos reales: que no retroceda, que no marque 100% antes de acabar
// y cuanto tiempo pasa sin que el porcentaje que se ve cambie. Uso: progreso_real archivo.gif [max] [limite]
#define SC_SIN_GEODE 1
#include "../src/main.cpp"

static std::string tiempoTxtSimple(double s) {
    if (s < 0) return "--";
    char b[32];
    const int t = int(s + 0.5);
    if (t >= 60) std::snprintf(b, sizeof b, "%dm %02ds", t / 60, t % 60); else std::snprintf(b, sizeof b, "%ds", t);
    return b;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("uso: %s archivo.gif [max] [limite]\n", argv[0]); return 2; }
    const bool max = argc > 2 && std::string(argv[2]) == "max";
    const long limite = argc > 3 ? std::atol(argv[3]) : 80000;
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "shinycons_progreso_real";
    fs::create_directories(tmp);
    auto t = std::make_shared<Trabajo>();
    t->ruta = argv[1];
    t->aj.perfil = max ? sc::Perfil::Ultra : sc::Perfil::Media;
    t->aj.max = max;
    t->aj.presupuesto = limite;
    t->checkpoint = (tmp / "ck.sck").string();
    t->colaEnDisco = (tmp / "cola.tmp").string();
    t->archivoNivel = (tmp / "nivel.scn").string();
    fs::remove(t->checkpoint);
    std::thread(correr, t).detach();
    sc::Cronometro c;
    int ultimoPct = -1;
    double tUlt = 0, silencio = 0, tSil = 0;
    double prev = 0;
    bool sube = true;
    std::string etapaSil, etapaAct;
    while (!t->terminado) {
        double f, eta; std::string e;
        { std::lock_guard<std::mutex> g(t->mx); f = t->frac; eta = t->eta; e = t->etapa; }
        if (f + 1e-12 < prev) sube = false;
        prev = f;
        const int pct = int(f * 1000);
        const double ahora = c.seg();
        if (pct != ultimoPct) {
            if (ahora - tUlt > silencio) { silencio = ahora - tUlt; tSil = tUlt; etapaSil = etapaAct; }
            ultimoPct = pct; tUlt = ahora; etapaAct = e;
            std::printf("%6.1fs  %5.1f%%  falta %-8s  %s\n", ahora, pct / 10.0, tiempoTxtSimple(eta).c_str(), e.c_str());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const double total = c.seg();
    if (total - tUlt > silencio) { silencio = total - tUlt; tSil = tUlt; etapaSil = etapaAct; }
    std::printf("\ntotal %.1f s, ok=%d, objetos=%ld, retrocede=%s\n", total, int(t->res.ok), t->res.objetos + t->res.disparadores, sube ? "no" : "SI");
    std::printf("mayor tramo sin que cambie el porcentaje: %.1f s (desde %.1f s, en: %s)\n", silencio, tSil, etapaSil.c_str());
    fs::remove_all(tmp);
    return 0;
}
