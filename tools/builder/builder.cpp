// SPDX-License-Identifier: GPL-3.0-or-later
// Constructor de la ROM de Xenon 2 para Mega Drive: una ventana con el aspecto del port de PC (Enhanced Recomp),
// dibujada entera por la CPU (ui2d) y puesta con SDL3 en la superficie de la ventana: no hace falta tarjeta 3D.
//
// Lee los discos del jugador con el importador del port de PC, y con los guiones de Python y el gcc de 68000 que van
// en su carpeta genera la ROM. Todo se queda en el PC del jugador. Los textos de la ventana van en inglés.
//
// uso: x2md-builder                                          abre la ventana
//      x2md-builder --build DISCO... --mp3 F.mp3             sin ventana: construye y sale (0 = bien)
//      x2md-builder [DISCO...] [--mp3 F] --screenshot F.bmp  pinta la ventana en un fichero (para comprobarla)
//      x2md-builder DISCO... --mp3 F --try F.bmp             abre la ventana, construye, guarda cómo queda y sale
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "import/importer.h"
#include "ui2d/ui2d.h"

namespace fs = std::filesystem;

#define VERSION X2MD_VERSION " preview"  // md/VERSION (package.py)
#define ANCHO 920
#define ALTO 624
#define TITULO "Xenon 2 Megablast: Mega Drive ROM Builder"

static std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
static fs::path ruta(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

// ---- estado -----------------------------------------------------------------------------------------------------

enum Fase { ESPERA, TRABAJANDO, HECHA, FALLO };

struct Paso {
    const char* nombre;
    double ms;                                  // lo que suele tardar (para la barra)
};
static const Paso PASOS[] = {{"Reading your disks", 1000},
                             {"Preparing the game maps", 2000},
                             {"Adapting the game code", 5000},
                             {"Converting graphics and music", 24000},
                             {"Saving the ROM", 500}};
constexpr int N_PASOS = 5;

static struct {
    std::mutex m;
    std::vector<std::string> discos;
    std::string mp3;
    std::vector<std::string> registro;
    std::string motivo;                         // por qué ha fallado, para la ventana
    int paso = 0;
    Uint64 desde_paso = 0, desde = 0, hasta = 0;
    std::atomic<int> fase{ESPERA};
} E;

static fs::path g_base;                         // la carpeta del programa
static bool g_consola;                          // --build: el registro va también a la consola

static void anotar(const std::string& linea) {
    std::lock_guard<std::mutex> g(E.m);
    E.registro.push_back(linea);
    if (g_consola) {
        std::printf("%s\n", linea.c_str());
        std::fflush(stdout);
    }
}
static void paso(int n) {
    anotar(std::string("== ") + PASOS[n].nombre);
    std::lock_guard<std::mutex> g(E.m);
    E.paso = n;
    E.desde_paso = SDL_GetTicks();
}
static void motivo(const std::string& texto) {
    anotar(texto);
    std::lock_guard<std::mutex> g(E.m);
    E.motivo = texto;
}

static void anadir(const std::string& fichero) {
    std::string ext = fichero.size() > 4 ? fichero.substr(fichero.size() - 4) : "";
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    std::lock_guard<std::mutex> g(E.m);
    if (ext == ".mp3") {
        E.mp3 = fichero;
        return;
    }
    if (std::find(E.discos.begin(), E.discos.end(), fichero) == E.discos.end()) E.discos.push_back(fichero);
}

// ---- construir --------------------------------------------------------------------------------------------------

// Un error del importador para la ventana: sin "error: " y con los ficheros por su nombre, no por su ruta.
static std::string corto(std::string s, const std::vector<std::string>& ficheros) {
    if (s.compare(0, 7, "error: ") == 0) s.erase(0, 7);
    for (auto& f : ficheros) {
        const std::string nombre = u8(ruta(f).filename());
        std::string barras = f;
        std::replace(barras.begin(), barras.end(), '\\', '/');
        for (const std::string& de : {f, barras})
            for (size_t i; (i = s.find(de)) != std::string::npos && de != nombre;) s.replace(i, de.size(), nombre);
    }
    return s;
}

// Lo que no venga en UTF-8 (Python y gcc escriben en la página de códigos de Windows) se toma como Latin-1.
static std::string a_utf8(const std::string& s) {
    bool vale = true;
    for (size_t i = 0; i < s.size() && vale; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) continue;
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : -1;
        if (n < 0 || i + (size_t)n >= s.size()) vale = false;
        else
            for (int k = 0; k < n; ++k) vale = vale && ((unsigned char)s[++i] & 0xC0) == 0x80;
    }
    if (vale) return s;
    std::string d;
    for (unsigned char c : s)
        if (c < 0x80) d += (char)c;
        else d += (char)(0xC0 | c >> 6), d += (char)(0x80 | (c & 0x3F));
    return d;
}

