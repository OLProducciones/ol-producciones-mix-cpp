// Ol Producciones Mix (C++) - biblioteca de música (M3), tecla L.
// Creado por Osvaldo Luis Ortiz Martínez.
#include "biblioteca.h"
#include "compat.h"
#include <vector>
#include <algorithm>
#include <cwctype>

namespace biblioteca {

static const wchar_t* EXTS[] = { L".mp3", L".wav", L".m4a", L".wma", L".flac", L".ogg" };
static const size_t MAX_ARCHIVOS = 8000;

struct Entrada { std::wstring nombre, ruta; };

static bool EsAudio(const std::wstring& nombre) {
    size_t p = nombre.find_last_of(L'.');
    if (p == std::wstring::npos) return false;
    std::wstring ext = nombre.substr(p);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    for (auto* e : EXTS) if (ext == e) return true;
    return false;
}

static void Escanear(const std::wstring& carpeta, std::vector<Entrada>& lista) {
    if (lista.size() >= MAX_ARCHIVOS) return;
    std::wstring patron = carpeta;
    if (!patron.empty() && patron.back() != L'\\') patron += L'\\';
    std::wstring base = patron;
    patron += L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(patron.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
                Escanear(base + fd.cFileName, lista);
        } else if (EsAudio(fd.cFileName)) {
            lista.push_back({ fd.cFileName, base + fd.cFileName });
        }
    } while (lista.size() < MAX_ARCHIVOS && FindNextFileW(h, &fd));
    FindClose(h);
}

static std::wstring Minusculas(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

struct Datos {
    std::vector<Entrada> toda;      // música de la carpeta
    std::vector<Entrada> hist;      // historial de lo que sonó (reciente primero)
    std::vector<Entrada> vista;     // lo que se muestra ahora (filtrada)
    HWND lista = nullptr;
    HWND edit = nullptr;
    bool historial = false;
};

static void CargarHistorial(Datos& d) {
    d.hist.clear();
    std::wstring arch = compat::CarpetaDatos() + L"\\historial-musica.txt";
    HANDLE h = CreateFileW(arch.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string bytes;
    char tmp[4096]; DWORD leidos = 0;
    while (ReadFile(h, tmp, sizeof(tmp), &leidos, nullptr) && leidos > 0) bytes.append(tmp, leidos);
    CloseHandle(h);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring txt(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), txt.data(), n);
    // líneas "aaaa-MM-dd HH:mm|ruta"; las más nuevas primero
    std::vector<Entrada> alreves;
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t fin = txt.find(L'\n', pos);
        if (fin == std::wstring::npos) fin = txt.size();
        std::wstring lin = txt.substr(pos, fin - pos);
        pos = fin + 1;
        while (!lin.empty() && (lin.back() == L'\r' || lin.back() == L'\n')) lin.pop_back();
        size_t sep = lin.find(L'|');
        if (sep == std::wstring::npos) continue;
        std::wstring ruta = lin.substr(sep + 1);
        std::wstring nombre = ruta;
        size_t b = nombre.find_last_of(L"\\/");
        if (b != std::wstring::npos) nombre = nombre.substr(b + 1);
        alreves.push_back({ lin.substr(0, sep) + L"  " + nombre, ruta });
    }
    for (auto it = alreves.rbegin(); it != alreves.rend(); ++it) d.hist.push_back(*it);
}

static void RellenarLista(Datos& d, const std::wstring& filtro) {
    SendMessageW(d.lista, LB_RESETCONTENT, 0, 0);
    std::wstring f = Minusculas(filtro);
    std::vector<Entrada> visibles;
    if (d.historial) {
        for (auto& e : d.hist)
            if (f.empty() || Minusculas(e.nombre).find(f) != std::wstring::npos) visibles.push_back(e);
        // el historial se queda con lo más nuevo primero, no se reordena
    } else {
        for (auto& e : d.toda)
            if (f.empty() || Minusculas(e.nombre).find(f) != std::wstring::npos) visibles.push_back(e);
        // orden alfabético por nombre (regla de la casa)
        std::sort(visibles.begin(), visibles.end(),
                  [](const Entrada& a, const Entrada& b) { return _wcsicmp(a.nombre.c_str(), b.nombre.c_str()) < 0; });
    }
    d.vista = visibles;
    for (auto& e : d.vista) SendMessageW(d.lista, LB_ADDSTRING, 0, (LPARAM)e.nombre.c_str());
    if (!d.vista.empty()) SendMessageW(d.lista, LB_SETCURSEL, 0, 0);
}

