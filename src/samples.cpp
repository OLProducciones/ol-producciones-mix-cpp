// Samples del usuario (importados de su Virtual DJ). Creado por Osvaldo Luis Ortiz Martínez.
#include "samples.h"
#include "audio.h"
#include "voice.h"
#include <shlobj.h>
#include <string>
#include <vector>
#include <algorithm>

namespace samples {

struct Item { std::wstring nombre, ruta; };
struct Cat { std::wstring nombre, ruta; std::vector<Item> items; };

static std::wstring CarpetaExe() {
    wchar_t d[MAX_PATH]{}; GetModuleFileNameW(nullptr, d, MAX_PATH);
    wchar_t* b = wcsrchr(d, L'\\'); if (b) *(b + 1) = 0; return d;
}
static std::wstring ArchivoRuta() { return CarpetaExe() + L"carpeta-samples.txt"; }

static std::wstring LeerRuta() {
    HANDLE h = CreateFileW(ArchivoRuta().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    char b[1024]{}; DWORD n = 0; ReadFile(h, b, sizeof(b) - 1, &n, nullptr); CloseHandle(h);
    int w = MultiByteToWideChar(CP_UTF8, 0, b, -1, nullptr, 0);
    if (w <= 1) return L"";
    std::wstring r(w, 0); MultiByteToWideChar(CP_UTF8, 0, b, -1, r.data(), w);
    r.resize(wcslen(r.c_str()));
    return r;
}
static void GuardarRuta(const std::wstring& r) {
    HANDLE h = CreateFileW(ArchivoRuta().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, r.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, r.c_str(), -1, s.data(), n, nullptr, nullptr);
    DWORD w = 0; WriteFile(h, s.c_str(), (DWORD)strlen(s.c_str()), &w, nullptr); CloseHandle(h);
}
static bool EsAudio(const std::wstring& f) {
    size_t p = f.find_last_of(L'.'); if (p == std::wstring::npos) return false;
    std::wstring e = f.substr(p + 1); for (auto& c : e) c = (wchar_t)towlower(c);
    return e == L"wav" || e == L"mp3" || e == L"ogg" || e == L"m4a" || e == L"flac" || e == L"wma" || e == L"aif" || e == L"aiff";
}
static std::wstring SinExt(const std::wstring& f) { size_t p = f.find_last_of(L'.'); return p == std::wstring::npos ? f : f.substr(0, p); }

static void Escanear(const std::wstring& dir, const std::wstring& cat, std::vector<Cat>& out, int prof) {
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    Cat c; c.nombre = cat; c.ruta = dir;
    std::vector<std::wstring> subs;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (prof < 3) subs.push_back(n); }
        else if (EsAudio(n)) c.items.push_back({ SinExt(n), dir + L"\\" + n });
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(c.items.begin(), c.items.end(), [](const Item& a, const Item& b) { return _wcsicmp(a.nombre.c_str(), b.nombre.c_str()) < 0; });
    if (!c.items.empty()) out.push_back(c);
    std::sort(subs.begin(), subs.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (auto& s : subs) Escanear(dir + L"\\" + s, cat.empty() ? s : cat + L" - " + s, out, prof + 1);
}

static std::wstring CarpetaPorDefecto() {
    wchar_t docs[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, docs))) return L"";
    return std::wstring(docs) + L"\\VirtualDJ\\Sampler";
}
static bool Existe(const std::wstring& d) { DWORD a = GetFileAttributesW(d.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }

static std::wstring ElegirCarpeta(HWND padre) {
    wchar_t nombre[MAX_PATH]{};
    BROWSEINFOW bi{}; bi.hwndOwner = padre; bi.pszDisplayName = nombre;
    bi.lpszTitle = L"Elige la carpeta Sampler de tu Virtual DJ";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pid = SHBrowseForFolderW(&bi);
    if (!pid) return L"";
    wchar_t ruta[MAX_PATH]{}; SHGetPathFromIDListW(pid, ruta); CoTaskMemFree(pid);
    return ruta;
}

static std::vector<Cat> g_cats;
static int g_nivel = 0, g_catSel = 0, g_pad = 0;
static HWND g_lista = nullptr;

static void Llenar() {
    SendMessageW(g_lista, LB_RESETCONTENT, 0, 0);
    if (g_nivel == 0) {
        for (auto& c : g_cats) SendMessageW(g_lista, LB_ADDSTRING, 0, (LPARAM)(c.nombre + L", " + std::to_wstring(c.items.size()) + L" samples").c_str());
        SendMessageW(g_lista, LB_ADDSTRING, 0, (LPARAM)L"Cambiar la carpeta de samples");
    } else {
        for (auto& it : g_cats[g_catSel].items) SendMessageW(g_lista, LB_ADDSTRING, 0, (LPARAM)it.nombre.c_str());
    }
    SendMessageW(g_lista, LB_SETCURSEL, 0, 0);
}

void MostrarDialogo(HWND padre) {
    std::wstring ruta = LeerRuta();
    if (ruta.empty() || !Existe(ruta)) {
        ruta = CarpetaPorDefecto();
        if (ruta.empty() || !Existe(ruta)) {
            voz::Decir(L"No encontré la carpeta Documentos, VirtualDJ, Sampler. Elige dónde están tus samples.");
            ruta = ElegirCarpeta(padre);
            if (ruta.empty()) { voz::Decir(L"No se eligió carpeta."); return; }
        }
        GuardarRuta(ruta);
    }
    g_cats.clear();
    Escanear(ruta, L"", g_cats, 0);
    g_nivel = 0; g_catSel = 0;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"#32770", L"Samples importados",
                               WS_VISIBLE | WS_POPUP | WS_CAPTION | WS_SYSMENU, 120, 120, 560, 420, padre, nullptr, nullptr, nullptr);
    g_lista = CreateWindowExW(0, L"LISTBOX", L"Samples", WS_VISIBLE | WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                              10, 10, 535, 370, dlg, (HMENU)1, nullptr, nullptr);
    Llenar();
    SetFocus(g_lista);
    voz::Decir(g_cats.empty() ? L"No hay samples en esa carpeta. Elige Cambiar la carpeta de samples."
                              : std::to_wstring(g_cats.size()) + L" categorías. Intro entra, Escape sale.");
    EnableWindow(padre, FALSE);
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            if (g_pad) { audio::PararPad(g_pad); g_pad = 0; }
            if (g_nivel == 1) { g_nivel = 0; Llenar(); SendMessageW(g_lista, LB_SETCURSEL, g_catSel, 0); voz::Decir(L"Categorías."); continue; }
            DestroyWindow(dlg); break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            int s = (int)SendMessageW(g_lista, LB_GETCURSEL, 0, 0);
            if (s < 0) continue;
            if (g_nivel == 0) {
                if (s == (int)g_cats.size()) {
                    std::wstring nueva = ElegirCarpeta(dlg);
                    if (!nueva.empty()) {
                        GuardarRuta(nueva); g_cats.clear(); Escanear(nueva, L"", g_cats, 0); Llenar();
                        voz::Decir(std::to_wstring(g_cats.size()) + L" categorías en la nueva carpeta.");
                    }
                } else {
                    g_catSel = s; g_nivel = 1; Llenar();
                    voz::Decir(g_cats[s].nombre + L", " + std::to_wstring(g_cats[s].items.size()) + L" samples. Intro toca, Escape vuelve.");
                }
            } else {
                if (g_pad) { audio::PararPad(g_pad); g_pad = 0; }
                g_pad = audio::TocarPad(g_cats[g_catSel].items[s].ruta, false);
                if (!g_pad) voz::Decir(L"No pude tocar ese sample.");
            }
            continue;
        }
        if (msg.message == WM_CLOSE && msg.hwnd == dlg) { DestroyWindow(dlg); break; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (g_pad) { audio::PararPad(g_pad); g_pad = 0; }
    EnableWindow(padre, TRUE);
    SetForegroundWindow(padre);
}

}
