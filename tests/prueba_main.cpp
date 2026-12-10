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


static bool contiene(const std::string& s, const std::string& q) { return s.find(q) != std::string::npos; }

// espera a que el hilo termine, con tope; devuelve los segundos que tardo (o -1 si se paso del tope)
static double esperarFin(const std::shared_ptr<Trabajo>& t, double tope) {
    sc::Cronometro c;
    while (!t->terminado) {
        if (c.seg() > tope) return -1;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return c.seg();
}

static void t_progreso() {
    std::printf("\n== barra de progreso unica, registro y guardado del nivel ==\n");
    diario::iniciar((carpeta / "registro.log").string());
    const gifw::Sintetico g{160, 90, 48};
    const fs::path ruta = guardar("prog.gif", gifw::escribir(g.gif()));
    {
        auto t = preparar(ruta);
        t->archivoActivo = (carpeta / "activo.tmp").string();
        t->archivoNivel = (carpeta / "ultimo.scn").string();
        t->archivoMarca = (carpeta / "marca.tmp").string();
        { std::ofstream(t->archivoMarca) << "SIN1\nesperados=5\nbase=0\nhechos=1\n"; }   // una insercion vieja de otro nivel
        std::thread(correr, t).detach();
        std::vector<std::pair<double, std::string>> m;
        std::vector<double> instantes;
        bool vioActivo = false;
        sc::Cronometro c;
        while (!t->terminado) {
            {
                std::lock_guard<std::mutex> lk(t->mx);
                m.push_back({t->frac, t->etapa});
                instantes.push_back(c.seg());
            }
            vioActivo = vioActivo || fs::exists(t->archivoActivo);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const double total = c.seg();
        bool sube = true, menorQue1 = true;
        double ultimoCambio = 0, silencio = 0, prev = -1;
        std::set<std::string> etiquetas;
        for (size_t i = 0; i < m.size(); i++) {
            if (i && m[i].first + 1e-12 < m[i - 1].first) sube = false;
            if (m[i].first >= 1.0) menorQue1 = false;
            if (m[i].first != prev) { silencio = std::max(silencio, instantes[i] - ultimoCambio); ultimoCambio = instantes[i]; prev = m[i].first; }
            etiquetas.insert(m[i].second.substr(0, m[i].second.find('(')));
        }
        silencio = std::max(silencio, total - ultimoCambio);
        bool todasConEtapa = true;
        for (auto& e : etiquetas) if (!contiene(e, "Etapa ") && !contiene(e, "Guardando") && !contiene(e, "Preparando")) todasConEtapa = false;
        chequear(!t->falla && t->res.ok, "el trabajo con barra termina bien", t->error);
        chequear(sube, "la barra nunca retrocede", num(double(m.size())) + " muestras");
        chequear(menorQue1, "mientras corre nunca marca 100%");
        chequear(!m.empty() && m.front().first < 0.1 && m.back().first > 0.5, "va de casi 0 hasta mas de la mitad dentro de lo que se alcanza a ver",
                 num(m.front().first * 100) + "% .. " + num(m.back().first * 100) + "%");
        chequear(etiquetas.size() >= 6, "muestra varias etapas con su nombre", num(double(etiquetas.size())) + " distintas");
        chequear(todasConEtapa, "cada etiqueta dice 'Etapa x de y'");
        {
            bool de8 = false;
            for (auto& e : etiquetas) if (contiene(e, " de 8")) de8 = true;
            chequear(de8, "el total de etapas incluye la lectura del archivo (x de 8)");
        }
        chequear(silencio < 0.35 * total + 0.25, "no se queda mudo: el mayor tramo sin cambiar la barra es corto", num(silencio, "%.2f s") + " de " + num(total, "%.2f s"));
        chequear(vioActivo && !fs::exists(t->archivoActivo), "la marca de trabajo en curso existe mientras corre y desaparece al terminar");
        chequear(!fs::exists(t->archivoMarca), "un nivel nuevo borra la marca de una insercion vieja");
        NivelGuardado ng; std::string err;
        const bool leido = cargarNivel(t->archivoNivel, ng, err);
        chequear(leido && ng.nivel == t->res.nivel && ng.objetos == t->res.objetos && ng.disparadores == t->res.disparadores, "el nivel se guarda en el disco y se lee igual", err);
        chequear(contiene(ng.origen, "prog.gif") && std::fabs(ng.duracion - t->res.duracionSeg) < 0.01, "el archivo guardado recuerda de donde salio y cuanto dura");
        // cortado: no se acepta
        std::ifstream in(t->archivoNivel, std::ios::binary);
        std::string todo((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        { std::ofstream o(carpeta / "cortado.scn", std::ios::binary); o.write(todo.data(), std::streamsize(todo.size() * 6 / 10)); }
        NivelGuardado c2;
        chequear(!cargarNivel(carpeta / "cortado.scn", c2, err) && contiene(err, "incompleto"), "un nivel guardado cortado se rechaza", err);
        { std::ofstream o(carpeta / "otro.scn", std::ios::binary); o << "XXXX\n\n1,1,2,3;"; }
        chequear(!cargarNivel(carpeta / "otro.scn", c2, err), "un archivo que no es de ShinyCons se rechaza", err);
        chequear(!cargarNivel(carpeta / "no_existe.scn", c2, err), "sin archivo guardado no inventa nada", err);
        std::string e2;
        chequear(guardarNivel(carpeta / "sub" / "x.scn", 1, 0, 1.0, "a", "1,1,2,3;", e2) == false && !e2.empty(), "si no se puede escribir, lo dice", e2);
        // el registro
        std::ifstream lg(carpeta / "registro.log");
        std::string log((std::istreambuf_iterator<char>(lg)), std::istreambuf_iterator<char>());
        chequear(contiene(log, "generar:") && contiene(log, "lectura lista") && contiene(log, "motor: ok=1") && contiene(log, "nivel guardado") && contiene(log, "ram "),
                 "el registro en disco deja lo que paso, con la memoria", num(double(log.size())) + " bytes");
    }
}

static void t_cancelar() {
    std::printf("\n== cancelar de verdad ==\n");
    {   // durante la lectura de un GIF grande
        const fs::path ruta = guardar("grande_c.gif", gifw::escribir(gifw::variado(256, 192, 500, 3)));
        auto t = preparar(ruta);
        std::thread(correr, t).detach();
        sc::Cronometro c;
        bool leyendo = false;
        while (!t->terminado && c.seg() < 5) {
            { std::lock_guard<std::mutex> lk(t->mx); leyendo = contiene(t->etapa, "Decodificando") && t->frac > 0; }
            if (leyendo) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        t->cancelar = true;
        const double lat = esperarFin(t, 5);
        chequear(leyendo && lat >= 0 && lat < 2.0, "cancelar durante la lectura del GIF: se detiene enseguida", num(lat, "%.2f s"));
        chequear(!t->falla && t->res.cancelado && !t->res.ok && t->cola == nullptr, "queda como cancelado, sin error y sin nivel");
    }
    for (bool max : {false, true}) {   // durante el motor
        auto t = preparar(carpeta / "prog.gif", max);
        std::thread(correr, t).detach();
        sc::Cronometro c;
        while (!t->terminado && c.seg() < 20) {
            double f; { std::lock_guard<std::mutex> lk(t->mx); f = t->frac; }
            if (f > 0.25) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const bool aun = !t->terminado;
        t->cancelar = true;
        const double lat = esperarFin(t, 15);
        chequear(aun && lat >= 0 && lat < 4.0, std::string("cancelar con el motor al ~25%") + (max ? " en MAX" : "") + ": se detiene", num(lat, "%.2f s"));
        chequear(!t->falla && t->res.cancelado && !t->res.ok && t->res.nivel.empty(), "no deja un nivel a medias ni marca error");
    }
    {   // cancelar y empezar otro: lo anterior no estorba
        auto t = preparar(carpeta / "prog.gif");
        std::thread(correr, t).detach();
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        t->cancelar = true;
        esperarFin(t, 15);
        auto u = preparar(carpeta / "prog.gif");
        correrYEsperar(u);
        chequear(u->res.ok && !u->res.cancelado, "tras cancelar, un trabajo nuevo con los mismos ajustes sale bien", u->error);
    }
}

static void t_ajustes_fijos() {
    std::printf("\n== ajustes fijados a mano: no se baja la calidad sin preguntar ==\n");
    const fs::path ruta = carpeta / "prog.gif";
    long necesarios = 0;
    int gw = 0;
    {
        auto t = preparar(ruta);
        t->aj.ladoLargo = 96; t->aj.colores = 64; t->aj.fijarManual = true; t->aj.presupuesto = 2000;
        correrYEsperar(t);
        necesarios = t->res.necesarios;
        chequear(!t->falla && !t->res.ok && necesarios > 2000, "no cabe con lo fijado: no hay nivel y dice cuantos objetos hacen falta", num(double(necesarios)) + " necesarios, limite 2000");
        chequear(contiene(t->res.error, "faltan") && contiene(t->res.error, "No se redujo nada"), "el mensaje explica cuantos faltan y que no se toco nada", t->res.error);
        chequear(t->res.nivel.empty() && t->cola != nullptr, "no se genera nada y se conserva lo ya leido para reintentar");
        const std::string q = textoMasObjetos(t->res, 2000);
        const std::string tit = tituloMasObjetos(t->res, 2000);
        chequear(contiene(tit, num(double(necesarios - 2000)) + " objetos mas") && contiene(q, num(double(necesarios))) && contiene(q, "Si = usar los objetos extra"), "el titulo dice cuantos objetos faltan y el cuerpo el total y que hace Si", tit + " | " + q);
        // reintento con el limite subido, reutilizando la cola
        auto t2 = preparar(ruta);
        t2->aj = t->aj;
        t2->aj.presupuesto = ((necesarios + 999) / 1000) * 1000;
        t2->colaPrevia = std::move(t->cola);
        t2->infPrevia = t->inf;
        t2->previaEnDisco = t->colaEnDiscoUsada;
        correrYEsperar(t2);
        gw = t2->res.p.gw;
        chequear(t2->res.ok && t2->res.objetos + t2->res.disparadores <= t2->aj.presupuesto, "con el limite que se pidio entra y no lo pasa", num(double(t2->res.objetos + t2->res.disparadores)) + " de " + num(double(t2->aj.presupuesto)));
        chequear(t2->decodSeg == 0 && gw == 96, "el reintento no vuelve a leer el archivo y respeta la resolucion fijada (96)", "rejilla " + num(gw));
    }
    {   // sin fijar nada el motor si adapta, como antes
        auto t = preparar(ruta);
        t->aj.presupuesto = 2000;
        correrYEsperar(t);
        chequear(!t->falla && (t->res.ok || t->res.necesarios == 0), "sin ajustes fijados el motor sigue adaptando por su cuenta", t->res.ok ? "entro" : t->res.error);
    }
    {   // sin ajustes fijados y sin que quepa: tambien se pregunta, y con "si" se mantiene la calidad del perfil sin recortes
        auto t = preparar(ruta);
        t->aj.perfil = sc::Perfil::Ultra; t->aj.presupuesto = 500;
        correrYEsperar(t);
        const long nec = t->res.necesarios;
        chequear(!t->falla && !t->res.ok && nec > 500 && contiene(t->res.error, "faltan"), "modo automatico que no cabe: dice cuantos objetos hacen falta en vez de solo fallar", num(double(nec)) + " necesarios, " + t->res.error);
        auto u = preparar(ruta);
        u->aj.perfil = sc::Perfil::Ultra; u->aj.presupuesto = ((nec + 999) / 1000) * 1000;
        u->colaPrevia = std::move(t->cola); u->infPrevia = t->inf; u->previaEnDisco = t->colaEnDiscoUsada;
        correrYEsperar(u);
        bool recorto = false;
        for (auto& d : u->res.decisiones) if (contiene(d.texto, "se baja")) recorto = true;
        chequear(u->res.ok && !recorto, "con ese limite entra sin recortar nada de lo que pidio el perfil", num(double(u->res.objetos + u->res.disparadores)) + " de " + num(double(u->aj.presupuesto)));
    }
    {   // no hay tope: un limite enorme se acepta tal cual
        auto t = preparar(ruta);
        t->aj.ladoLargo = 96; t->aj.fijarManual = true; t->aj.presupuesto = 5000000;
        correrYEsperar(t);
        chequear(t->res.ok && t->res.p.gw == 96, "un limite de 5 millones de objetos no se recorta ni se rechaza", t->res.error);
    }
    {   // MAX con ajustes fijados
        auto t = preparar(ruta, true);
        t->aj.ladoLargo = 96; t->aj.fijarManual = true; t->aj.presupuesto = 2000;
        correrYEsperar(t);
        chequear(!t->falla && !t->res.ok && t->res.necesarios > 2000, "MAX con resolucion fijada y limite corto: no la baja, pide mas objetos", num(double(t->res.necesarios)));
        auto u = preparar(ruta, true);
        u->aj.ladoLargo = 96; u->aj.fijarManual = true; u->aj.presupuesto = 400000;
        correrYEsperar(u);
        chequear(u->res.ok && u->res.p.gw == 96, "MAX con la misma resolucion y limite amplio: la respeta", "rejilla " + num(u->res.p.gw));
    }
}

static void t_insercion_adaptativa() {
    std::printf("\n== insercion adaptativa, continuar y marcas ==\n");
    {   // modelo de editor: 2 ms fijos + 0.02 ms por objeto. Objetivo 14 ms -> unos 600 objetos
        Insercion in;
        for (int i = 0; i < 40; i++) in.ajustar(2.0 + 0.02 * in.porTanda);
        chequear(in.porTanda > 450 && in.porTanda < 800, "editor rapido: la tanda se estabiliza cerca de lo que cabe en el tiempo objetivo", num(in.porTanda));
        const int a = in.porTanda;
        in.ajustar(2.0 + 0.02 * in.porTanda);
        chequear(std::abs(in.porTanda - a) <= a / 10 + 2, "una vez estable no oscila", num(in.porTanda));
    }
    {   // editor lento: baja hasta el minimo y se queda ahi
        Insercion in;
        for (int i = 0; i < 40; i++) in.ajustar(0.5 * in.porTanda);
        chequear(in.porTanda == in.minTanda, "editor muy lento: la tanda baja hasta el minimo", num(in.porTanda));
    }
    {   // editor muy rapido: sube pero con tope
        Insercion in;
        for (int i = 0; i < 60; i++) in.ajustar(1.0);
        chequear(in.porTanda == in.maxTanda, "editor muy rapido: sube hasta el tope", num(in.porTanda));
        const int antes = in.porTanda; in.ajustar(0); in.ajustar(-3);
        chequear(in.porTanda == antes, "un tiempo invalido no cambia la tanda");
    }
    {   // los saltos no son bruscos
        Insercion in; const int a = in.porTanda;
        in.ajustar(1000.0);
        chequear(in.porTanda >= a / 2 - 1, "una tanda lenta aislada no hunde el tamano de golpe", num(in.porTanda));
    }
    {   // continuar desde donde se corto
        std::string n;
        for (int i = 0; i < 20; i++) n += "1,1,2," + std::to_string(i) + ";";
        Insercion in; in.porTanda = 6;
        chequear(in.iniciar(n, 20, 7), "se puede continuar desde el objeto 7 de 20", in.error);
        std::string primera; long total = 0; bool ok = true; int k = 0;
        while (ok && !in.fin) ok = in.paso([&](const std::string& s) { if (!k++) primera = s; total += Insercion::contar(s); return Insercion::contar(s); });
        chequear(ok && in.fin && total == 13 && in.hechos() == 20 && primera.rfind("1,1,2,7;", 0) == 0, "manda solo los 13 que faltan, empezando justo en el 7", primera.substr(0, 12));
        Insercion malo;
        chequear(!malo.iniciar(n, 20, 20) && !malo.iniciar(n, 20, -1) && !malo.iniciar(n, 20, 99), "continuar desde un punto imposible se rechaza");
        Insercion cero; chequear(cero.iniciar(n, 20, 0) && cero.previos == 0, "desde 0 es la insercion completa de siempre");
    }
    {   // memoria
        Insercion in;
        const MedidorMemoria vacio;
        chequear(vacio.revisar(100 * 1024, in.reservaKb(), 0, 0) == Freno::pocaLibre && vacio.revisar(2000 * 1024, in.reservaKb(), 0, 0) == Freno::no &&
                     vacio.revisar(0, in.reservaKb(), 0, 0) == Freno::no,
                 "poca memoria libre se detecta; sin dato no se frena");
        chequear(in.reservaKb() == 300 * 1024, "con poco texto la reserva es la minima");
        std::string largo(200u << 20, 'x');   // 200 MB de texto de nivel
        in.nivel = &largo; in.pos = largo.size();
        chequear(in.reservaKb() == 5L * 200 * 1024, "con un nivel enorme la reserva para guardar crece con el texto", num(double(in.reservaKb() / 1024)) + " MB");
    }
    {   // marca de insercion
        const std::string r = (carpeta / "insercion.pendiente").string();
        MarcaInsercion m; m.esperados = 1234; m.base = 56; m.hechos = 700;
        escribirMarca(r, m);
        MarcaInsercion l;
        chequear(leerMarca(r, l) && l.esperados == 1234 && l.base == 56 && l.hechos == 700 && l.ramKb == 0, "la marca de insercion se escribe y se lee");
        m.ramKb = 3100000;
        escribirMarca(r, m);
        MarcaInsercion l2;
        chequear(leerMarca(r, l2) && l2.ramKb == 3100000 && l2.hechos == 700, "la marca lleva la memoria que tenia el juego al anotar");
        { std::ofstream o(r, std::ios::trunc); o << "SIN1\nesperados=10\nbase=0\nhechos=4\n"; }   // marca de una version anterior
        MarcaInsercion l3;
        chequear(leerMarca(r, l3) && l3.hechos == 4 && l3.ramKb == 0, "una marca de la version anterior (sin memoria) se sigue leyendo");
        { std::ofstream o(r, std::ios::trunc); o << "basura\n"; }
        MarcaInsercion x;
        chequear(!leerMarca(r, x), "una marca que no es de ShinyCons se ignora");
        borrarMarca(r);
        chequear(!fs::exists(r) && !leerMarca(r, x), "la marca se borra");
    }
    {   // las preguntas tienen que caber en la pantalla de un telefono: textos cortos aunque haya advertencia extrema
        sc::Resultado r; r.necesarios = 3000000;
        const std::string a = textoMasObjetos(r, 80000), b = textoMasObjetos(r, 80000, false), c = textoInsertar(1851974, 20000, 1.0);
        chequear(a.size() < 420 && b.size() < 470 && c.size() < 520, "los textos de las preguntas son cortos incluso con la advertencia extrema", num(double(a.size())) + ", " + num(double(b.size())) + ", " + num(double(c.size())) + " caracteres");
        chequear(contiene(c, "1851974 objetos") && contiene(c, "Continuar") && contiene(c, "ADVERTENCIA") && contiene(c, "1871974"), "la pregunta de insertar dice cuantos son, que pasa si se cierra y el total del nivel");
        chequear(!contiene(textoInsertar(5000, 100, 0), "Se guarda solo") && !contiene(textoInsertar(5000, 100, 1.0), "ADVERTENCIA"), "sin guardado automatico no lo promete y con pocos objetos no avisa");
    }
    {   // aviso de objetos de mas
        sc::Resultado r; r.necesarios = 200000;
        const std::string q = textoMasObjetos(r, 80000);
        chequear(contiene(tituloMasObjetos(r, 80000), "120000 objetos mas") && contiene(q, "Ojo") && !contiene(q, "ADVERTENCIA"), "con muchos objetos la pregunta avisa del riesgo en el telefono");
        chequear(contiene(q, "Si = usar los objetos extra") && contiene(q, "No = no generar nada"), "explica que pasa con si y con no");
        r.necesarios = 500000;
        chequear(contiene(textoMasObjetos(r, 80000), "ADVERTENCIA") && contiene(textoMasObjetos(r, 80000), "muchisimos"), "con medio millon la advertencia es fuerte");
        r.necesarios = 3000000;
        const std::string e = textoMasObjetos(r, 80000, false);
        chequear(contiene(e, "extrema") && contiene(tituloMasObjetos(r, 80000), "2920000 objetos mas") && contiene(e, "bajar la calidad mas de lo que permite el perfil"), "sin tope: 3 millones se pregunta igual, con la advertencia extrema y sin decir que se fijo nada");
        chequear(advertenciaObjetos(80000).empty() && advertenciaObjetos(150000).empty() && !advertenciaObjetos(150001).empty(), "la advertencia empieza pasados los 150000 objetos");
        r.necesarios = 200000;
        r.necesarios = 90000;
        chequear(!contiene(textoMasObjetos(r, 80000), "Ojo"), "con pocos no mete miedo");
    }
}

// Las aceleraciones del motor no pueden cambiar ni un valor: cada una se compara con el recorrido completo de antes
static std::vector<sc::Lab> puntosPrueba(sc::Rng& g, int n, int grupos, float dispersion) {
    std::vector<sc::Lab> centros, out;
    for (int j = 0; j < grupos; j++) centros.push_back({float(g.unit()), float(g.unit() - 0.5) * 0.5f, float(g.unit() - 0.5) * 0.5f});
    for (int i = 0; i < n; i++) {
        const sc::Lab& m = centros[size_t(g.unit() * grupos) % size_t(grupos)];
        out.push_back({m.L + float(g.unit() - 0.5) * dispersion, m.a + float(g.unit() - 0.5) * dispersion, m.b + float(g.unit() - 0.5) * dispersion});
    }
    return out;
}

// k-means tal como era antes de las cotas: cada punto contra todos los centros en cada vuelta
static sc::Paleta paletaCompleta(const std::vector<sc::Lab>& ptsIn, const std::vector<float>& wIn, int k, sc::u64 semilla) {
    using namespace sc;
    std::vector<Lab> pts; std::vector<float> w;
    const size_t paso = std::max<size_t>(1, ptsIn.size() / 40000);
    for (size_t i = 0; i < ptsIn.size(); i += paso) { pts.push_back(ptsIn[i]); w.push_back(wIn[i]); }
    const int n = int(pts.size());
    k = std::max(1, std::min(k, n));
    Rng rng(semilla);
    std::vector<Lab> c;
    std::vector<float> dmin(size_t(n), 1e9f);
    {
        double tot = 0; for (float x : w) tot += x;
        double r = rng.unit() * tot, acc = 0; int p = 0;
        for (int i = 0; i < n; i++) { acc += w[size_t(i)]; if (acc >= r) { p = i; break; } }
        c.push_back(pts[size_t(p)]);
    }
    while (int(c.size()) < k) {
        double tot = 0;
        for (int i = 0; i < n; i++) {
            dmin[size_t(i)] = std::min(dmin[size_t(i)], dist2(pts[size_t(i)], c.back()));
            tot += double(dmin[size_t(i)]) * w[size_t(i)];
        }
        if (tot <= 1e-12) break;
        double r = rng.unit() * tot, acc = 0; int p = n - 1;
        for (int i = 0; i < n; i++) { acc += double(dmin[size_t(i)]) * w[size_t(i)]; if (acc >= r) { p = i; break; } }
        c.push_back(pts[size_t(p)]);
    }
    k = int(c.size());
    for (int it = 0; it < 14; it++) {
        std::vector<double> sL(size_t(k), 0), sa(size_t(k), 0), sb(size_t(k), 0), sw(size_t(k), 0);
        for (int i = 0; i < n; i++) {
            int m = 0; float md = 1e9f;
            for (int j = 0; j < k; j++) { float d = dist2(pts[size_t(i)], c[size_t(j)]); if (d < md) { md = d; m = j; } }
            const Lab& q = pts[size_t(i)]; const double wi = w[size_t(i)];
            sL[size_t(m)] += double(q.L) * wi; sa[size_t(m)] += double(q.a) * wi; sb[size_t(m)] += double(q.b) * wi; sw[size_t(m)] += wi;
        }
        float mov = 0;
        for (int j = 0; j < k; j++) {
            if (sw[size_t(j)] <= 0) continue;
            Lab nuevo{float(sL[size_t(j)] / sw[size_t(j)]), float(sa[size_t(j)] / sw[size_t(j)]), float(sb[size_t(j)] / sw[size_t(j)])};
            mov = std::max(mov, dist2(nuevo, c[size_t(j)]));
            c[size_t(j)] = nuevo;
        }
        if (mov < 1e-8f) break;
    }
    Paleta out;
    for (int j = 0; j < k; j++) {
        Rgb q = deLab(c[size_t(j)]);
        bool dup = false;
        for (auto& e : out.rgb) if (e == q) { dup = true; break; }
        if (dup) continue;
        out.rgb.push_back(q);
        out.lab.push_back(aLab(q[0], q[1], q[2]));
    }
    return out;
}

static void t_aceleraciones_exactas() {
    std::printf("\n== aceleraciones: misma salida que el recorrido completo ==\n");
    sc::Rng g(2024);

    int distintas = 0, casos = 0;
    for (int n : {3, 400, 30000, 90000})
        for (int k : {1, 4, 24, 96, 192})
            for (int forma = 0; forma < 3; forma++) {
                std::vector<sc::Lab> pts = puntosPrueba(g, n, forma == 2 ? 3 : 40, forma == 1 ? 0.0005f : 0.04f);
                std::vector<float> w;
                for (size_t i = 0; i < pts.size(); i++) w.push_back(float(0.2 + g.unit()));
                const sc::Paleta a = paletaCompleta(pts, w, k, 7), b = sc::armarPaleta(pts, w, k, 7);
                casos++;
                if (a.rgb != b.rgb) distintas++;
            }
    chequear(distintas == 0, "paleta con cotas = paleta recorriendo todos los centros", num(casos) + " casos, " + num(distintas) + " distintos");

    // vecino mas cercano: colores repetidos en la paleta para que haya empates de verdad
    long busquedas = 0, malas = 0;
    for (int ronda = 0; ronda < 60; ronda++) {
        sc::Paleta p;
        const int k = 1 + int(g.unit() * (ronda % 3 == 0 ? 6 : 192));
        for (int j = 0; j < k; j++) {
            sc::Rgb q{sc::u8(g.unit() * 256), sc::u8(g.unit() * 256), sc::u8(g.unit() * 256)};
            if (ronda % 4 == 0 && j > 0 && g.unit() < 0.3) q = p.rgb[size_t(g.unit() * j)];
            p.rgb.push_back(q);
            p.lab.push_back(sc::aLab(q[0], q[1], q[2]));
        }
        const sc::BuscaCercano bc(p);
        for (int i = 0; i < 3000; i++) {
            const sc::Lab c = i % 3 == 0 ? p.lab[size_t(g.unit() * k)] : sc::aLab(sc::u8(g.unit() * 256), sc::u8(g.unit() * 256), sc::u8(g.unit() * 256));
            float d1, d2;
            const int m1 = p.masCercano(c, &d1), m2 = bc.buscar(c, &d2);
            busquedas++;
            if (m1 != m2 || d1 != d2) malas++;
        }
    }
    chequear(malas == 0, "vecino mas cercano ordenado por L = recorrido completo", num(double(busquedas)) + " busquedas, " + num(double(malas)) + " distintas");

    long colores = 0, malos = 0;
    sc::MemoLab memo;
    for (int i = 0; i < 200000; i++) {
        const sc::u8 r = sc::u8(g.unit() * (i % 2 ? 256 : 6)), gg = sc::u8(g.unit() * 256), b = sc::u8(g.unit() * 256);
        const sc::Lab m = memo.de(r, gg, b), d = sc::aLab(r, gg, b);
        colores++;
        if (m.L != d.L || m.a != d.a || m.b != d.b) malos++;
    }
    chequear(malos == 0, "conversion a Oklab con memoria = aLab", num(double(colores)) + " colores, " + num(double(malos)) + " distintos");
}

// Editor de mentira para probar "se cierra el juego, vuelvo a entrar y pulso Continuar": lo que hay en memoria se pierde al
// cerrarse y solo queda lo que se guardo en el disco
struct EditorCaido {
    long base = 500;                    // objetos que ya tenia el nivel
    std::vector<std::string> memoria;   // lo insertado, en el editor abierto
    std::vector<std::string> disco;     // lo insertado que alcanzo a guardarse
    long contar() const { return base + long(memoria.size()); }
    long crea(const std::string& texto) {
        long c = 0;
        size_t f = 0;
        while (f < texto.size()) {
            const size_t e = texto.find(';', f);
            if (e == std::string::npos) break;
            memoria.push_back(texto.substr(f, e - f));
            c++;
            f = e + 1;
        }
        return c;
    }
    void guardar() { disco = memoria; }
    void cerrarse() { memoria = disco; }
};

static void t_continuar_tras_cierre() {
    std::printf("\n== guardado cada segundo y continuar tras un cierre del juego ==\n");
    {   // el intervalo respeta lo pedido y sube si guardar tarda
        RitmoGuardado r;
        r.cadaSeg = 1.0; r.ultimoSeg = 0.1;
        chequear(!r.toca(0.99) && r.toca(1.0), "guardado cada 1 s cuando guardar es rapido", num(r.intervalo(), "%.2f"));
        r.ultimoSeg = 3.0;
        chequear(!r.toca(5.9) && r.toca(6.0), "si guardar tarda 3 s el intervalo sube a 6 s (guardar no pasa de un tercio del tiempo)", num(r.intervalo(), "%.1f"));
        r.cadaSeg = 0;
        chequear(!r.toca(1000), "con 0 no se guarda solo");
    }
    {   // donde seguir segun lo que dice la marca y lo que trae el nivel
        MarcaInsercion m; m.esperados = 1000; m.base = 500; m.hechos = 300;
        Reanudacion r = posicionReanudacion(true, m, 800, 1000);
        chequear(r.continuar && r.desde == 300 && r.aviso.empty(), "marca y nivel coinciden: se sigue desde 300", std::to_string(r.desde));
        r = posicionReanudacion(true, m, 950, 1000);
        chequear(r.continuar && r.desde == 450 && !r.aviso.empty(), "el nivel tiene mas que la marca (el juego se cerro entre guardar y anotar): manda el nivel", std::to_string(r.desde));
        r = posicionReanudacion(true, m, 500, 1000);
        chequear(!r.continuar && !r.completo && !r.aviso.empty(), "el nivel no conserva nada: empezar de cero");
        r = posicionReanudacion(true, m, 1500, 1000);
        chequear(r.completo && !r.continuar, "el nivel ya trae todo: no se inserta de nuevo");
        r = posicionReanudacion(false, m, 800, 1000);
        chequear(!r.continuar && !r.completo, "sin marca no se reanuda");
        MarcaInsercion otra = m; otra.esperados = 999;
        r = posicionReanudacion(true, otra, 800, 1000);
        chequear(!r.continuar && !r.completo, "la marca es de otro nivel (otro total): no se reanuda");
        r = posicionReanudacion(true, m, -1, 1000);
        chequear(!r.continuar, "si no se pudo contar el editor no se reanuda");
    }

    // el ciclo completo: entrar, Continuar, cierre, entrar, Continuar... hasta que se complete, con cierres en cualquier punto
    // (tambien justo despues de guardar y antes de anotar la marca, y justo antes de borrarla al terminar)
    const std::string ruta = (carpeta / "marca_ciclo.pendiente").string();
    int simulaciones = 0, malas = 0, totalCierres = 0, sinTerminar = 0;
    std::string primeraMala;
    for (int semilla = 1; semilla <= 400; semilla++) {
        sc::Rng g(1000 + semilla);
        const long total = 800 + long(g.unit() * 6000);
        std::string nivel;
        for (long i = 0; i < total; i++) nivel += "obj" + std::to_string(i) + ";";
        const double pCierre = 0.03 + g.unit() * 0.30;       // probabilidad de cierre por tanda
        const int cadaTandas = 1 + int(g.unit() * 4);        // cada cuantas tandas toca guardar (el "cada segundo")
        borrarMarca(ruta);
        EditorCaido ed;
        ed.base = 100 + long(g.unit() * 5000);
        bool completo = false;
        int cierres = 0;
        for (int sesion = 0; sesion < 500 && !completo; sesion++) {
            // entrar y pulsar Continuar (o Insertar si no hay nada que continuar)
            MarcaInsercion mar;
            const bool hayMarca = leerMarca(ruta, mar);
            const Reanudacion r = posicionReanudacion(hayMarca, mar, ed.contar(), total);
            if (r.completo) { borrarMarca(ruta); completo = true; break; }
            const long desde = r.continuar ? r.desde : 0;
            Insercion in;
            in.porTanda = 20 + int(g.unit() * 200);
            if (!in.iniciar(nivel, total, desde)) { primeraMala = "iniciar fallo: " + in.error; break; }
            MarcaInsercion m0; m0.esperados = total; m0.base = ed.contar() - desde; m0.hechos = desde;
            escribirMarca(ruta, m0);
            int desdeGuardar = 0;
            bool cerro = false;
            while (!in.fin) {
                if (!in.paso([&](const std::string& t) { return ed.crea(t); })) { primeraMala = "paso fallo: " + in.error; cerro = true; break; }
                if (g.unit() < pCierre && !in.fin) { ed.cerrarse(); cerro = true; cierres++; break; }
                if (++desdeGuardar >= cadaTandas || in.fin) {
                    desdeGuardar = 0;
                    ed.guardar();
                    if (g.unit() < 0.15 && !in.fin) { ed.cerrarse(); cerro = true; cierres++; break; }   // cierre entre guardar y anotar
                    MarcaInsercion m; m.esperados = total; m.base = m0.base; m.hechos = in.hechos();
                    escribirMarca(ruta, m);
                }
            }
            if (cerro) continue;
            if (g.unit() < 0.1) { ed.cerrarse(); cierres++; continue; }          // cierre al terminar, antes de borrar la marca
            borrarMarca(ruta);
            completo = true;
        }
        simulaciones++;
        totalCierres += cierres;
        // al final el editor tiene exactamente los objetos del nivel, cada uno una vez y en orden
        bool igual = completo && long(ed.memoria.size()) == total;
        if (igual)
            for (long i = 0; i < total && igual; i++) igual = ed.memoria[size_t(i)] == "obj" + std::to_string(i);
        if (!completo) sinTerminar++;
        if (!igual) { malas++; if (primeraMala.empty()) primeraMala = "semilla " + std::to_string(semilla) + ": " + std::to_string(ed.memoria.size()) + " de " + std::to_string(total); }
    }
    chequear(malas == 0, "tras cierres en cualquier punto el nivel termina con todos los objetos, sin faltar ni repetir",
             std::to_string(simulaciones) + " simulaciones, " + std::to_string(totalCierres) + " cierres, " + std::to_string(malas) + " mal" + (primeraMala.empty() ? "" : " (" + primeraMala + ")"));
    chequear(sinTerminar == 0, "todas las simulaciones llegan a completarse", std::to_string(sinTerminar) + " sin completar");
    borrarMarca(ruta);
}

// ---------------------------------------------------------------- memoria
// un telefono imaginario: la huella crece lineal con cada objeto, la libre baja lo mismo, y si la libre llega a 0 el sistema cierra el juego
struct TelefonoMemoria {
    double huellaKb, libreKb, kbObjeto;
    long creados = 0;
    void crear(long n) { huellaKb += kbObjeto * double(n); libreKb -= kbObjeto * double(n); creados += n; }
    bool cerrado() const { return libreKb <= 0; }
};

static void t_memoria() {
    std::printf("\n== memoria: frenar antes de que el sistema cierre el juego ==\n");
    {   // lectura de /proc/self/status
        const std::string estado = "Name:\tcom.geode.launcher\nVmPeak:\t 9000000 kB\nVmRSS:\t 3145728 kB\nRssAnon:\t 2900000 kB\nRssFile:\t 240000 kB\nVmSwap:\t  500000 kB\nThreads:\t 80\n";
        const MemProceso m = analizarEstado(estado);
        chequear(m.rssKb == 3145728 && m.anonKb == 2900000 && m.swapKb == 500000 && m.huellaKb() == 3400000, "se lee RSS, heap y swap; la huella es heap + swap", num(double(m.huellaKb())));
        const MemProceso sin = analizarEstado("VmRSS:\t 1000 kB\nVmSwap:\t 50 kB");
        chequear(sin.huellaKb() == 1050, "sin RssAnon se usa la residente", num(double(sin.huellaKb())));
        chequear(analizarEstado("").huellaKb() == 0 && analizarEstado("sin saltos").huellaKb() == 0, "texto vacio o raro no rompe nada");
#ifdef __linux__
        chequear(memProceso().rssKb > 0, "en Linux se puede leer la memoria propia", num(double(memProceso().rssKb / 1024)) + " MB");
#endif
    }
    {   // la pendiente se mide despues de calentar y no cuenta lo que ya habia
        MedidorMemoria m;
        m.empezar(1000000, 0);
        m.anotar(1030000, 5000);     // todavia calentando: 30 MB de otras cosas
        chequear(m.kbPorObjeto() == 0, "antes de calentar no hay medida");
        m.anotar(1030000, 20000);    // primer punto de referencia
        m.anotar(1030000 + 25000, 30000);
        chequear(m.kbPorObjeto() == 0, "con pocos objetos desde la referencia aun no hay medida");
        m.anotar(1030000 + 50000, 40000);
        chequear(std::fabs(m.kbPorObjeto() - 2.5) < 1e-9, "la pendiente son los KB por objeto desde la referencia, sin el exceso del arranque", num(m.kbPorObjeto(), "%.3f"));
        m.anotar(1000000, 60000);    // la huella bajo (el sistema paso paginas a swap sin contarlas, o se liberaron cosas)
        chequear(m.kbPorObjeto() == 0, "si la huella no sube no se inventa una medida");
        m.empezar(500, 0);
        chequear(m.kbPorObjeto() == 0 && m.creados == 0, "empezar otra insercion borra lo medido");
    }
    {   // cada tipo de freno, y que "seguir" lo silencia solo a el
        MedidorMemoria m;
        m.empezar(1000000, 0);
        m.anotar(1000000, 20000); m.anotar(1000000 + 50000, 40000);       // 2.5 KB por objeto
        const long reserva = 300 * 1024;
        chequear(m.revisar(200 * 1024, reserva, 500000, 1000) == Freno::pocaLibre, "libre por debajo de la reserva: poca memoria");
        chequear(m.revisar(2000L * 1024, reserva, 1000000, 1000) == Freno::noAlcanza, "faltan 1 millon de objetos a 2.5 KB y quedan 2 GB: no alcanza");
        chequear(m.revisar(3000L * 1024, reserva, 1000000, 1000) == Freno::no, "con 3 GB libres lo mismo si alcanza (2.4 GB + reserva)");
        chequear(m.faltaKb(1000000) == 2500000, "lo que falta se calcula con la pendiente", num(double(m.faltaKb(1000000))));
        m.silenciar(Freno::noAlcanza);
        chequear(m.revisar(2000L * 1024, reserva, 1000000, 1000) == Freno::no && m.revisar(200 * 1024, reserva, 1000000, 1000) == Freno::pocaLibre,
                 "al seguir pese a 'no alcanza' ese aviso no vuelve, pero el de poca memoria si");
        MedidorMemoria t;
        t.empezar(2950000, 3000000);
        t.anotar(2950000, 100);
        chequear(t.revisar(4000L * 1024, reserva, 500000, 1000) == Freno::techoPrevio, "cerca de la huella con la que se cerro antes: avisa aunque aun no haya pendiente");
        MedidorMemoria lejos;
        lejos.empezar(2500000, 3000000);
        chequear(lejos.revisar(4000L * 1024, reserva, 500000, 1000) == Freno::no, "lejos de esa huella no avisa");
        t.silenciar(Freno::techoPrevio);
        chequear(t.revisar(4000L * 1024, reserva, 500000, 1000) == Freno::no, "el aviso de la huella previa tampoco vuelve tras seguir");
        MedidorMemoria sinLibre;
        sinLibre.empezar(1000000, 0);
        sinLibre.anotar(1000000, 20000); sinLibre.anotar(1100000, 60000);
        chequear(sinLibre.revisar(0, reserva, 1000000, 1000) == Freno::no, "si el sistema no da la memoria libre no se frena por ella");
    }
    {   // 400 telefonos simulados con memoria libre y consumo por objeto distintos:
        //  - si el sistema habria cerrado el juego, el mod tiene que haber frenado antes (la libre nunca llega a 0)
        //  - si lo que falta cabe con holgura, tiene que terminar sin ningun aviso
        int cierres = 0, deMas = 0, frenaron = 0, terminaron = 0;
        std::string ejemplo;
        for (int semilla = 1; semilla <= 400; semilla++) {
            sc::Rng g(7000 + semilla);
            TelefonoMemoria tel;
            tel.kbObjeto = 1.2 + g.unit() * 5.0;
            tel.libreKb = (700.0 + g.unit() * 5500.0) * 1024.0;
            tel.huellaKb = (400.0 + g.unit() * 800.0) * 1024.0;
            const long total = 60000 + long(g.unit() * 2400000);
            const std::string texto(size_t(total) * 50, 'x');          // 50 bytes por objeto, para la reserva de guardado
            const double arranque = (10.0 + g.unit() * 60.0) * 1024.0;  // lo que sube la huella al empezar por otras cosas
            tel.huellaKb += arranque; tel.libreKb -= arranque;
            const double libreInicial = tel.libreKb;
            Insercion in;
            in.nivel = &texto;
            MedidorMemoria m;
            m.empezar(long(tel.huellaKb), 0);
            bool freno = false;
            long hechos = 0;
            while (hechos < total) {
                in.pos = size_t(hechos) * 50;
                m.anotar(long(tel.huellaKb), hechos);
                if (m.revisar(long(tel.libreKb), in.reservaKb(), total - hechos, 1500) != Freno::no) { freno = true; break; }
                const long n = std::min<long>(total - hechos, 200 + long(g.unit() * 2800));
                tel.crear(n);
                hechos += n;
                if (tel.cerrado()) break;
            }
            if (tel.cerrado()) { cierres++; if (ejemplo.empty()) ejemplo = "semilla " + std::to_string(semilla) + " cerro con " + std::to_string(hechos) + " de " + std::to_string(total); }
            if (freno) {
                frenaron++;
                const double reservaFinal = double(std::max(300L * 1024, long(total) * 50 / 1024 * 5));
                if (tel.kbObjeto * double(total) < libreInicial * 0.9 - reservaFinal) deMas++;
            } else if (hechos >= total) terminaron++;
        }
        chequear(cierres == 0, "con el freno puesto, ninguno de los telefonos simulados se queda sin memoria", std::to_string(frenaron) + " frenaron, " + std::to_string(terminaron) + " terminaron, " + std::to_string(cierres) + " cerrados" + (ejemplo.empty() ? "" : " (" + ejemplo + ")"));
        chequear(deMas == 0, "no frena cuando todo cabe con un 10% de holgura", std::to_string(deMas) + " frenos de mas");
        chequear(frenaron > 20 && terminaron > 20, "la simulacion cubre telefonos que no alcanzan y telefonos que si", std::to_string(frenaron) + " / " + std::to_string(terminaron));
    }
    {   // textos
        DatosFreno d; d.hechos = 812345; d.total = 1851974; d.libreKb = 1500L * 1024; d.huellaKb = 3100000; d.techoKb = 3200000; d.kbPorObjeto = 2.73; d.faltaKb = 2840L * 1024;
        const std::string a = textoFreno(Freno::noAlcanza, d), b = textoFreno(Freno::techoPrevio, d), c = textoFreno(Freno::pocaLibre, d);
        chequear(contiene(a, "2.7 KB") && contiene(a, "2840 MB") && contiene(a, "1500 MB") && contiene(a, "812345 de 1851974"), "el aviso de memoria dice la medida, lo que falta y lo que queda", a);
        chequear(contiene(b, "3125 MB") && contiene(b, "3027 MB") && contiene(b, "812345"), "el aviso de la huella previa dice con cuanto se cerro y cuanto lleva", b);
        chequear(contiene(c, "1500 MB") && contiene(c, "Continuar"), "el aviso de poca memoria sigue diciendo que hacer");
        chequear(a.size() < 330 && b.size() < 250 && c.size() < 260, "los avisos de memoria son cortos para el telefono", num(double(a.size())) + ", " + num(double(b.size())) + ", " + num(double(c.size())));
        chequear(tituloFreno(Freno::noAlcanza) != tituloFreno(Freno::techoPrevio) && tituloFreno(Freno::pocaLibre) == "Memoria baja", "cada aviso tiene su titulo");
    }
}

int main() {
    carpeta = fs::temp_directory_path() / ("shinycons_prueba_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(carpeta);
    t_archivos();
    t_grande();
    t_insercion();
    t_progreso();
    t_cancelar();
    t_ajustes_fijos();
    t_insercion_adaptativa();
    t_aceleraciones_exactas();
    t_continuar_tras_cierre();
    t_memoria();
    std::error_code ec;
    fs::remove_all(carpeta, ec);
    std::printf("\nresumen: %d ok, %d fallas\n", bien, mal);
    return mal ? 1 : 0;
}
