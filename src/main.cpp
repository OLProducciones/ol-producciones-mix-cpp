// Ol Producciones Mix (C++) - M1: 4 platos, volúmenes, fundidos, automix y voz.
// Creado por Osvaldo Luis Ortiz Martínez. Accesible con NVDA; todo con teclado.
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <thread>
#include "audio.h"
#include "voice.h"
#include "update.h"
#include "compat.h"
#include "tono.h"
#include "packs.h"
#include "samples.h"
#include "biblioteca.h"

#pragma comment(lib, "comctl32")

static const wchar_t* CLASE = L"OLMIX_VENTANA";
static const UINT MSG_ACTUALIZA = WM_APP + 7;
static const UINT MSG_BPM = WM_APP + 8;
static const UINT MSG_TONO = WM_APP + 9;
static const int ID_CARGAR = 100, ID_PLAY = 200, ID_VOL = 300, ID_FUNDIR = 400;
static const int ID_PARAR = 500, ID_COMANDOS = 501, ID_ACERCA = 502;
static const int ID_GRABAR = 503;
static const int ID_EQ = 600;   // 600 + plato*3 + banda (0 graves, 1 medios, 2 agudos)
static HWND g_grabarBtn = nullptr;
static void AlternarGrabacion();
static int PlatoEfectos();
static const UINT MSG_TERMINO = WM_APP + 10;

static HWND g_ventana = nullptr;
static HWND g_nombreTxt[4]{}, g_cargar[4]{}, g_play[4]{}, g_vol[4]{}, g_fundir[4]{};
static HWND g_eq[4][3]{};
static HWND g_tempo[4]{};
static const int ID_TEMPO = 700;
static bool g_automix = false;
static HFONT g_fuente = nullptr;

static std::wstring CarpetaExe() {
    wchar_t dir[MAX_PATH]{};
    GetModuleFileNameW(nullptr, dir, MAX_PATH);
    wchar_t* b = wcsrchr(dir, L'\\');
    if (b) *(b + 1) = 0;
    return dir;
}

static std::wstring CarpetaRecordada() {
    std::wstring f = CarpetaExe() + L"carpeta-musica.txt";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[1024]{};
        DWORD leidos = 0;
        ReadFile(h, buf, sizeof(buf) - 1, &leidos, nullptr);
        CloseHandle(h);
        int n = MultiByteToWideChar(CP_UTF8, 0, buf, -1, nullptr, 0);
        if (n > 1) {
            std::wstring r(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, buf, -1, r.data(), n);
            r.resize(n - 1);
            if (GetFileAttributesW(r.c_str()) != INVALID_FILE_ATTRIBUTES) return r;
        }
    }
    // Carpeta de packs si existe.
    wchar_t docs[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, docs))) {
        std::wstring packs = std::wstring(docs) + L"\\Ol Producciones Mix\\Packs de música";
        if (GetFileAttributesW(packs.c_str()) != INVALID_FILE_ATTRIBUTES) return packs;
        return docs;
    }
    return CarpetaExe();
}

static void RecordarCarpeta(const std::wstring& rutaArchivo) {
    std::wstring carpeta = rutaArchivo;
    size_t b = carpeta.find_last_of(L"\\/");
    if (b == std::wstring::npos) return;
    carpeta.resize(b);
    std::wstring f = CarpetaExe() + L"carpeta-musica.txt";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, carpeta.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, carpeta.c_str(), -1, u.data(), n, nullptr, nullptr);
    DWORD esc = 0;
    WriteFile(h, u.c_str(), n - 1, &esc, nullptr);
    CloseHandle(h);
}

static std::wstring SegundosTexto(double s) {
    if (s < 60) return std::to_wstring((int)(s + 0.5)) + L" segundos";
    int m = (int)(s / 60 + 0.5);
    return std::to_wstring(m) + (m == 1 ? L" minuto" : L" minutos");
}

static void ActualizarBotonPlay(int i) {
    audio::Plato p = audio::Info(i);
    std::wstring t;
    if (p.sonando && !p.pausado) t = L"Pausar plato " + std::to_wstring(i + 1);
    else t = L"Reproducir plato " + std::to_wstring(i + 1);
    SetWindowTextW(g_play[i], t.c_str());
}

static void CargarRutaEnPlato(int i, const std::wstring& ruta) {
    std::wstring err;
    if (!audio::Cargar(i, ruta, err)) {
        voz::Decir(L"No se pudo cargar en el plato " + std::to_wstring(i + 1) + L". " + err);
        return;
    }
    RecordarCarpeta(ruta);
    compat::RegistrarHistorial(ruta);
    {
        double recordado = compat::BuscarBpm(ruta);
        if (recordado > 0) {
            // La v1.22 o esta misma versión ya midieron esta canción: no se vuelve a analizar.
            audio::PonerBpm(i, recordado);
        } else {
            std::thread([i, ruta] {
                double b = audio::EstimarBpm(ruta);
                if (b > 0) {
                    compat::GuardarBpm(ruta, b);
                    if (g_ventana) PostMessageW(g_ventana, MSG_BPM, (WPARAM)i, (LPARAM)(int)(b * 10));
                }
            }).detach();
        }
    }
    // Hot cues guardados de esta canción (compartidos con la v1.22).
    {
        double cues[8];
        compat::LeerHotCues(ruta, cues);
        audio::PonerHotCues(i, cues);
    }
    // Tono musical: de la memoria compartida, o calculado en segundo plano.
    if (compat::BuscarTono(ruta).empty()) {
        std::thread([i, ruta] {
            std::wstring t = tono::EstimarTono(ruta);
            if (!t.empty()) {
                compat::GuardarTono(ruta, t);
                if (g_ventana) PostMessageW(g_ventana, MSG_TONO, (WPARAM)i, 0);
            }
        }).detach();
    }
    audio::Plato p = audio::Info(i);
    SetWindowTextW(g_nombreTxt[i], (L"Plato " + std::to_wstring(i + 1) + L": " + p.nombre).c_str());
    ActualizarBotonPlay(i);
    voz::Decir(L"Plato " + std::to_wstring(i + 1) + L" cargado con " + p.nombre +
               L". No suena todavía. Pulsa Intro o la tecla Q para reproducir.");
    SetFocus(g_play[i]);
}