void Mostrar(HWND padre, HFONT fuente, const std::wstring& carpetaMusica,
             const std::function<void(const std::wstring& ruta)>& cargar) {
    Datos d;
    Escanear(carpetaMusica, d.toda);

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"#32770",
                               L"Biblioteca de música de Ol Producciones Mix",
                               WS_VISIBLE | WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               100, 80, 700, 520, padre, nullptr, nullptr, nullptr);
    d.edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", nullptr,
                             WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                             10, 10, 500, 28, dlg, (HMENU)2, nullptr, nullptr);
    SetWindowTextW(d.edit, L"");
    HWND etq = CreateWindowExW(0, L"Static", L"Buscar por nombre. Flecha abajo pasa a la lista.",
                               WS_VISIBLE | WS_CHILD | SS_LEFT, 10, 42, 660, 20, dlg, nullptr, nullptr, nullptr);
    d.lista = CreateWindowExW(0, L"LISTBOX", nullptr,
                              WS_VISIBLE | WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                              10, 66, 670, 370, dlg, (HMENU)1, nullptr, nullptr);
    HWND btnHist = CreateWindowExW(0, L"Button", L"Ver el &historial de lo que sonó",
                                   WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                                   10, 444, 220, 34, dlg, (HMENU)3, nullptr, nullptr);
    HWND btnToda = CreateWindowExW(0, L"Button", L"Ver &toda la música",
                                   WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                                   240, 444, 220, 34, dlg, (HMENU)4, nullptr, nullptr);
    for (HWND c : { d.edit, etq, d.lista, btnHist, btnToda })
        SendMessageW(c, WM_SETFONT, (WPARAM)fuente, TRUE);

    RellenarLista(d, L"");
    SetFocus(d.edit);
    EnableWindow(padre, FALSE);

    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(dlg); break; }
        if (msg.message == WM_CLOSE && msg.hwnd == dlg) { DestroyWindow(dlg); break; }
        if (msg.message == WM_COMMAND && msg.hwnd == dlg) {
            int id = LOWORD(msg.wParam), aviso = HIWORD(msg.wParam);
            if (id == 2 && aviso == EN_CHANGE) {
                wchar_t t[256]{}; GetWindowTextW(d.edit, t, 256);
                RellenarLista(d, t);
                continue;
            }
            if (id == 3) { d.historial = true; CargarHistorial(d); RellenarLista(d, L""); SetFocus(d.lista); continue; }
            if (id == 4) { d.historial = false; RellenarLista(d, L""); SetFocus(d.lista); continue; }
            if (id == 1 && aviso == LBN_DBLCLK) {
                int sel = (int)SendMessageW(d.lista, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)d.vista.size()) { cargar(d.vista[sel].ruta); DestroyWindow(dlg); }
                break;
            }
        }
        if (msg.message == WM_KEYDOWN && msg.hwnd == d.lista && msg.wParam == VK_RETURN) {
            int sel = (int)SendMessageW(d.lista, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < (int)d.vista.size()) { cargar(d.vista[sel].ruta); DestroyWindow(dlg); }
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.hwnd == d.edit && msg.wParam == VK_DOWN) { SetFocus(d.lista); continue; }
        if (msg.message == WM_KEYDOWN && msg.hwnd == d.edit && msg.wParam == VK_RETURN &&
            !d.vista.empty()) { cargar(d.vista[0].ruta); DestroyWindow(dlg); break; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(padre, TRUE);
    SetForegroundWindow(padre);
}

} // namespace biblioteca
