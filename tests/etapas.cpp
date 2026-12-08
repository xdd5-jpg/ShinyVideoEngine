// mide cuanto tarda cada etapa del motor con un GIF real, para repartir la barra de progreso segun el trabajo verdadero
// uso: ./etapas archivo.gif [presupuesto] [perfil 0-3 | max]
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include "engine.hpp"

using namespace sc;

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "uso: etapas archivo.gif [presupuesto] [perfil|max]\n"); return 1; }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<u8> b((std::istreambuf_iterator<char>(in)), {});
    const long B = argc > 2 ? std::atol(argv[2]) : 80000;
    const std::string pf = argc > 3 ? argv[3] : "2";
    Ajustes aj; aj.presupuesto = B;
    if (pf == "max") aj.max = true; else aj.perfil = Perfil(std::atoi(pf.c_str()));
    int sw = b[6] | (b[7] << 8), sh = b[8] | (b[9] << 8);
    Param p = paramDe(aj, sw, sh);
    Cola cola; cola.abrirMemoria(p.gw, p.gh);
    Entrada en(cola, p.gw, p.gh, int(p.fpsTope));
    std::string err;
    Cronometro rl;
    decodificarGif(b.data(), b.size(), [&](const u8* px, int w, int h, i64 t, i64 d) { en.rgba(px, w, h, t, d); }, err);
    const double dec = rl.seg();
    InfoFuente inf = en.cerrar();
    Opciones op; op.lim.maxObjetos = B;
    Motor m(cola, inf, aj, op);
    Resultado r = m.correr();
    double tot = 0;
    for (auto& kv : r.bench.etapas) tot += kv.second;
    std::printf("%s %s: %.1f MB, %d cuadros usados, ok=%d objetos=%ld\n", argv[1], pf.c_str(), double(b.size()) / 1048576.0, r.cuadrosUsados, int(r.ok), r.objetos + r.disparadores);
    std::printf("  decodificar %.2f s\n", dec);
    for (auto& kv : r.bench.etapas) std::printf("  %-13s %7.2f s  %5.1f%%\n", kv.first.c_str(), kv.second, 100 * kv.second / (tot > 0 ? tot : 1));
    std::printf("  total motor %.2f s (sin contar lo que no tiene etapa: %.2f s)\n", r.bench.totalSeg, r.bench.totalSeg - tot);
    return 0;
}