static std::wstring ancho(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// Un argumento de la línea de órdenes, entre comillas según las reglas de Windows.
static std::wstring citado(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring r = L"\"";
    size_t barras = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++barras; continue; }
        r.append(c == L'"' ? barras * 2 + 1 : barras, L'\\');
        barras = 0;
        r += c;
    }
    r.append(barras * 2, L'\\');
    return r + L"\"";
}

// Ejecuta un programa y lleva su salida al registro. Devuelve 1 si termina con 0.
// Con CreateProcessW y no con SDL, por CREATE_NO_WINDOW: sin él, Windows abre una terminal para Python y para el
// compilador. Los programas que lancen ellos heredan la consola sin ventana.
static bool ejecutar(const std::vector<std::string>& orden) {
    std::wstring linea_orden;
    for (auto& a : orden) linea_orden += (linea_orden.empty() ? L"" : L" ") + citado(ancho(a));
    SetEnvironmentVariableW(L"X2MD_SGDK", ancho(u8(g_base / "m68k")).c_str());
    SetEnvironmentVariableW(L"X2MD_MP3DAC", ancho(u8(g_base / "mp3_dac.exe")).c_str());
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE leer = nullptr, escribir = nullptr;
    if (!CreatePipe(&leer, &escribir, &sa, 0)) {
        anotar("cannot run " + orden[0] + ": no pipe");
        return false;
    }
    SetHandleInformation(leer, HANDLE_FLAG_INHERIT, 0);
    HANDLE nada = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nada;
    si.hStdOutput = si.hStdError = escribir;
    PROCESS_INFORMATION pi{};
    const bool lanzado = CreateProcessW(ancho(orden[0]).c_str(), linea_orden.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    const DWORD error = lanzado ? 0 : GetLastError();
    CloseHandle(escribir);
    CloseHandle(nada);
    if (!lanzado) {
        CloseHandle(leer);
        anotar("cannot run " + orden[0] + ": Windows error " + std::to_string(error));
        return false;
    }
    std::string linea, causa;
    char buf[512];
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(leer, buf, sizeof buf, &n, nullptr) || !n) break;    // fin: ha cerrado su salida
        for (DWORD i = 0; i < n; ++i) {
            if (buf[i] == '\n') {
                if (linea.compare(0, 7, "error: ") == 0) causa = a_utf8(linea.substr(7));   // build_rom.py
                anotar(a_utf8(linea));
                linea.clear();
            } else if (buf[i] != '\r') linea += buf[i];
        }
    }
    if (!linea.empty()) anotar(a_utf8(linea));
    DWORD codigo = 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &codigo);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(leer);
    if (codigo && !causa.empty()) motivo(causa);    // lo que se enseña en la ventana
    return codigo == 0;
}

