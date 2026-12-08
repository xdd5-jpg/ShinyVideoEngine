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
        chequear(contiene(q, "objetos mas") && contiene(q, "Deseas continuar") && contiene(q, num(double(necesarios - 2000))), "la pregunta pide el numero de objetos que faltan y si desea continuar", q);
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
        chequear(in.pocaMemoria(100 * 1024) && !in.pocaMemoria(2000 * 1024) && !in.pocaMemoria(0), "poca memoria libre se detecta; sin dato no se frena");
        in.ramMinKb = 0;
        chequear(!in.pocaMemoria(10), "con la comprobacion apagada no frena");
    }
    {   // marca de insercion
        const std::string r = (carpeta / "insercion.pendiente").string();
        MarcaInsercion m; m.esperados = 1234; m.base = 56; m.hechos = 700;
        escribirMarca(r, m);
        MarcaInsercion l;
        chequear(leerMarca(r, l) && l.esperados == 1234 && l.base == 56 && l.hechos == 700, "la marca de insercion se escribe y se lee");
        { std::ofstream o(r, std::ios::trunc); o << "basura\n"; }
        MarcaInsercion x;
        chequear(!leerMarca(r, x), "una marca que no es de ShinyCons se ignora");
        borrarMarca(r);
        chequear(!fs::exists(r) && !leerMarca(r, x), "la marca se borra");
    }
    {   // aviso de objetos de mas
        sc::Resultado r; r.necesarios = 200000;
        const std::string q = textoMasObjetos(r, 80000);
        chequear(contiene(q, "120000 objetos mas") && contiene(q, "Ojo"), "con muchos objetos la pregunta avisa del riesgo en el telefono");
        r.necesarios = 90000;
        chequear(!contiene(textoMasObjetos(r, 80000), "Ojo"), "con pocos no mete miedo");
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
    std::error_code ec;
    fs::remove_all(carpeta, ec);
    std::printf("\nresumen: %d ok, %d fallas\n", bien, mal);
    return mal ? 1 : 0;
}
