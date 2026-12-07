// pruebas de la logica de src/main.cpp sin Geode: archivo -> decodificador -> motor, errores claros y la insercion por tandas.
// No prueba nada de la interfaz ni del editor de Geometry Dash, eso solo se puede ver dentro del juego.
//   g++ -std=c++23 -O2 -pthread -I src -o prueba_main tests/prueba_main.cpp && ./prueba_main
#define SC_SIN_GEODE 1
#include "../src/main.cpp"
#include "gifs.hpp"

namespace fs = std::filesystem;

static int mal = 0, bien = 0;
static void chequear(bool c, const std::string& nombre, const std::string& detalle = "") {
    (c ? bien : mal)++;
    std::printf("  [%s] %s%s%s\n", c ? " ok  " : "FALLA", nombre.c_str(), detalle.empty() ? "" : "  -> ", detalle.c_str());
}
static std::string num(double v, const char* f = "%.0f") { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }

static fs::path carpeta;
static fs::path guardar(const std::string& nombre, const std::vector<unsigned char>& datos) {
    const fs::path p = carpeta / nombre;
    std::ofstream o(p, std::ios::binary | std::ios::trunc);
    o.write(reinterpret_cast<const char*>(datos.data()), std::streamsize(datos.size()));
    return p;
}

static std::shared_ptr<Trabajo> preparar(const fs::path& ruta, bool max = false) {
    auto t = std::make_shared<Trabajo>();
    t->ruta = ruta;
    t->aj.perfil = max ? sc::Perfil::Ultra : sc::Perfil::Media;
    t->aj.max = max;
    t->aj.presupuesto = 60000;
    t->checkpoint = (carpeta / "ck.sck").string();
    t->colaEnDisco = (carpeta / "cola.tmp").string();
    return t;
}
static void correrYEsperar(const std::shared_ptr<Trabajo>& t) {
    std::thread(correr, t).detach();
    while (!t->terminado) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
static std::vector<unsigned char> recortar(const std::vector<unsigned char>& b, size_t n) { return {b.begin(), b.begin() + long(n)}; }

static void t_archivos() {
    std::printf("\n== archivo -> decodificador -> motor ==\n");
    const gifw::Sintetico g{160, 90, 48};
    const std::vector<unsigned char> gif = gifw::escribir(g.gif());
    sc::i64 durUs = 0; for (int k = 0; k < g.cuadros; k++) durUs += sc::i64(g.retardoCs(k)) * 10000;
    const double durSeg = double(durUs) * 1e-6;

    {   // completo
        auto t = preparar(guardar("ok.gif", gif));
        correrYEsperar(t);
        chequear(!t->falla && t->res.ok, "GIF completo de 48 cuadros: genera el nivel", t->error);
        chequear(std::fabs(t->res.duracionSeg - durSeg) < 0.2, "el nivel dura lo mismo que el GIF", num(t->res.duracionSeg, "%.2f s") + " de " + num(durSeg, "%.2f s"));
        chequear(t->cola != nullptr && t->res.ver.errores == 0, "la cola queda para la vista previa y el nivel no tiene errores de validacion");
        chequear(Insercion::contar(t->res.nivel) == t->res.objetos + t->res.disparadores, "el texto del nivel trae tantas entradas como objetos + triggers declara el motor",
                 num(double(Insercion::contar(t->res.nivel))) + " contra " + num(double(t->res.objetos + t->res.disparadores)));
    }
    {   // cortado: ningun nivel
        for (double fr : {0.25, 0.6, 0.95}) {
            auto t = preparar(guardar("cortado.gif", recortar(gif, size_t(double(gif.size()) * fr))));
            correrYEsperar(t);
            chequear(t->falla && !t->res.ok && t->res.nivel.empty() && t->cola == nullptr && !t->error.empty(),
                     "GIF cortado al " + num(fr * 100) + "%: falla, no entrega ningun nivel y lo explica", t->error);
        }
        auto t = preparar(guardar("sinfin.gif", recortar(gif, gif.size() - 1)));
        correrYEsperar(t);
        chequear(t->falla && t->res.nivel.empty() && t->error.find("marca de fin") != std::string::npos, "GIF sin la marca de fin: falla con mensaje claro", t->error);
    }
    {   // casos raros del archivo
        auto t = preparar(guardar("vacio.gif", {}));
        correrYEsperar(t);
        chequear(t->falla && !t->error.empty(), "archivo vacio: error claro", t->error);
        auto t2 = preparar(guardar("solocabecera.gif", recortar(gif, 13)));
        correrYEsperar(t2);
        chequear(t2->falla && !t2->error.empty() && t2->res.nivel.empty(), "solo la cabecera: error claro", t2->error);
        std::vector<unsigned char> basura(500, 'x');
        auto t3 = preparar(guardar("basura.gif", basura));
        correrYEsperar(t3);
        chequear(t3->falla && !t3->error.empty(), "archivo que no es GIF: error claro", t3->error);
        auto t4 = preparar(carpeta / "no_existe.gif");
        correrYEsperar(t4);
        chequear(t4->falla && !t4->error.empty(), "archivo inexistente: error claro", t4->error);
        auto t5 = preparar(guardar("video.mp4", {0, 0, 0, 24, 'f', 't', 'y', 'p'}));
        correrYEsperar(t5);
        chequear(t5->falla && !t5->error.empty(), "video en una plataforma sin lector MP4: error claro", t5->error);
    }
    {   // el tipo sale del contenido, no de la extension
        auto t = preparar(guardar("sin_extension", gif));
        correrYEsperar(t);
        chequear(!t->falla && t->res.ok, "un GIF guardado sin extension se lee igual", t->error);
        auto t2 = preparar(guardar("gif_disfrazado.mp4", gif));
        correrYEsperar(t2);
        chequear(!t2->falla && t2->res.ok, "un GIF con extension .mp4 se lee como GIF", t2->error);
        const std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
        const std::vector<unsigned char> jpg = {0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1};
        const std::vector<unsigned char> webp = {'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'E', 'B', 'P', 'V', 'P', '8', ' '};
        for (auto& [nombre, datos] : std::vector<std::pair<std::string, std::vector<unsigned char>>>{{"foto.png", png}, {"foto.jpg", jpg}, {"foto.webp", webp}, {"png_con_nombre_de_gif.gif", png}}) {
            auto ti = preparar(guardar(nombre, datos));
            correrYEsperar(ti);
            chequear(ti->falla && ti->res.nivel.empty() && ti->error.find("imagen fija") != std::string::npos, "imagen fija (" + nombre + "): se explica que hace falta un GIF o un video", ti->error);
        }
        auto tn = preparar(carpeta / "no_existe.mp4");
        correrYEsperar(tn);
        chequear(tn->falla && tn->error.find("no se pudo abrir el archivo") != std::string::npos && tn->error.find("No such file") != std::string::npos,
                 "archivo inexistente: el error trae el motivo del sistema y la ruta", tn->error);
    }
    {   // estimar y tramo
        auto t = preparar(carpeta / "ok.gif");
        t->soloEstimar = true;
        correrYEsperar(t);
        chequear(!t->falla && t->res.ok && t->res.estimado > 0 && t->res.nivel.empty(), "estimar: da un numero y no genera nivel", num(double(t->res.estimado)));
        auto t2 = preparar(carpeta / "ok.gif");
        t2->maxSeg = 1.0;
        correrYEsperar(t2);
        chequear(t2->res.ok && t2->res.duracionSeg < 1.3, "tramo de 1 s: solo procesa ese tramo", num(t2->res.duracionSeg, "%.2f s"));
    }
    {   // cancelar, tambien en MAX
        for (bool max : {false, true}) {
            auto t = preparar(carpeta / "ok.gif", max);
            std::thread(correr, t).detach();
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            t->cancelar = true;
            while (!t->terminado) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            chequear((t->res.cancelado || t->falla || !t->res.ok) && t->res.nivel.empty(), std::string("cancelar a mitad") + (max ? " en MAX" : "") + ": no deja un nivel a medias");
        }
    }
    {   // MAX de punta a punta
        auto t = preparar(carpeta / "ok.gif", true);
        correrYEsperar(t);
        chequear(!t->falla && t->res.ok && std::fabs(t->res.duracionSeg - durSeg) < 0.2, "MAX: archivo -> nivel con la duracion completa", t->error);
    }
}

static void t_grande() {
    std::printf("\n== GIF grande por main.cpp ==\n");
    const gifw::Sintetico g{480, 270, 576};
    const std::vector<unsigned char> gif = gifw::escribir(g.gif());
    sc::i64 durUs = 0; for (int k = 0; k < g.cuadros; k++) durUs += sc::i64(g.retardoCs(k)) * 10000;
    std::printf("  archivo: %.1f MB, %d cuadros\n", double(gif.size()) / 1048576.0, g.cuadros);
    chequear(gif.size() > 25u * 1024 * 1024, "el archivo es grande", num(double(gif.size()) / 1048576.0, "%.1f MB"));
    {
        auto t = preparar(guardar("grande.gif", gif));
        sc::Cronometro reloj;
        correrYEsperar(t);
        chequear(!t->falla && t->res.ok && std::fabs(t->res.duracionSeg - double(durUs) * 1e-6) < 0.2, "GIF grande completo: nivel con los 25 s", t->error + " " + num(t->res.duracionSeg, "%.2f s") + " en " + num(reloj.seg(), "%.1f") + " s de proceso");
    }
    for (double fr : {0.5, 0.99}) {
        auto t = preparar(guardar("grande_cortado.gif", recortar(gif, size_t(double(gif.size()) * fr))));
        correrYEsperar(t);
        chequear(t->falla && t->res.nivel.empty() && !t->error.empty(), "GIF grande cortado al " + num(fr * 100) + "%: no genera nivel", t->error);
    }
}

static void t_insercion() {
    std::printf("\n== insercion por tandas (logica; el editor se simula) ==\n");
    // nivel de prueba: 7 entradas, tandas de 3
    const std::string n = "1,1,2,0;1,1,2,1;1,1,2,2;1,1,2,3;1,1,2,4;1,1,2,5;1,1,2,6;";
    {
        Insercion in; in.porTanda = 3;
        bool bienIni = in.iniciar(n, 7);
        int pasos = 0; bool bienTodo = bienIni;
        std::vector<long> tamanos;
        while (bienTodo && !in.fin && pasos < 20) { bienTodo = in.paso([&](const std::string& s) { tamanos.push_back(Insercion::contar(s)); return Insercion::contar(s); }); pasos++; }
        chequear(bienIni && bienTodo && in.fin && in.creados == 7 && in.pedidos == 7 && pasos == 3, "7 entradas en tandas de 3: tres tandas (3+3+1) y todas confirmadas", num(double(in.creados)) + " creados");
        chequear(tamanos.size() == 3 && tamanos[0] == 3 && tamanos[1] == 3 && tamanos[2] == 1, "los limites de tanda caen justo en cada ';'");
    }
    {   // el editor devuelve un objeto menos en la segunda tanda
        Insercion in; in.porTanda = 3; in.iniciar(n, 7);
        int k = 0; bool ok = true;
        while (ok && !in.fin) ok = in.paso([&](const std::string& s) { long c = Insercion::contar(s); return ++k == 2 ? c - 1 : c; });
        chequear(!ok && !in.fin && in.error.find("tanda 2") != std::string::npos && in.error.find("faltan 1") != std::string::npos, "falta un objeto en la tanda 2: se detiene y no da la insercion por terminada", in.error);
        chequear(in.creados == 5, "cuenta los objetos que si se crearon, para poder deshacerlos", num(double(in.creados)));
    }
    {   // el editor no crea nada (devuelve null)
        Insercion in; in.porTanda = 3; in.iniciar(n, 7);
        bool ok = in.paso([](const std::string&) { return 0L; });
        chequear(!ok && !in.fin && in.creados == 0, "createObjectsFromString sin resultado: fallo inmediato");
    }
    {   // de mas: aviso, no fallo
        Insercion in; in.porTanda = 3; in.iniciar(n, 7);
        bool ok = true;
        while (ok && !in.fin) ok = in.paso([](const std::string& s) { return Insercion::contar(s) + 1; });
        chequear(ok && in.fin && !in.aviso.empty(), "el editor crea objetos de mas: termina con aviso", in.aviso);
    }
    {   // el motor dice una cantidad y el texto trae otra
        Insercion in;
        chequear(!in.iniciar(n, 8) && in.error.find("no se inserta nada") != std::string::npos, "texto y cantidad declarada no coinciden: no se inserta nada", in.error);
        Insercion vacio;
        chequear(!vacio.iniciar("", 0), "nivel vacio: no se inserta nada");
    }
    {   // ultima entrada sin ';' (se cuenta y se manda)
        const std::string sin = "1,1,2,0;1,1,2,1;1,1,2,2";
        Insercion in; in.porTanda = 2;
        bool b = in.iniciar(sin, 3);
        long enviados = 0; bool ok = b;
        while (ok && !in.fin) ok = in.paso([&](const std::string& s) { enviados += Insercion::contar(s); return Insercion::contar(s); });
        chequear(b && ok && in.fin && enviados == 3 && in.creados == 3, "ultima entrada sin ';' tambien se cuenta y se inserta");
    }
    {   // con el nivel real que genero el motor, tandas de 1500 como en el editor
        auto t = preparar(carpeta / "ok.gif");
        correrYEsperar(t);
        Insercion in;
        const long declarados = t->res.objetos + t->res.disparadores;
        bool b = in.iniciar(t->res.nivel, declarados);
        long tandas = 0, mayor = 0;
        bool ok = b;
        while (ok && !in.fin) ok = in.paso([&](const std::string& s) { tandas++; mayor = std::max(mayor, Insercion::contar(s)); return Insercion::contar(s); });
        chequear(b && ok && in.fin && in.creados == declarados, "nivel real del motor: todas las tandas se confirman", num(double(declarados)) + " objetos en " + num(double(tandas)) + " tandas");
        chequear(mayor <= 1500, "ninguna tanda pasa de 1500 objetos", num(double(mayor)));
        // el mismo nivel real, pero el editor pierde un objeto en la tercera tanda
        Insercion in2; in2.iniciar(t->res.nivel, declarados);
        int k = 0; bool ok2 = true;
        while (ok2 && !in2.fin) ok2 = in2.paso([&](const std::string& s) { long c = Insercion::contar(s); return ++k == 3 ? c - 1 : c; });
        chequear(!ok2 && !in2.fin, "nivel real, el editor pierde un objeto en la tanda 3: la insercion falla", in2.error);
    }
}

int main() {
    carpeta = fs::temp_directory_path() / ("shinycons_prueba_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(carpeta);
    t_archivos();
    t_grande();
    t_insercion();
    std::error_code ec;
    fs::remove_all(carpeta, ec);
    std::printf("\nresumen: %d ok, %d fallas\n", bien, mal);
    return mal ? 1 : 0;
}