static bool construir_pasos(const std::vector<std::string>& discos, const std::string& mp3) {
    using namespace x2::import;
    const fs::path trabajo = g_base / "work-x2md", salida = g_base / "output";
    const std::string py = u8(g_base / "python" / "python.exe");
    const fs::path md = g_base / "project" / "md";
    std::error_code ec;
    if (mp3.empty()) {
        motivo("The Megablast MP3 is required.");
        return false;
    }
    if (!fs::is_regular_file(ruta(mp3), ec)) {
        motivo("The MP3 file is not there any more.");
        return false;
    }
    fs::remove_all(trabajo, ec);
    fs::create_directories(trabajo, ec);
    fs::create_directories(salida, ec);
    if (ec) {
        motivo("Cannot write next to the program. Move its folder somewhere you can write to.");
        return false;
    }

    paso(0);
    Result r = import_paths(discos);
    std::string primero;                        // el primer error del importador
    for (auto& m : r.messages)
        if (m.level != Message::Info) {
            anotar(format_message(m));
            if (primero.empty()) primero = format_message(m);
        }
    if (r.status != Status::Ok) {
        motivo("The original PAL release (SPS 0297) is needed. " + corto(primero, discos));
        return false;
    }
    anotar("Version: " + r.variant_name);
    std::string err;
    if (!write_assets(u8(trabajo / "assets"), r, err)) {
        motivo("Cannot write the game data: " + err);
        return false;
    }

    paso(1);
    if (!ejecutar({py, "-I", "-c", "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])",
                   u8(g_base / "project" / "accesses.zip"), u8(trabajo / "accesses")}))
        return false;

    paso(2);
    if (!ejecutar({py, "-I", "-u", u8(md / "gen" / "relocate.py"), "--assets", u8(trabajo / "assets"), "--accesos",
                   u8(trabajo / "accesses"), "--consola", "--out", u8(trabajo / "console")}))
        return false;

    paso(3);
    std::vector<std::string> orden = {py,          "-I",
                                      "-u",        u8(md / "build_rom.py"),
                                      "--assets",  u8(trabajo / "assets"),
                                      "--consola", u8(trabajo / "console"),
                                      "--out",     u8(trabajo / "rom"),
                                      "--mp3",     mp3};
    if (!ejecutar(orden)) return false;

    paso(4);
    fs::copy_file(trabajo / "rom" / "x2md.bin", salida / "Xenon2-MegaDrive.bin", fs::copy_options::overwrite_existing,
                  ec);
    if (ec) {
        motivo("Cannot save the ROM: " + ec.message());
        return false;
    }
    return true;
}

static void construir() {
    std::vector<std::string> discos;
    std::string mp3;
    {
        std::lock_guard<std::mutex> g(E.m);
        discos = E.discos;
        mp3 = E.mp3;
        E.registro.clear();
        E.motivo.clear();
        E.paso = 0;
        E.desde = E.desde_paso = SDL_GetTicks();
    }
    bool bien = false;
    try {
        bien = construir_pasos(discos, mp3);
    } catch (const std::exception& ex) {
        anotar(std::string("Error: ") + ex.what());
    }
    std::error_code ec;
    fs::remove_all(g_base / "work-x2md", ec);   // lleva datos del juego: no se deja por ahí
    anotar(bien ? "ROM ready: output\\Xenon2-MegaDrive.bin" : "The ROM could not be built.");
    // el registro entero, para poder mandarlo si algo falla
    std::string todo;
    {
        std::lock_guard<std::mutex> g(E.m);
        if (!bien && E.motivo.empty()) {
            std::string que = PASOS[E.paso].nombre;
            que[0] = (char)std::tolower((unsigned char)que[0]);
            E.motivo = "It failed while " + que + ".";
        }
        E.hasta = SDL_GetTicks();
        for (auto& l : E.registro) todo += l + "\r\n";
    }
    SDL_SaveFile(u8(g_base / "builder.log").c_str(), todo.data(), todo.size());
    E.fase = bien ? HECHA : FALLO;
}

// ---- dibujo -----------------------------------------------------------------------------------------------------

// Los colores del port de PC
constexpr long FONDO = 0x081323, PANEL = 0x112339, BORDE = 0x2d4d69, TURQUESA = 0x65efde, AZUL = 0x3f8aa8,
               TEXTO = 0xf1f6ff, SUAVE = 0xb3c4dc, APAGADO = 0x5f7690, ROJO = 0xff7a70, REALCE = 0x1c4456;