static void CargarEnPlato(int i) {
    wchar_t archivo[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_ventana;
    std::wstring ini = CarpetaRecordada();
    ofn.lpstrInitialDir = ini.c_str();
    ofn.lpstrFile = archivo;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"Música (*.mp3;*.wav;*.m4a;*.wma;*.flac;*.ogg)\0*.mp3;*.wav;*.m4a;*.wma;*.flac;*.ogg\0Todos (*.*)\0*.*\0";
    ofn.lpstrTitle = L"Elige la música para el plato";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    CargarRutaEnPlato(i, archivo);
}

static void AbrirBiblioteca() {
    int plato = PlatoEfectos();
    biblioteca::Mostrar(g_ventana, g_fuente, CarpetaRecordada(),
        [plato](const std::wstring& ruta) { CargarRutaEnPlato(plato, ruta); });
}

static int PlatoDesdeFoco() {
    HWND f = GetFocus();
    for (int i = 0; i < 4; i++) {
        if (f == g_cargar[i] || f == g_play[i] || f == g_vol[i] || f == g_fundir[i] || f == g_nombreTxt[i])
            return i;
        for (int b = 0; b < 3; b++) if (f == g_eq[i][b]) return i;
    }
    return -1;
}

static void PlayPausa(int i) {
    audio::Plato p = audio::Info(i);
    if (!p.cargado) {
        voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música. Pulsa espacio para cargar.");
        return;
    }
    if (p.sonando && !p.pausado) {
        audio::Pausar(i);
        voz::Decir(L"Plato " + std::to_wstring(i + 1) + L" en pausa.");
    } else {
        audio::Reproducir(i);
        voz::Decir(L"Plato " + std::to_wstring(i + 1) + L" sonando, " + p.nombre + L".");
    }
    ActualizarBotonPlay(i);
}

// Tecla Q: si no suena, reproduce; si suena, detiene rápido y vuelve al cue.
static void TeclaQ() {
    int i = PlatoDesdeFoco();
    if (i < 0) {
        auto todos = audio::InfoTodos();
        for (int k = 0; k < 4; k++) if (todos[k].sonando) { i = k; break; }
        if (i < 0) for (int k = 0; k < 4; k++) if (todos[k].cargado) { i = k; break; }
    }
    if (i < 0) { voz::Decir(L"Ningún plato tiene música. Primero carga un archivo."); return; }
    audio::Plato p = audio::Info(i);
    if (!p.cargado) { voz::Decir(L"Ningún plato tiene música. Primero carga un archivo."); return; }
    if (!p.sonando || p.pausado) {
        audio::Reproducir(i);
        ActualizarBotonPlay(i);
        voz::Decir(L"Plato " + std::to_wstring(i + 1) + L" sonando, " + p.nombre + L".");
    } else {
        audio::Parar(i);
        ActualizarBotonPlay(i);
        voz::Decir(L"Plato " + std::to_wstring(i + 1) + L" detenido, de vuelta en el cue, segundo " +
                   std::to_wstring((int)(p.cueSeg + 0.5)) + L". Pulsa Q para tocar desde ahí.");
    }
}

// Cue estilo Virtual DJ: sonando = vuelve al cue y se detiene; parado o en pausa = marca el cue aquí.
// Con Shift (o forzando) marca el cue en la posición actual aunque esté sonando.
static void TeclaCue(bool marcarYa, int deck = -1) {
    int i = deck >= 0 ? deck : PlatoEfectos();
    audio::Plato p = audio::Info(i);
    if (!p.cargado) { voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música cargada."); return; }
    bool sonandoAhora = p.sonando && !p.pausado;
    if (sonandoAhora && !marcarYa) {
        audio::Parar(i);
        ActualizarBotonPlay(i);
        voz::Decir(L"Plato " + std::to_wstring(i + 1) + L", de vuelta en el cue, segundo " + std::to_wstring((int)(p.cueSeg + 0.5)) + L".");
    } else {
        audio::MarcarCue(i);
        voz::Decir(L"Cue marcado en el plato " + std::to_wstring(i + 1) + L", segundo " + std::to_wstring((int)(p.posSeg + 0.5)) + L".");
    }
}

static void Fundir(int i) {
    audio::Plato p = audio::Info(i);
    if (!p.cargado) {
        voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música.");
        return;
    }
    audio::FundirHacia(i);
    ActualizarBotonPlay(i);
    voz::Decir(L"Fundido hacia el plato " + std::to_wstring(i + 1) + L".");
}

static void MezclaManual() {
    auto todos = audio::InfoTodos();
    int actual = -1;
    for (int k = 3; k >= 0; k--) if (todos[k].sonando) { actual = k; break; }
    for (int d = 1; d <= 4; d++) {
        int sig = ((actual < 0 ? 0 : actual) + d) % 4;
        if (sig == actual) continue;
        if (todos[sig].cargado) { Fundir(sig); return; }
    }
    voz::Decir(L"No hay ningún plato con música para mezclar.");
}

static void AlternarAutomix() {
    g_automix = !g_automix;
    voz::Decir(g_automix ? L"Automix encendido. Cuando una canción se acabe, fundo solo hacia el siguiente plato con música."
                         : L"Automix apagado.");
}

static void AutomixSiCorresponde(int terminado) {
    if (!g_automix) return;
    auto todos = audio::InfoTodos();
    for (int d = 1; d <= 4; d++) {
        int sig = (terminado + d) % 4;
        if (todos[sig].cargado) {
            audio::FundirHacia(sig);
            ActualizarBotonPlay(sig);
            voz::Decir(L"Automix: fundido hacia el plato " + std::to_wstring(sig + 1) + L".");
            return;
        }
    }
}

static void AvisosDeTiempo() {
    static const wchar_t* frases[] = { L"", L"le quedan 5 minutos", L"le queda 1 minuto",
                                       L"le quedan 30 segundos", L"le quedan 10 segundos" };
    for (int i = 0; i < 4; i++) {
        int av = audio::AvisoPendiente(i);
        if (av > 0) {
            audio::TocarWav(CarpetaExe() + L"Efectos\\campanita.wav");
            voz::Decir(L"Al plato " + std::to_wstring(i + 1) + L" " + frases[av] + L".");
        }
    }
}

static void MostrarComandos(HWND padre) {
    static const wchar_t* lineas[] = {
        L"Barra espaciadora: cargar música en el plato donde estás",
        L"Intro: reproducir o pausar el plato donde estás",
        L"Q: poner la canción del plato donde estás; si ya suena, se detiene rápido y vuelve al punto de cue",
        L"Control más Shift más 1, 2, 3 o 4: reproducir o pausar ese plato",
        L"F1, F2, F3 o F4: fundido cruzado hacia el plato 1, 2, 3 o 4",
        L"Control más M: mezcla manual hacia el siguiente plato con música",
        L"Control más Shift más M: encender o apagar el automix",
        L"Avisos hablados del tiempo: avisa con campanita cuando quedan 5 minutos, 1 minuto, 30 segundos y 10 segundos",
        L"Al cargar una canción, el Mix calcula su ritmo (BPM) solo y te lo dice",
        L"Teclas 1 a 9 y 0: pads de la página actual; página 1 ritmos que se apagan con la misma tecla, página 2 efectos",
        L"Control más K: cambiar la página de pads",
        L"V: encender o apagar el flanger del plato donde estás; B: el reverb",
        L"U: quitar la voz del plato donde estás para karaoke (sin voz, solo voz y completa otra vez)",
        L"K: keylock del plato donde estás, cambia la velocidad sin cambiar el tono",
        L"Mantén la N: la canción frena como tornamesa parándose; al soltar arranca de nuevo",
        L"Retroceso baja la velocidad de la canción y Shift Retroceso la sube; Control Alt Mayúscula B vuelve a la normal",
        L"Shift 2: eco claro en las canciones, un rebote cada tercio de segundo",
        L"Cada plato tiene barras de graves, medios y agudos debajo de su volumen, manejadas con las flechas",
        L"L: abrir la biblioteca de música; busca escribiendo y con Intro cargas la canción elegida en el plato donde estás; incluye el historial de lo que sonó",
        L"I: prender o apagar el micrófono (sale por los altavoces y entra a la grabación)",
        L"Control más F1: eco del micrófono, la voz rebota suave como en la radio",
        L"R: empezar o parar la grabación de la mezcla en un archivo WAV (graba solo el audio del programa)",
        L"P: packs de música libre para mezclar; eliges el género y se descarga a Documentos",
        L"Control más O: configuración con el mapa de teclas, el volumen maestro y el del micrófono en deslizadores. Mapa de teclas: (Mix de siempre, Virtual DJ o Ana Lucía). En Virtual DJ la barra espaciadora reproduce o pausa; en Ana Lucía es el cue (sonando vuelve al cue; parado marca el cue; Shift más espacio marca el cue sin parar)",
        L"Control más J: samples importados de tu Virtual DJ (carpeta Documentos, VirtualDJ, Sampler); categorías con Intro, Intro toca el sample, Escape vuelve",
        L"H: abrir esta lista de comandos",
        L"Tabulador: recorrer los botones",
        L"Escape: cerrar esta lista",
    };
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"#32770", L"Lista de comandos",
                               WS_VISIBLE | WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               120, 120, 640, 420, padre, nullptr, nullptr, nullptr);
    HWND lista = CreateWindowExW(0, L"LISTBOX", nullptr,
                                 WS_VISIBLE | WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                                 10, 10, 615, 370, dlg, (HMENU)1, nullptr, nullptr);
    SendMessageW(lista, WM_SETFONT, (WPARAM)g_fuente, TRUE);
    for (auto& l : lineas) SendMessageW(lista, LB_ADDSTRING, 0, (LPARAM)l);
    SendMessageW(lista, LB_SETCURSEL, 0, 0);
    SetFocus(lista);
    EnableWindow(padre, FALSE);
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(dlg); break; }
        if (msg.message == WM_CLOSE && msg.hwnd == dlg) { DestroyWindow(dlg); break; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(padre, TRUE);
    SetForegroundWindow(padre);
}

static void AcercaDe(HWND padre) {
    std::wstring t =
        L"Ol Producciones Mix (versión C++, etapa 3)\r\n"
        L"Creado por Osvaldo Luis Ortiz Martínez.\r\n\r\n"
        L"Programa gratis y de código cerrado. Licencia de uso personal y no comercial. "
        L"No se puede vender, copiar ni modificar. Los ritmos y sonidos incluidos son "
        L"creación de Ol Producciones. Usa el cliente de control de NVDA (NV Access, LGPL 2.1).";
    MessageBoxW(padre, t.c_str(), L"Acerca de y licencia", MB_OK | MB_ICONINFORMATION);
}

static LRESULT CALLBACK ProcVentana(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= ID_CARGAR && id < ID_CARGAR + 4) { CargarEnPlato(id - ID_CARGAR); return 0; }
        if (id >= ID_PLAY && id < ID_PLAY + 4) { PlayPausa(id - ID_PLAY); return 0; }
        if (id >= ID_FUNDIR && id < ID_FUNDIR + 4) { Fundir(id - ID_FUNDIR); return 0; }
        if (id == ID_PARAR) { audio::PararTodos(); for (int i = 0; i < 4; i++) ActualizarBotonPlay(i); voz::Decir(L"Todos los platos parados."); return 0; }
        if (id == ID_GRABAR) { AlternarGrabacion(); return 0; }
        if (id == ID_COMANDOS) { MostrarComandos(hwnd); return 0; }
        if (id == ID_ACERCA) { AcercaDe(hwnd); return 0; }
        return 0;
    }
    case WM_HSCROLL: {
        HWND barra = (HWND)lp;
        for (int i = 0; i < 4; i++) {
            for (int b = 0; b < 3; b++) {
                if (barra == g_eq[i][b]) {
                    static const wchar_t* nb[3] = { L"Graves", L"Medios", L"Agudos" };
                    int db = (int)SendMessageW(barra, TBM_GETPOS, 0, 0) - 12;
                    audio::PonerEqDb(i, b, db);
                    std::wstring d = (db > 0 ? L"más " : db < 0 ? L"menos " : L"") + std::to_wstring(db > 0 ? db : -db);
                    voz::Decir(std::wstring(nb[b]) + L" del plato " + std::to_wstring(i + 1) +
                               (db == 0 ? L", al centro." : L", " + d + L" decibelios."));
                    return 0;
                }
            }
        }
        for (int i = 0; i < 4; i++) {
            if (barra == g_tempo[i]) {
                int v = (int)SendMessageW(barra, TBM_GETPOS, 0, 0);
                audio::PonerTempoPct(i, v);
                voz::Decir(L"Velocidad del plato " + std::to_wstring(i + 1) + L", " + std::to_wstring(v) + L" por ciento" + (v == 100 ? L", normal." : L"."));
                return 0;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (barra == g_vol[i]) {
                int v = (int)SendMessageW(barra, TBM_GETPOS, 0, 0);
                audio::PonerVolumen(i, v);
                voz::Decir(L"Volumen del plato " + std::to_wstring(i + 1) + L", " + std::to_wstring(v) + L".");
                return 0;
            }
        }
        return 0;
    }
    case WM_TIMER: {
        if (wp == 1) AvisosDeTiempo();
        return 0;
    }
    case MSG_ACTUALIZA:
        actualiza::AvisarAhora();
        return 0;
    case MSG_BPM: {
        int i = (int)wp;
        double b = (int)lp / 10.0;
        audio::PonerBpm(i, b);
        voz::Decir(L"Ritmo del plato " + std::to_wstring(i + 1) + L": " + std::to_wstring(b).substr(0, 5) + L" golpes por minuto, aproximado.");
        return 0;
    }
    case MSG_TONO: {
        int i = (int)wp;
        audio::Plato p = audio::Info(i);
        std::wstring t = compat::BuscarTono(p.archivo);
        if (!t.empty())
            voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" está en " + t + L". Pulsa T para oír con qué tonos combina.");
        return 0;
    }
    case MSG_TERMINO: {
        int i = (int)wp;
        ActualizarBotonPlay(i);
        voz::Decir(L"Terminó la canción del plato " + std::to_wstring(i + 1) + L".");
        AutomixSiCorresponde(i);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND CrearControl(const wchar_t* clase, const wchar_t* texto, DWORD estilo,
                         int x, int y, int w, int h, int id, DWORD estiloEx = 0) {
    HWND c = CreateWindowExW(estiloEx, clase, texto,
                             WS_VISIBLE | WS_CHILD | estilo,
                             x, y, w, h, g_ventana, (HMENU)(INT_PTR)id,
                             (HINSTANCE)GetWindowLongPtrW(g_ventana, GWLP_HINSTANCE), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_fuente, TRUE);
    return c;
}

// Pads de ritmo y efectos: teclas 1 a 9 y 0, Control K cambia de página.
// Página 1: ritmos que suenan encima y se apagan con la misma tecla. Página 2: efectos de una vez.
static const wchar_t* PADS_RITMO[10][2] = {
    {L"tambores", L"tambores"}, {L"guiro", L"güiro de merengue"}, {L"merengue-bombo", L"merengue con bombo"},
    {L"cumbia", L"cumbia"}, {L"bachata", L"bachata"}, {L"salsa", L"salsa"}, {L"regueton", L"reguetón"},
    {L"electronica", L"electrónica"}, {L"congas", L"congas"}, {L"house", L"house"}
};
static const wchar_t* PADS_FX[10][2] = {
    {L"sirena", L"sirena de discoteca"}, {L"aplausos", L"aplausos"}, {L"risa", L"risa del público"},
    {L"corneta", L"corneta"}, {L"bajo", L"bajo"}, {L"campana", L"campana"}, {L"flanger", L"flanger"},
    {L"laser", L"láser"}, {L"silbato", L"silbato"}, {L"trompeta", L"trompeta"}
};
static int g_paginaPads = 1;        // 1 ritmos, 2 efectos
static int g_padActivo[10] = {0};   // id del pad sonando en cada tecla (0 = apagado)

static std::wstring RutaRuntime(const std::wstring& sub, const std::wstring& nombre) {
    wchar_t mod[MAX_PATH];
    GetModuleFileNameW(nullptr, mod, MAX_PATH);
    std::wstring base = mod;
    size_t pos = base.find_last_of(L"\\/");
    if (pos != std::wstring::npos) base = base.substr(0, pos + 1);
    return base + sub + L"\\" + nombre + L".wav";
}

static void TeclaPad(int slot) {
    const wchar_t* (*tabla)[2] = g_paginaPads == 1 ? PADS_RITMO : PADS_FX;
    bool esRitmo = g_paginaPads == 1;
    if (g_padActivo[slot] != 0) {
        audio::PararPad(g_padActivo[slot]);
        g_padActivo[slot] = 0;
        voz::Decir(std::wstring(L"Pad apagado: ") + tabla[slot][1] + L".");
        return;
    }
    std::wstring ruta = RutaRuntime(esRitmo ? L"Pads" : L"Efectos", L"ritmo-" + std::wstring(tabla[slot][0]));
    if (!esRitmo) ruta = RutaRuntime(L"Efectos", tabla[slot][0]);
    int id = audio::TocarPad(ruta, esRitmo);
    if (id == 0) { voz::Decir(L"No encontré el sonido de ese pad junto al programa."); return; }
    g_padActivo[slot] = id;
    voz::Decir(std::wstring(esRitmo ? L"Ritmo sonando: " : L"Efecto: ") + tabla[slot][1] + (esRitmo ? L". Otra vez la misma tecla para apagarlo." : L"."));
}

// Micrófono en vivo: tecla I. Sale por el máster y entra a la grabación.
static void AlternarMic() {
    if (audio::MicPrendido()) {
        audio::ApagarMic();
        voz::Decir(L"Micrófono apagado.");
    } else if (audio::PrenderMic()) {
        voz::Decir(L"Micrófono encendido. Habla fuerte y claro; tu voz sale por los altavoces y entra a la grabación.");
    } else {
        voz::Decir(L"No se pudo prender el micrófono. Revisa que Windows tenga permitido el micrófono para este programa.");
    }
}

// Grabación de la mezcla: tecla R. Elige dónde guardar la primera vez.
static void AlternarGrabacion() {
    if (audio::Grabando()) {
        audio::PararGrabacion();
        if (g_grabarBtn) SetWindowTextW(g_grabarBtn, L"&Grabar la mezcla (R)");
        voz::Decir(L"Grabación parada y guardada. Pulsa R para grabar otra vez.");
        return;
    }
    wchar_t ruta[MAX_PATH] = L"mezcla-ol-producciones.wav";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_ventana;
    ofn.lpstrFilter = L"Audio WAV (*.wav)\0*.wav\0";
    ofn.lpstrFile = ruta;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Elige dónde guardar la grabación de la mezcla";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    ofn.lpstrDefExt = L"wav";
    if (!GetSaveFileNameW(&ofn)) return;
    if (!audio::IniciarGrabacion(ruta)) { voz::Decir(L"No se pudo empezar la grabación en esa carpeta."); return; }
    if (g_grabarBtn) SetWindowTextW(g_grabarBtn, L"&Parar la grabación (R)");
    voz::Decir(L"Grabando la mezcla, solo el audio del programa, sin la voz del lector de pantalla. Pulsa R para parar.");
}

// Plato al que van los efectos: el del foco; si no, el primero que suena; si no, el 1.
static int PlatoEfectos() {
    int i = PlatoDesdeFoco();
    if (i >= 0) return i;
    for (int k = 0; k < 4; k++) if (audio::Info(k).sonando) return k;
    return 0;
}

static void TempoNormalTodo() {
    for (int i = 0; i < 4; i++) { audio::TempoNormal(i); if (g_tempo[i]) SendMessageW(g_tempo[i], TBM_SETPOS, TRUE, 100); }
    voz::Decir(L"Todos los platos vuelven a su velocidad normal.");
}

// Atajos de teclado: se revisan en el bucle de mensajes, antes de que los
// botones consuman las teclas. Devuelve true si la tecla ya quedó atendida.
// Mapas de teclas (Control O): 0 Mix de siempre, 1 Virtual DJ, 2 Ana Lucía.
static int g_mapaTeclas = 1;   // por defecto: Virtual DJ (pedido del jefe)
static const wchar_t* NOMBRES_MAPA[3] = { L"Mix de siempre", L"Virtual DJ", L"Ana Lucía" };
static std::wstring ArchivoMapa() { return CarpetaExe() + L"mapa-teclas.txt"; }
static void CargarMapa() {
    HANDLE h = CreateFileW(ArchivoMapa().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char b[8]{}; DWORD n = 0; ReadFile(h, b, 1, &n, nullptr); CloseHandle(h);
    if (n == 1 && b[0] >= '0' && b[0] <= '2') g_mapaTeclas = b[0] - '0';
}
static void GuardarMapa() {
    HANDLE h = CreateFileW(ArchivoMapa().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char c = (char)('0' + g_mapaTeclas); DWORD n = 0; WriteFile(h, &c, 1, &n, nullptr); CloseHandle(h);
}
static void MostrarConfig(HWND padre) {
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"#32770", L"Configuración",
                               WS_VISIBLE | WS_POPUP | WS_CAPTION | WS_SYSMENU, 140, 140, 480, 330, padre, nullptr, nullptr, nullptr);
    auto etiqueta = [&](const wchar_t* t, int y, int h) {
        HWND e = CreateWindowExW(0, L"STATIC", t, WS_VISIBLE | WS_CHILD, 10, y, 450, h, dlg, nullptr, nullptr, nullptr);
        SendMessageW(e, WM_SETFONT, (WPARAM)g_fuente, TRUE); return e; };
    etiqueta(L"Mapa de teclas. Flechas para elegir, Intro para aceptar.", 8, 22);
    HWND lista = CreateWindowExW(0, L"LISTBOX", L"Mapa de teclas", WS_VISIBLE | WS_CHILD | WS_TABSTOP | LBS_NOTIFY,
                                 10, 32, 450, 80, dlg, (HMENU)1, nullptr, nullptr);
    SendMessageW(lista, WM_SETFONT, (WPARAM)g_fuente, TRUE);
    for (auto n : NOMBRES_MAPA) SendMessageW(lista, LB_ADDSTRING, 0, (LPARAM)n);
    SendMessageW(lista, LB_SETCURSEL, g_mapaTeclas, 0);
    etiqueta(L"Volumen maestro (0 a 100), flechas, Re Pág, Av Pág, Inicio y Fin.", 122, 22);
    HWND bm = CreateWindowExW(0, TRACKBAR_CLASSW, L"Volumen maestro", WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_HORZ,
                              10, 146, 450, 34, dlg, (HMENU)2, nullptr, nullptr);
    SendMessageW(bm, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    SendMessageW(bm, TBM_SETPOS, TRUE, audio::LeerVolumenMaster());
    SendMessageW(bm, TBM_SETPAGESIZE, 0, 10);
    etiqueta(L"Volumen del micrófono (0 a 100).", 190, 22);
    HWND bk = CreateWindowExW(0, TRACKBAR_CLASSW, L"Volumen del micrófono", WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_HORZ,
                              10, 214, 450, 34, dlg, (HMENU)3, nullptr, nullptr);
    SendMessageW(bk, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    SendMessageW(bk, TBM_SETPOS, TRUE, audio::LeerVolumenMic());
    SendMessageW(bk, TBM_SETPAGESIZE, 0, 10);
    etiqueta(L"Escape cierra.", 256, 22);
    SetFocus(lista);
    EnableWindow(padre, FALSE);
    int ultM = audio::LeerVolumenMaster(), ultK = audio::LeerVolumenMic();
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(dlg); break; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && GetFocus() == lista) {
            int sel = (int)SendMessageW(lista, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < 3) {
                g_mapaTeclas = sel; GuardarMapa();
                voz::Decir(std::wstring(L"Mapa de teclas: ") + NOMBRES_MAPA[sel] + L".");
            }
            continue;
        }
        if (msg.message == WM_CLOSE && msg.hwnd == dlg) { DestroyWindow(dlg); break; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        int m = (int)SendMessageW(bm, TBM_GETPOS, 0, 0), k = (int)SendMessageW(bk, TBM_GETPOS, 0, 0);
        if (m != ultM) { ultM = m; audio::PonerVolumenMaster(m); voz::Decir(L"Volumen maestro, " + std::to_wstring(m) + L"."); }
        if (k != ultK) { ultK = k; audio::PonerVolumenMic(k); voz::Decir(L"Micrófono, " + std::to_wstring(k) + L"."); }
    }
    EnableWindow(padre, TRUE);
    SetForegroundWindow(padre);
}

static void SincTempo(int i) {
    if (g_tempo[i]) SendMessageW(g_tempo[i], TBM_SETPOS, TRUE, (LPARAM)(int)(audio::LeerTempo(i) * 100 + 0.5));
}

// Mapa de teclas por defecto de Virtual DJ (manual oficial, "Default keyboard mapping"):
// cubierta izquierda = plato 1, derecha = plato 2. Alt más tecla.
static bool TeclaVirtualDJ(WPARAM vk) {
    struct E { WPARAM vk; int deck; int accion; };
    // acciones: 1 play, 2 cue, 3 stop, 4 lazo, 5 lazo mitad, 6 lazo doble, 7 sync, 8 pitch menos, 9 pitch mas, 10 pitch normal, 20..27 pads 1..8, 30 pagina de pads
    static const E tabla[] = {
        {'1',0,1},{'2',0,2},{'3',0,3},{'4',0,4},{'5',0,5},{'6',0,6},{'Q',0,7},{'R',0,8},{'T',0,9},{'Y',0,10},
        {'7',1,1},{'8',1,2},{'9',1,3},{'0',1,4},{VK_OEM_MINUS,1,5},{VK_OEM_PLUS,1,6},{'U',1,7},{'P',1,8},{VK_OEM_4,1,9},{VK_OEM_6,1,10},
        {'A',0,20},{'S',0,21},{'D',0,22},{'F',0,23},{'Z',0,24},{'X',0,25},{'C',0,26},{'V',0,27},{'G',0,30},
        {'J',1,20},{'K',1,21},{'L',1,22},{VK_OEM_1,1,23},{'M',1,24},{VK_OEM_COMMA,1,25},{VK_OEM_PERIOD,1,26},{VK_OEM_2,1,27},{VK_OEM_7,1,30},
    };
    for (const E& e : tabla) {
        if (e.vk != vk) continue;
        int i = e.deck;
        audio::Plato p = audio::Info(i);
        std::wstring n = std::to_wstring(i + 1);
        if (e.accion >= 20) {
            if (e.accion == 30) { g_paginaPads = g_paginaPads == 1 ? 2 : 1; voz::Decir(g_paginaPads == 1 ? L"Página de pads 1: ritmos." : L"Página de pads 2: efectos."); }
            else TeclaPad(e.accion - 20);
            return true;
        }
        if (!p.cargado) { voz::Decir(L"El plato " + n + L" no tiene música cargada."); return true; }
        switch (e.accion) {
        case 1: PlayPausa(i); break;
        case 2: TeclaCue(false, i); break;
        case 3: audio::Parar(i); ActualizarBotonPlay(i); voz::Decir(L"Plato " + n + L" detenido."); break;
        case 4: { int r = audio::LazoAuto(i);
                  if (r == -1) voz::Decir(L"Todavía no sé el ritmo del plato " + n + L"; cuando lo tenga, el lazo se arma.");
                  else if (r == 0) voz::Decir(L"Lazo apagado en el plato " + n + L".");
                  else voz::Decir(L"Lazo de " + std::to_wstring(r) + L" tiempos en el plato " + n + L"."); break; }
        case 5: voz::Decir(audio::LazoMitad(i) ? L"Lazo a la mitad en el plato " + n + L"." : L"No hay lazo encendido en el plato " + n + L"."); break;
        case 6: voz::Decir(audio::LazoDoble(i) ? L"Lazo al doble en el plato " + n + L"." : L"No hay lazo encendido en el plato " + n + L"."); break;
        case 7: {
            audio::Plato o = audio::Info(1 - i);
            if (p.bpm <= 0 || o.bpm <= 0) { voz::Decir(L"Sync: falta el ritmo de uno de los dos platos."); break; }
            double objetivo = o.bpm * audio::LeerTempo(1 - i);
            int pct = (int)(objetivo / p.bpm * 100.0 + 0.5);
            audio::PonerTempoPct(i, pct); SincTempo(i);
            voz::Decir(L"Plato " + n + L" sincronizado con el plato " + std::to_wstring(2 - i) + L", velocidad " + std::to_wstring(pct) + L" por ciento.");
            break; }
        case 8: case 9: { double t = audio::AjustarTempo(i, e.accion == 8 ? -0.2 : 0.2); SincTempo(i);
            voz::Decir(L"Plato " + n + L", velocidad " + std::to_wstring((int)(t * 1000 + 0.5) / 10) + L"," + std::to_wstring((int)(t * 1000 + 0.5) % 10) + L" por ciento."); break; }
        case 10: audio::TempoNormal(i); SincTempo(i); voz::Decir(L"Plato " + n + L", velocidad normal."); break;
        }
        return true;
    }
    return false;
}

static bool AtajoTeclado(const MSG& msg) {
    bool ctrl = GetKeyState(VK_CONTROL) & 0x8000;
    bool shift = GetKeyState(VK_SHIFT) & 0x8000;
    wchar_t clase[64]{};
    GetClassNameW(GetFocus(), clase, 64);
    bool enTexto = _wcsicmp(clase, L"Edit") == 0;
    if (enTexto) return false;
    if (g_mapaTeclas == 1 && (GetKeyState(VK_MENU) & 0x8000) && !ctrl && !shift) {
        if (TeclaVirtualDJ(msg.wParam)) return true;
        switch (msg.wParam) {
        case VK_OEM_3: {   // Alt + acento grave: siguiente plato como "plato donde estás"
            int i = (PlatoEfectos() + 1) % 4;
            audio::Plato p = audio::Info(i);
            HWND f = g_play[i]; if (f) SetFocus(f);
            voz::Decir(L"Plato " + std::to_wstring(i + 1) + (p.cargado ? L", " + p.nombre : L", sin música") + L".");
            return true; }
        case VK_BACK: MezclaManual(); return true;
        case VK_LEFT: Fundir(0); return true;
        case VK_RIGHT: Fundir(1); return true;
        case VK_UP: case VK_DOWN:
            for (int k = 0; k < 4; k++) { audio::AjustarTempo(k, msg.wParam == VK_UP ? 0.2 : -0.2); SincTempo(k); }
            voz::Decir(msg.wParam == VK_UP ? L"Velocidad de todos los platos, un poco más." : L"Velocidad de todos los platos, un poco menos.");
            return true;
        }
    }
    if (ctrl && !shift && msg.wParam == 'O') { MostrarConfig(g_ventana); return true; }
    if (!ctrl && msg.wParam == VK_SPACE && g_mapaTeclas == 2) {
        // Ana Lucía: la barra espaciadora es el cue; con Shift marca el cue sin detener la música.
        TeclaCue(shift);
        return true;
    }
    if (!ctrl && !shift && msg.wParam == VK_SPACE && g_mapaTeclas == 1) {
        // Virtual DJ y Ana Lucía: la barra espaciadora reproduce o pausa el plato donde estás.
        PlayPausa(PlatoEfectos());
        return true;
    }
    switch (msg.wParam) {
    case 'Q': if (!ctrl) { TeclaQ(); return true; } break;
    case 'R': if (!ctrl) { AlternarGrabacion(); return true; } break;
    case 'J': if (ctrl && !shift) { samples::MostrarDialogo(g_ventana); return true; } break;
    case 'P': if (!ctrl) { packs::MostrarDialogo(g_ventana); return true; } break;
    case 'L': if (!ctrl) { AbrirBiblioteca(); return true; } break;
    case 'I': if (!ctrl) { AlternarMic(); return true; } break;
    case 'H': if (!ctrl) { MostrarComandos(g_ventana); return true; } break;
    case 'M':
        if (ctrl && shift) { AlternarAutomix(); return true; }
        if (ctrl) { MezclaManual(); return true; }
        break;
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9': case '0':
        if ((GetKeyState(VK_MENU) & 0x8000) && msg.wParam >= '1' && msg.wParam <= '8') {
            int n = (int)msg.wParam - '1';
            int i = PlatoEfectos();
            if (shift) {
                if (audio::FijarHotCue(i, n)) {
                    audio::Plato p = audio::Info(i);
                    compat::GuardarHotCue(p.archivo, n, p.hotcues[n]);
                    voz::Decir(L"Hot cue " + std::to_wstring(n + 1) + L" fijado en el plato " + std::to_wstring(i + 1) + L". Se guarda solo para esta canción.");
                } else voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música cargada.");
            } else {
                double s = audio::IrAHotCue(i, n);
                if (s >= 0) voz::Decir(L"Hot cue " + std::to_wstring(n + 1) + L" del plato " + std::to_wstring(i + 1) + L", segundo " + std::to_wstring((int)(s + 0.5)) + L".");
                else voz::Decir(L"El hot cue " + std::to_wstring(n + 1) + L" del plato " + std::to_wstring(i + 1) + L" no está fijado. Alt Shift " + std::to_wstring(n + 1) + L" lo fija donde estás.");
            }
            return true;
        }
        if (ctrl && shift && msg.wParam >= '1' && msg.wParam <= '4') { PlayPausa((int)msg.wParam - '1'); return true; }
        if (shift && !ctrl && msg.wParam == '2') {
            audio::AlternarEcoMusica();
            voz::Decir(audio::EstadoEcoMusica()
                ? L"Eco claro encendido en las canciones: se oye un rebote cada tercio de segundo. Shift 2 para apagarlo."
                : L"Eco de las canciones apagado.");
            return true;
        }
        if (!ctrl && !shift) { TeclaPad(msg.wParam == '0' ? 9 : (int)msg.wParam - '1'); return true; }
        break;
    case 'V':
        if (!ctrl) {
            int i = PlatoEfectos();
            bool a = !audio::EstadoFlanger(i);
            audio::PonerFlanger(i, a);
            voz::Decir(a ? L"Flanger encendido en el plato " + std::to_wstring(i + 1) + L". Otra vez V para apagarlo."
                         : L"Flanger apagado en el plato " + std::to_wstring(i + 1) + L".");
            return true;
        }
        break;
    case 'B':
        if (ctrl && (GetKeyState(VK_MENU) & 0x8000)) { TempoNormalTodo(); return true; }
        if (!ctrl) {
            int i = PlatoEfectos();
            bool a = !audio::EstadoReverb(i);
            audio::PonerReverb(i, a);
            voz::Decir(a ? L"Reverb encendido en el plato " + std::to_wstring(i + 1) + L". Otra vez B para apagarlo."
                         : L"Reverb apagado en el plato " + std::to_wstring(i + 1) + L".");
            return true;
        }
        break;
    case 'U':
        if (!ctrl) {
            int i = PlatoEfectos();
            int modo = audio::CiclarVoz(i);
            if (modo == 1) voz::Decir(L"Sin voz en el plato " + std::to_wstring(i + 1) + L", para karaoke en vivo. Otra vez U, solo voz.");
            else if (modo == 2) voz::Decir(L"Solo voz en el plato " + std::to_wstring(i + 1) + L". Otra vez U, canción completa.");
            else voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" suena completo otra vez.");
            return true;
        }
        break;
    case 'K':
        if (ctrl) {
            g_paginaPads = g_paginaPads == 1 ? 2 : 1;
            voz::Decir(g_paginaPads == 1 ? L"Página de pads 1: ritmos." : L"Página de pads 2: efectos.");
            return true;
        }
        if (!ctrl) {
            int i = PlatoEfectos();
            bool k = !audio::EstadoKeylock(i);
            audio::PonerKeylock(i, k);
            voz::Decir(k ? L"Keylock encendido en el plato " + std::to_wstring(i + 1) + L": al cambiar la velocidad el tono no cambia."
                         : L"Keylock apagado en el plato " + std::to_wstring(i + 1) + L".");
            return true;
        }
        break;
    case 'C': {
        if (ctrl || shift) break;
        int i = PlatoEfectos();
        int r = audio::AlternarPreescucha(i);
        if (r == 1) voz::Decir(L"Preescucha: el plato " + std::to_wstring(i + 1) + L" suena en los audífonos, sin salir por el máster ni entrar a la grabación. Otra vez C vuelve al máster.");
        else if (r == 2) voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" vuelve al máster.");
        else voz::Decir(L"No se pudo la preescucha: conecta unos audífonos aparte de los altavoces, o carga música en el plato " + std::to_wstring(i + 1) + L".");
        return true;
    }
    case 'Z': {
        if (ctrl) break;
        int i = PlatoEfectos();
        if (shift) {
            int r = audio::LazoAuto(i);
            if (r == -1) voz::Decir(L"Todavía no sé el ritmo de la canción del plato " + std::to_wstring(i + 1) + L"; cuando lo tenga, Shift Z arma el lazo automático.");
            else if (r == 0) voz::Decir(L"Lazo automático apagado en el plato " + std::to_wstring(i + 1) + L".");
            else voz::Decir(L"Lazo automático de " + std::to_wstring(r) + L" tiempos en el plato " + std::to_wstring(i + 1) + L". Otra vez Shift Z cambia o lo apaga.");
        } else {
            if (audio::MarcarLazoInicio(i))
                voz::Decir(L"Inicio del lazo marcado en el plato " + std::to_wstring(i + 1) + L". Pulsa X donde quieras el final.");
            else
                voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música cargada.");
        }
        return true;
    }
    case 'X': {
        if (ctrl || shift) break;
        int i = PlatoEfectos();
        int r = audio::MarcarLazoFin(i);
        if (r == 1) voz::Decir(L"Lazo encendido en el plato " + std::to_wstring(i + 1) + L". Otra vez X lo apaga.");
        else if (r == 2) voz::Decir(L"Lazo apagado en el plato " + std::to_wstring(i + 1) + L".");
        else voz::Decir(L"Primero marca el inicio del lazo con la Z en el plato " + std::to_wstring(i + 1) + L".");
        return true;
    }
    case 'T': {
        if (ctrl || shift) break;
        int i = PlatoEfectos();
        audio::Plato p = audio::Info(i);
        if (!p.cargado) { voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" no tiene música cargada."); return true; }
        std::wstring t = compat::BuscarTono(p.archivo);
        if (t.empty()) voz::Decir(L"Todavía estoy calculando el tono del plato " + std::to_wstring(i + 1) + L". Intenta en un momento.");
        else {
            std::wstring comb = tono::Combinaciones(t);
            if (!comb.empty()) voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" está en " + t + L". Combina bien con " + comb + L".");
            else voz::Decir(L"El plato " + std::to_wstring(i + 1) + L" está en " + t + L".");
        }
        return true;
    }
    case VK_OEM_COMMA:
        if (shift && !ctrl) {
            int i = PlatoEfectos();
            voz::Decir(audio::LazoMitad(i) ? L"El lazo del plato " + std::to_wstring(i + 1) + L" se hizo la mitad."
                                           : L"No hay un lazo encendido en el plato " + std::to_wstring(i + 1) + L".");
            return true;
        }
        break;
    case VK_OEM_PERIOD:
        if (shift && !ctrl) {
            int i = PlatoEfectos();
            voz::Decir(audio::LazoDoble(i) ? L"El lazo del plato " + std::to_wstring(i + 1) + L" se hizo el doble."
                                           : L"No hay un lazo encendido en el plato " + std::to_wstring(i + 1) + L".");
            return true;
        }
        break;
    case VK_BACK:
        if (!ctrl) {
            int i = PlatoEfectos();
            double t = audio::AjustarTempo(i, shift ? 1.0 : -1.0);
            if (g_tempo[i]) SendMessageW(g_tempo[i], TBM_SETPOS, TRUE, (LPARAM)(int)(t * 100 + 0.5));
            voz::Decir(L"Velocidad del plato " + std::to_wstring(i + 1) + L": " +
                       std::to_wstring((int)(t * 100 + 0.5)) + L" por ciento. Control Alt Mayúscula B vuelve a la velocidad normal.");
            return true;
        }
        break;
    case VK_F1:
        if (ctrl) {
            audio::AlternarEcoMic();
            voz::Decir(audio::EcoMicPrendido() ? L"Eco del micrófono encendido. Tu voz rebota suave, como en la radio." : L"Eco del micrófono apagado.");
            return true;
        }
        Fundir(0); return true;
    case VK_F2: Fundir(1); return true;
    case VK_F3: Fundir(2); return true;
    case VK_F4: Fundir(3); return true;
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR lpCmdLine, int mostrar) {
    if (lpCmdLine && wcsstr(lpCmdLine, L"--autotest")) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        int r = compat::AutoTest();
        wprintf(L"Autotest terminado con %d falla(s).\r\n", r);
        return r;
    }
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    g_fuente = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

    WNDCLASSW wc{};
    wc.lpfnWndProc = ProcVentana;
    wc.hInstance = inst;
    wc.lpszClassName = CLASE;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    g_ventana = CreateWindowExW(0, CLASE, L"Ol Producciones Mix",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                830, 620, nullptr, nullptr, inst, nullptr);

    static const wchar_t* bandas[3] = { L"Graves", L"Medios", L"Agudos" };
    for (int i = 0; i < 4; i++) {
        int y = 20 + i * 100;
        g_nombreTxt[i] = CrearControl(L"Static", (L"Plato " + std::to_wstring(i + 1) + L": sin música").c_str(),
                                      SS_LEFT, 20, y, 700, 24, 900 + i);
        g_cargar[i] = CrearControl(L"Button", (L"Cargar música en plato " + std::to_wstring(i + 1)).c_str(),
                                   BS_PUSHBUTTON | WS_TABSTOP, 20, y + 30, 170, 34, ID_CARGAR + i);
        g_play[i] = CrearControl(L"Button", (L"Reproducir plato " + std::to_wstring(i + 1)).c_str(),
                                 BS_PUSHBUTTON | WS_TABSTOP, 200, y + 30, 170, 34, ID_PLAY + i);
        g_fundir[i] = CrearControl(L"Button", (L"Fundido hacia plato " + std::to_wstring(i + 1)).c_str(),
                                   BS_PUSHBUTTON | WS_TABSTOP, 380, y + 30, 170, 34, ID_FUNDIR + i);
        g_vol[i] = CreateWindowExW(0, TRACKBAR_CLASSW, (L"Volumen del plato " + std::to_wstring(i + 1)).c_str(),
                                   WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_HORZ,
                                   560, y + 30, 160, 34, g_ventana, (HMENU)(INT_PTR)(ID_VOL + i), inst, nullptr);
        SendMessageW(g_vol[i], TBM_SETRANGE, TRUE, MAKELONG(0, 100));
        SendMessageW(g_vol[i], TBM_SETPOS, TRUE, 80);
        SendMessageW(g_vol[i], TBM_SETPAGESIZE, 0, 10);
        // Nombre accesible para NVDA.
        SetWindowTextW(g_vol[i], (L"Volumen del plato " + std::to_wstring(i + 1)).c_str());
        for (int b = 0; b < 3; b++) {
            g_eq[i][b] = CreateWindowExW(0, TRACKBAR_CLASSW,
                (std::wstring(bandas[b]) + L" del plato " + std::to_wstring(i + 1) + L", en decibelios").c_str(),
                WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_HORZ,
                20 + b * 200, y + 66, 180, 30, g_ventana,
                (HMENU)(INT_PTR)(ID_EQ + i * 3 + b), inst, nullptr);
            SendMessageW(g_eq[i][b], TBM_SETRANGE, TRUE, MAKELONG(0, 24));   // 0..24 = -12..+12 dB
            SendMessageW(g_eq[i][b], TBM_SETPOS, TRUE, 12);
            SendMessageW(g_eq[i][b], TBM_SETPAGESIZE, 0, 4);
        }
        g_tempo[i] = CreateWindowExW(0, TRACKBAR_CLASSW, (L"Velocidad del plato " + std::to_wstring(i + 1) + L", por ciento").c_str(),
                                     WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_HORZ,
                                     620, y + 66, 170, 30, g_ventana, (HMENU)(INT_PTR)(ID_TEMPO + i), inst, nullptr);
        SendMessageW(g_tempo[i], TBM_SETRANGE, TRUE, MAKELONG(80, 125));
        SendMessageW(g_tempo[i], TBM_SETPOS, TRUE, 100);
        SendMessageW(g_tempo[i], TBM_SETPAGESIZE, 0, 5);
        SetWindowTextW(g_tempo[i], (L"Velocidad del plato " + std::to_wstring(i + 1) + L", por ciento").c_str());
    }
    int yb = 20 + 4 * 100;
    CrearControl(L"Button", L"Parar todos los platos", BS_PUSHBUTTON | WS_TABSTOP, 20, yb, 220, 36, ID_PARAR);
    g_grabarBtn = CrearControl(L"Button", L"Grabar la mezcla, tecla R", BS_PUSHBUTTON | WS_TABSTOP, 20, yb + 44, 220, 36, ID_GRABAR);
    CrearControl(L"Button", L"Lista de comandos, tecla H", BS_PUSHBUTTON | WS_TABSTOP, 250, yb, 220, 36, ID_COMANDOS);
    CrearControl(L"Button", L"Acerca de y licencia", BS_PUSHBUTTON | WS_TABSTOP, 480, yb, 220, 36, ID_ACERCA);

    CargarMapa();
    if (!voz::Iniciar()) { /* sigue sin voz; la interfaz queda usable con NVDA */ }
    voz::Decir(L"Iniciando O ele Producciones Mix.");
    actualiza::EnlazarVentana(g_ventana, MSG_ACTUALIZA);
    actualiza::Iniciar([](const std::wstring& texto, const std::wstring& url) {
        voz::Decir(texto);
        // Se actualiza solo, sin preguntar (regla del jefe): url vacía = solo un aviso hablado.
        if (!url.empty()) actualiza::AplicarAhora();
    });
    if (!audio::Iniciar()) {
        MessageBoxW(g_ventana, L"No se pudo iniciar el audio de Windows.", L"Ol Producciones Mix", MB_ICONERROR);
    }

    ShowWindow(g_ventana, mostrar);
    UpdateWindow(g_ventana);
    SetTimer(g_ventana, 1, 500, nullptr);

    voz::Decir(L"O ele Producciones Mix conectado.");

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        wchar_t claseFoco[64]{};
        GetClassNameW(GetFocus(), claseFoco, 64);
        bool focoEnTexto = _wcsicmp(claseFoco, L"Edit") == 0;
        if (msg.message == WM_KEYDOWN && msg.wParam == 'N' && !focoEnTexto && !(msg.lParam & 0x40000000) &&
            !(GetKeyState(VK_CONTROL) & 0x8000)) {
            int i = PlatoEfectos();
            audio::PonerFreno(i, true);
            voz::Decir(L"Frenando el plato " + std::to_wstring(i + 1) + L". Suelta la N y arranca de nuevo.");
            continue;
        }
        if (msg.message == WM_KEYUP && msg.wParam == 'N' && !focoEnTexto && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            for (int i = 0; i < 4; i++) audio::PonerFreno(i, false);
            continue;
        }
        if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && AtajoTeclado(msg)) continue;
        if (!IsDialogMessageW(g_ventana, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    KillTimer(g_ventana, 1);
    audio::Cerrar();
    actualiza::Cerrar();
    voz::Cerrar();
    DeleteObject(g_fuente);
    return 0;
}