// Se dibuja en medidas de 920x624 multiplicadas por la ampliación de la pantalla: la letra sale nítida.
struct Lienzo {
    Ui2d* u;
    double e;
    void fondo(double x, double y, double w, double h, long c) { ui2d_rect_fill(u, x * e, y * e, w * e, h * e, c, 255); }
    void caja(double x, double y, double w, double h, double r, long relleno, long borde = UI2D_NONE, double g = 2) {
        ui2d_rrect(u, x * e, y * e, w * e, h * e, r * e, relleno, borde, g * e);
    }
    void circulo(double x, double y, double r, long relleno, long borde = UI2D_NONE, double g = 2) {
        ui2d_circle(u, x * e, y * e, r * e, relleno, borde, g * e);
    }
    void poligono(std::vector<double> p, long c) {
        for (auto& v : p) v *= e;
        ui2d_polygon(u, p.data(), (int)p.size() / 2, c, UI2D_NONE, 0);
    }
    void linea(std::vector<double> p, long c, double g) {
        for (auto& v : p) v *= e;
        ui2d_polyline(u, p.data(), (int)p.size() / 2, c, g * e);
    }
    double ancho(const std::string& s, double px, int peso) { return ui2d_text_w(ui2d_font_px(px * e, peso), s.c_str()) / e; }
    // y es el centro de la línea; alinea: 0 izquierda, 1 centro, 2 derecha. Devuelve el ancho.
    double texto(const std::string& s, double x, double y, double px, long c, int peso = 0, int alinea = 0) {
        double a = ancho(s, px, peso);
        if (alinea == 1) x -= a / 2;
        if (alinea == 2) x -= a;
        ui2d_text(u, ui2d_font_px(px * e, peso), s.c_str(), x * e, y * e, c, 0);
        return a;
    }
};

// Quita un carácter UTF-8 entero por delante o por detrás.
static void quitar_delante(std::string& s) {
    size_t i = 1;
    while (i < s.size() && (s[i] & 0xC0) == 0x80) ++i;
    s.erase(0, i);
}
static void quitar_detras(std::string& s) {
    while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}
// Recorta por delante con puntos suspensivos: de una ruta importa el final.
static std::string cola(Lienzo& l, std::string s, double px, int peso, double max) {
    if (l.ancho(s, px, peso) <= max) return s;
    while (!s.empty() && l.ancho("..." + s, px, peso) > max) quitar_delante(s);
    return "..." + s;
}
// Parte en líneas que caben en `max`; como mucho `n` (la última, con puntos suspensivos).
static std::vector<std::string> partir(Lienzo& l, const std::string& s, double px, double max, size_t n) {
    std::vector<std::string> out;
    std::string linea;
    size_t i = 0;
    while (i < s.size()) {
        size_t f = s.find(' ', i);
        if (f == std::string::npos) f = s.size();
        std::string palabra = s.substr(i, f - i);
        i = f + 1;
        std::string junta = linea.empty() ? palabra : linea + " " + palabra;
        if (l.ancho(junta, px, 0) <= max) {
            linea = junta;
            continue;
        }
        if (!linea.empty()) out.push_back(linea);
        linea = palabra;
        while (l.ancho(linea, px, 0) > max) quitar_delante(linea);
    }
    if (!linea.empty()) out.push_back(linea);
    if (out.size() > n) {
        out.resize(n);
        while (!out.back().empty() && l.ancho(out.back() + "...", px, 0) > max) quitar_detras(out.back());
        out.back() += "...";
    }
    return out;
}

// ---- botones ----------------------------------------------------------------------------------------------------

enum { B_DISCOS, B_QUITA_DISCOS, B_MP3, B_QUITA_MP3, B_CONSTRUIR, B_CARPETA, N_BOTONES };
struct Boton {
    double x, y, w, h;
    const char* rotulo;
    bool chico;                                 // "Clear": sin borde
    bool dentro(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
static const Boton BOTONES[N_BOTONES] = {{692, 118, 160, 44, "Choose files", false},
                                         {722, 168, 100, 28, "Clear", true},
                                         {692, 242, 160, 44, "Choose MP3", false},
                                         {722, 292, 100, 28, "Clear", true},
                                         {48, 356, 400, 56, "Build ROM", false},
                                         {672, 362, 200, 44, "Open folder", false}};

static bool activo(int b) {
    std::lock_guard<std::mutex> g(E.m);
    if (E.fase == TRABAJANDO) return false;
    switch (b) {
        case B_QUITA_DISCOS: return !E.discos.empty();
        case B_QUITA_MP3: return !E.mp3.empty();
        case B_CONSTRUIR: return !E.discos.empty() && !E.mp3.empty();
        case B_CARPETA: return E.fase == HECHA;
        default: return true;
    }
}
// El paso lógico siguiente: ahí va el foco cuando algo cambia.
static int siguiente_boton() {
    if (E.fase == HECHA) return B_CARPETA;
    std::lock_guard<std::mutex> g(E.m);
    if (E.discos.empty()) return B_DISCOS;
    if (E.mp3.empty()) return B_MP3;
    return B_CONSTRUIR;
}

// ---- la ventana entera ------------------------------------------------------------------------------------------

static void marca(Lienzo& l, double x, double y, int estado, Uint64 t) {   // 0 pendiente, 1 en ello, 2 hecho, 3 mal
    if (estado == 2) {
        l.circulo(x, y, 8, TURQUESA);
        l.linea({x - 4, y, x - 1, y + 3, x + 4, y - 3}, FONDO, 2);
    } else if (estado == 3) {
        l.circulo(x, y, 8, ROJO);
        l.linea({x - 3, y - 3, x + 3, y + 3}, FONDO, 2);
        l.linea({x + 3, y - 3, x - 3, y + 3}, FONDO, 2);
    } else if (estado == 1) {
        l.circulo(x, y, 7, UI2D_NONE, TURQUESA, 2);
        double a = (double)(t % 900) / 900 * 6.283185307;
        l.circulo(x + 7 * std::cos(a), y + 7 * std::sin(a), 2.5, TEXTO);
    } else {
        l.circulo(x, y, 7, UI2D_NONE, BORDE, 2);
    }
}

static void tarjeta(Lienzo& l, double y, int numero, bool hecho, const char* titulo, const char* nota,
                    const std::vector<std::string>& ficheros) {
    l.caja(48, y, 824, 112, 14, PANEL, BORDE);
    if (hecho) marca(l, 82, y + 28, 2, 0);
    else {
        l.circulo(82, y + 28, 12, UI2D_NONE, TURQUESA, 1.5);
        l.texto(std::to_string(numero), 82, y + 28, 14, TURQUESA, 1, 1);
    }
    l.texto(titulo, 108, y + 28, 20, TEXTO, 1);
    l.texto(nota, 108, y + 57, 15, SUAVE);
    std::string nombres;
    for (auto& f : ficheros) nombres += (nombres.empty() ? "" : "   +   ") + u8(ruta(f).filename());
    if (nombres.empty()) l.texto("Nothing chosen yet", 108, y + 87, 15, APAGADO);
    else l.texto(cola(l, nombres, 15, 1, 560), 108, y + 87, 15, TURQUESA, 1);
}

static void pintar(Ui2d* u, double escala, int foco) {
    Lienzo l{u, escala};
    std::vector<std::string> discos;
    std::string mp3, porque;
    int fase = E.fase, paso_n;
    Uint64 ahora = SDL_GetTicks(), desde_paso, desde, hasta;
    {
        std::lock_guard<std::mutex> g(E.m);
        discos = E.discos;
        mp3 = E.mp3;
        porque = E.motivo;
        paso_n = E.paso;
        desde_paso = E.desde_paso;
        desde = E.desde;
        hasta = E.hasta;
    }
    l.fondo(0, 0, ANCHO, ALTO, FONDO);

    // cabecera: las dos barras inclinadas y el nombre, como en el menú del port
    l.poligono({48, 76, 68, 32, 80, 32, 60, 76}, AZUL);
    l.poligono({65, 76, 85, 32, 97, 32, 77, 76}, TURQUESA);
    double a = l.texto("XENON 2", 112, 52, 31, TEXTO, 2);
    l.texto("MEGABLAST", 112 + a + 22, 55, 16, TURQUESA, 1);
    l.texto("MEGA DRIVE ROM BUILDER", 872, 46, 18, TURQUESA, 1, 2);
    l.texto(VERSION, 872, 72, 13, SUAVE, 0, 2);

    tarjeta(l, 104, 1, !discos.empty(), "Your game disks",
            "Original Amiga release, PAL (SPS 0297): ADF, LHA, DMS or IPF.", discos);
    tarjeta(l, 228, 2, !mp3.empty(), "Megablast music",
            "The MP3 of Megablast by Bomb the Bass (01-Megablast.mp3). Required, checked.",
            mp3.empty() ? std::vector<std::string>{} : std::vector<std::string>{mp3});

    for (int i = 0; i < N_BOTONES; ++i) {
        const Boton& b = BOTONES[i];
        bool si = activo(i), con_foco = si && foco == i;
        if (i == B_CARPETA && fase != HECHA) continue;
        if (b.chico) {
            if (!si) continue;
            if (con_foco) l.caja(b.x, b.y, b.w, b.h, 8, REALCE);
            l.texto(b.rotulo, b.x + b.w / 2, b.y + b.h / 2, 14, con_foco ? TEXTO : SUAVE, 1, 1);
            continue;
        }
        long relleno = !si ? PANEL : con_foco ? TURQUESA : FONDO;
        long borde = !si ? BORDE : con_foco ? UI2D_NONE : TURQUESA;
        l.caja(b.x, b.y, b.w, b.h, 10, relleno, borde);
        const char* rotulo = i == B_CONSTRUIR && fase == TRABAJANDO ? "Building..." : b.rotulo;
        l.texto(rotulo, b.x + b.w / 2, b.y + b.h / 2, i == B_CONSTRUIR ? 22 : 17,
                !si ? APAGADO : con_foco ? FONDO : TURQUESA, 1, 1);
    }
    if (fase != HECHA) {
        l.texto("Made on this PC from your own copy.", 472, 373, 14, SUAVE);
        l.texto("The ROM contains game data: keep it to yourself.", 472, 395, 14, SUAVE);
    } else {
        l.texto("Your ROM is ready.", 472, 384, 17, TEXTO, 1);
    }

    // los pasos y cómo va
    l.caja(48, 428, 824, 148, 14, PANEL, BORDE);
    double hecho = 0, total = 0;
    for (int i = 0; i < N_PASOS; ++i) {
        int estado = fase == HECHA ? 2 : fase == ESPERA ? 0 : i < paso_n ? 2 : i > paso_n ? 0 : fase == FALLO ? 3 : 1;
        double y = 450 + 22.0 * i;
        marca(l, 82, y, estado, ahora);
        l.texto(PASOS[i].nombre, 102, y, 15, estado == 0 ? APAGADO : estado == 3 ? ROJO : estado == 1 ? TEXTO : SUAVE,
                estado == 1);
        total += PASOS[i].ms;
        if (estado == 2) hecho += PASOS[i].ms;
        if (estado == 1) hecho += PASOS[i].ms * (1 - std::exp(-1.4 * (double)(ahora - desde_paso) / PASOS[i].ms));
        if (estado == 3) hecho += PASOS[i].ms / 2;
    }
    l.fondo(380, 446, 1, 92, BORDE);
    if (fase == ESPERA) {
        l.texto("It takes about half a minute.", 404, 466, 16, TEXTO);
        l.texto(discos.empty() && mp3.empty() ? "Add your disks and the MP3 to start."
                : discos.empty()              ? "Add your game disks to continue."
                : mp3.empty()                 ? "Add the Megablast MP3 to continue."
                                              : "Everything is ready: press Build ROM.",
                404, 492, 15, SUAVE);
    } else if (fase == TRABAJANDO) {
        l.texto(PASOS[paso_n].nombre, 404, 466, 18, TEXTO, 1);
        l.texto(std::to_string((ahora - desde) / 1000) + " s", 404, 494, 15, SUAVE);
    } else if (fase == HECHA) {
        l.texto("Done in " + std::to_string((hasta - desde + 500) / 1000) + " s", 404, 462, 18, TURQUESA, 1);
        l.texto("output\\Xenon2-MegaDrive.bin", 404, 492, 15, TEXTO, 1);
        l.texto("NTSC  \xc2\xb7  8 MB with the Sega (SSF2) mapper", 404, 516, 14, SUAVE);
    } else {
        l.texto("The ROM could not be built", 404, 456, 18, ROJO, 1);
        double y = 480;
        for (auto& s : partir(l, porque, 14, 446, 3)) l.texto(s, 404, y, 14, TEXTO), y += 19;
        l.texto("Details are in builder.log, next to the program.", 404, 540, 13, SUAVE);
    }
    l.caja(72, 560, 776, 6, 3, FONDO);
    if (hecho > 0) l.caja(72, 560, std::max(6.0, 776 * hecho / total), 6, 3, fase == FALLO ? ROJO : TURQUESA);

    // las teclas, abajo
    static const char* TECLAS[][2] = {{"Tab", "Change"}, {"Enter", "Accept"}, {"Esc", "Exit"}};
    double x = 50;
    for (auto& t : TECLAS) {
        x += l.texto(t[0], x, 601, 14, TURQUESA, 1) + 10;
        x += l.texto(t[1], x, 601, 14, SUAVE) + 30;
    }
    l.texto("You can also drop your files on this window", 872, 601, 14, SUAVE, 0, 2);
}

// ---- ventana ----------------------------------------------------------------------------------------------------

static std::atomic<bool> g_elegido{false};
static void SDLCALL elegidos(void*, const char* const* lista, int) {
    if (!lista || !*lista) return;              // cancelado
    for (; *lista; ++lista) anadir(*lista);
    g_elegido = true;
}

static bool guardar_bmp(Ui2d* u, int w, int h, const std::string& fichero) {
    SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, ui2d_px(u, nullptr, nullptr), w * 4);
    bool bien = s && SDL_SaveBMP(s, fichero.c_str());
    SDL_DestroySurface(s);
    return bien;
}

int main(int argc, char** argv) {
    const char* base = SDL_GetBasePath();
    g_base = ruta(base ? base : "./");

    std::string captura, probar;
    bool sin_ventana = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--build") sin_ventana = true;
        else if (a == "--mp3" && i + 1 < argc) anadir(argv[++i]);
        else if (a == "--screenshot" && i + 1 < argc) captura = argv[++i];
        else if (a == "--try" && i + 1 < argc) probar = argv[++i];
        else anadir(a);
    }
    if (sin_ventana) {
        g_consola = true;
        E.fase = TRABAJANDO;
        construir();
        return E.fase == HECHA ? 0 : 1;
    }
    if (!captura.empty()) {
        Ui2d* u = ui2d_new(ANCHO, ALTO);
        pintar(u, 1, siguiente_boton());
        bool bien = guardar_bmp(u, ANCHO, ALTO, captura);
        ui2d_free(u);
        return bien ? 0 : 1;
    }

    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");     // la superficie de la ventana, sin tarjeta 3D
    SDL_SetAppMetadata(TITULO, X2MD_VERSION, "xenon2-megadrive.builder");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITULO, SDL_GetError(), nullptr);
        return 1;
    }
    // con la pantalla ampliada (125 %, 150 %...) la ventana crece igual, mientras quepa
    const SDL_DisplayID pantalla = SDL_GetPrimaryDisplay();
    double escala = SDL_GetDisplayContentScale(pantalla);
    SDL_Rect hueco{};
    if (SDL_GetDisplayUsableBounds(pantalla, &hueco) && hueco.h > 100)
        escala = std::min({escala, (hueco.w - 16.0) / ANCHO, (hueco.h - 48.0) / ALTO});
    if (!(escala > 0.5)) escala = 1;
    const int w = (int)std::lround(ANCHO * escala), h = (int)std::lround(ALTO * escala);
    SDL_Window* ventana = SDL_CreateWindow(TITULO, w, h, 0);
    Ui2d* u = ui2d_new(w, h);
    SDL_Surface* lienzo =
        u ? SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, ui2d_px(u, nullptr, nullptr), w * 4) : nullptr;
    if (!ventana || !lienzo) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITULO, SDL_GetError(), nullptr);
        return 1;
    }
    SDL_SetSurfaceBlendMode(lienzo, SDL_BLENDMODE_NONE);

    std::thread hilo;
    int foco = siguiente_boton(), antes = E.fase;
    auto empezar = [&]() {
        if (hilo.joinable()) hilo.join();
        E.fase = TRABAJANDO;
        hilo = std::thread(construir);
    };
    auto pulsar = [&](int b) {
        static const SDL_DialogFileFilter F_DISCOS[] = {
            {"Amiga disks and archives", "adf;adz;lha;lzh;zip;dms;ipf;scp;hfe;raw"}, {"All files", "*"}};
        static const SDL_DialogFileFilter F_MP3[] = {{"MP3", "mp3"}};
        if (!activo(b)) return;
        switch (b) {
            case B_DISCOS: SDL_ShowOpenFileDialog(elegidos, nullptr, ventana, F_DISCOS, 2, nullptr, true); break;
            case B_MP3: SDL_ShowOpenFileDialog(elegidos, nullptr, ventana, F_MP3, 1, nullptr, false); break;
            case B_QUITA_DISCOS:
            case B_QUITA_MP3: {
                {
                    std::lock_guard<std::mutex> g(E.m);
                    if (b == B_QUITA_DISCOS) E.discos.clear();
                    else E.mp3.clear();
                }
                E.fase = ESPERA;
                foco = siguiente_boton();
                break;
            }
            case B_CONSTRUIR: empezar(); break;
            case B_CARPETA: SDL_OpenURL(u8(g_base / "output").c_str()); break;
        }
    };
    if (!probar.empty()) empezar();
    for (bool salir = false; !salir;) {
        SDL_Event ev;
        if (SDL_WaitEventTimeout(&ev, E.fase == TRABAJANDO ? 40 : 200)) do {
            if (ev.type == SDL_EVENT_QUIT) salir = true;
            if (ev.type == SDL_EVENT_DROP_FILE && E.fase != TRABAJANDO && ev.drop.data)
                anadir(ev.drop.data), g_elegido = true;
            if (ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const bool clic = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                double x = (clic ? ev.button.x : ev.motion.x) / escala, y = (clic ? ev.button.y : ev.motion.y) / escala;
                for (int b = 0; b < N_BOTONES; ++b)
                    if (BOTONES[b].dentro(x, y) && activo(b)) {
                        foco = b;
                        if (clic && ev.button.button == SDL_BUTTON_LEFT) pulsar(b);
                        break;
                    }
            }
            if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Scancode k = ev.key.scancode;
                if (k == SDL_SCANCODE_ESCAPE) salir = true;
                if ((k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER || k == SDL_SCANCODE_SPACE) && !ev.key.repeat)
                    pulsar(foco);
                int sentido = 0;
                if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_RIGHT) sentido = 1;
                if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_LEFT) sentido = -1;
                if (k == SDL_SCANCODE_TAB) sentido = ev.key.mod & SDL_KMOD_SHIFT ? -1 : 1;
                for (int i = 1; sentido && i <= N_BOTONES; ++i) {
                    int b = (foco + sentido * i + N_BOTONES * N_BOTONES) % N_BOTONES;
                    if (activo(b)) {
                        foco = b;
                        break;
                    }
                }
            }
        } while (SDL_PollEvent(&ev));
        if (g_elegido.exchange(false) && E.fase != TRABAJANDO) {
            E.fase = ESPERA;                    // otros ficheros: se vuelve al principio
            foco = siguiente_boton();
        }
        int fase = E.fase;
        if (fase != antes) {
            antes = fase;
            if (fase == HECHA) foco = siguiente_boton(), SDL_FlashWindow(ventana, SDL_FLASH_UNTIL_FOCUSED);
            if (fase == FALLO) foco = B_DISCOS;
        }
        pintar(u, escala, foco);
        SDL_Surface* s = SDL_GetWindowSurface(ventana);
        if (s) {
            SDL_BlitSurface(lienzo, nullptr, s, nullptr);
            SDL_UpdateWindowSurface(ventana);
        }
        if (!probar.empty() && E.fase != TRABAJANDO) {
            pintar(u, escala, siguiente_boton());
            guardar_bmp(u, w, h, probar);
            salir = true;
        }
    }
    if (hilo.joinable()) {
        SDL_HideWindow(ventana);                // al cerrar a medias se termina la construcción: son segundos
        hilo.join();
    }
    SDL_DestroySurface(lienzo);
    ui2d_free(u);
    SDL_DestroyWindow(ventana);
    SDL_Quit();
    return 0;
}
