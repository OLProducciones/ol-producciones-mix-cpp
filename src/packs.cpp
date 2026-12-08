#include "packs.h"
#include "voice.h"
#include <windows.h>
#include <shlobj.h>
#include <wininet.h>
#include <shldisp.h>
#include <thread>
#include <atomic>

#pragma comment(lib, "wininet")

namespace packs {

static const std::vector<Pack> g_packs = {
    { L"Bachata", "pack-bachata.zip" },
    { L"Cumbia", "pack-cumbia.zip" },
    { L"Electrónica, primera parte", "pack-electronica-1.zip" },
    { L"Electrónica, segunda parte", "pack-electronica-2.zip" },
    { L"Merengue", "pack-merengue.zip" },
    { L"Reguetón, primera parte", "pack-regueton-1.zip" },
    { L"Reguetón, segunda parte", "pack-regueton-2.zip" },
    { L"Salsa", "pack-salsa.zip" },
};
const std::vector<Pack>& Lista() { return g_packs; }

static std::atomic<bool> g_descargando{false};
bool Descargando() { return g_descargando; }

static std::wstring CarpetaPacks() {
    wchar_t docs[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, docs))) return L".";
    std::wstring d = std::wstring(docs) + L"\\Ol Producciones Mix\\Packs de música";
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    return d;
}

static bool Bajar(const std::wstring& url, const std::wstring& destino) {
    HINTERNET h = InternetOpenW(L"OlProduccionesMix", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!h) return false;
    HINTERNET u = InternetOpenUrlW(h, url.c_str(), nullptr, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (!u) { InternetCloseHandle(h); return false; }
    HANDLE f = CreateFileW(destino.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { InternetCloseHandle(u); InternetCloseHandle(h); return false; }
    char buf[65536]; DWORD le = 0; bool ok = true;
    while (InternetReadFile(u, buf, sizeof(buf), &le) && le > 0) {
        DWORD es = 0;
        if (!WriteFile(f, buf, le, &es, nullptr)) { ok = false; break; }
    }
    CloseHandle(f);
    InternetCloseHandle(u); InternetCloseHandle(h);
    if (!ok) DeleteFileW(destino.c_str());
    return ok;
}

// Descomprime con la carpeta comprimida de Windows (sin dependencias).
static bool Descomprimir(const std::wstring& zip, const std::wstring& destino) {
    bool ok = false;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return false;
    IShellDispatch* sh = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER, IID_IShellDispatch, (void**)&sh)) && sh) {
        Folder* fZip = nullptr; Folder* fDes = nullptr;
        BSTR bz = SysAllocString(zip.c_str());
        VARIANT vz; VariantInit(&vz); vz.vt = VT_BSTR; vz.bstrVal = bz;
        BSTR bd = SysAllocString(destino.c_str());
        VARIANT vd; VariantInit(&vd); vd.vt = VT_BSTR; vd.bstrVal = bd;
        if (SUCCEEDED(sh->NameSpace(vz, &fZip)) && fZip &&
            SUCCEEDED(sh->NameSpace(vd, &fDes)) && fDes) {
            FolderItems* items = nullptr;
            if (SUCCEEDED(fZip->Items(&items)) && items) {
                VARIANT vi; VariantInit(&vi); vi.vt = VT_DISPATCH; vi.pdispVal = items;
                VARIANT vo; VariantInit(&vo); vo.vt = VT_I4; vo.lVal = 4 | 16;   // sin diálogos, sí a todo
                ok = SUCCEEDED(fDes->CopyHere(vi, vo));
                items->Release();
            }
        }
        if (fZip) fZip->Release();
        if (fDes) fDes->Release();
        SysFreeString(bz); SysFreeString(bd);
        sh->Release();
    }
    CoUninitialize();
    return ok;
}

static void DescargarPack(const Pack& pk) {
    if (g_descargando.exchange(true)) {
        voz::Decir(L"Ya estoy descargando un pack. Espera a que termine.");
        return;
    }
    voz::Decir(L"Descargando el pack de " + std::wstring(pk.nombre) + L". Espera un momento.");
    std::thread([pk] {
        std::wstring carpeta = CarpetaPacks();
        std::wstring nombre = pk.nombre;
        size_t coma = nombre.find(L',');
        if (coma != std::wstring::npos) nombre.replace(coma, 1, L" -");
        std::wstring destino = carpeta + L"\\" + nombre;
        std::wstring zip = carpeta + L"\\" + std::wstring(pk.nombre) + L".zip";
        std::wstring url = L"https://github.com/OLProducciones/ol-producciones-mix-musica/releases/latest/download/";
        {
            std::string a = pk.archivo;
            std::wstring wa(a.begin(), a.end());
            url += wa;
        }
        bool ok = Bajar(url, zip);
        if (ok) {
            SHCreateDirectoryExW(nullptr, destino.c_str(), nullptr);
            ok = Descomprimir(zip, destino);
            DeleteFileW(zip.c_str());
        }
        g_descargando = false;
        if (ok) {
            voz::Decir(L"Pack " + std::wstring(pk.nombre) + L" descargado. Está en Documentos, Ol Producciones Mix, Packs de música. "
                       L"Al cargar música con la barra espaciadora se abre esa carpeta. Los créditos están en el archivo CREDITOS de esa carpeta.");
        } else {
            voz::Decir(L"No pude descargar el pack de " + std::wstring(pk.nombre) + L". Revisa la conexión a internet y prueba de nuevo.");
        }
    }).detach();
}

// Diálogo simple: lista de packs en orden alfabético + botón Descargar.
static HWND g_dlg = nullptr;
static LRESULT CALLBACK DlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 100) {   // Descargar
            HWND lista = GetDlgItem(d, 101);
            int sel = (int)SendMessageW(lista, LB_GETCURSEL, 0, 0);
            if (sel < 0) { voz::Decir(L"Elige un pack de la lista."); return 0; }
            DescargarPack(g_packs[sel]);
            DestroyWindow(d);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(d); return 0; }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { DestroyWindow(d); return 0; }
        if (wp == VK_RETURN) { SendMessageW(d, WM_COMMAND, 100, 0); return 0; }
        return 0;
    case WM_DESTROY: g_dlg = nullptr; return 0;
    }
    return DefWindowProcW(d, msg, wp, lp);
}

void MostrarDialogo(HWND hwnd) {
    if (g_dlg) { SetForegroundWindow(g_dlg); return; }
    WNDCLASSW wc{};
    if (!GetClassInfoW(GetModuleHandleW(nullptr), L"OlMixPacks", &wc)) {
        wc.lpfnWndProc = DlgProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = L"OlMixPacks";
        RegisterClassW(&wc);
    }
    g_dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"OlMixPacks", L"Packs de música libre",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 420, 360, hwnd, nullptr, wc.hInstance, nullptr);
    HWND lista = CreateWindowW(L"LISTBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
        12, 12, 380, 260, g_dlg, (HMENU)101, wc.hInstance, nullptr);
    for (const auto& p : g_packs)
        SendMessageW(lista, LB_ADDSTRING, 0, (LPARAM)p.nombre);
    SendMessageW(lista, LB_SETCURSEL, 0, 0);
    CreateWindowW(L"BUTTON", L"&Descargar el pack elegido",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        12, 280, 220, 34, g_dlg, (HMENU)100, wc.hInstance, nullptr);
    CreateWindowW(L"BUTTON", L"&Cancelar",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        240, 280, 120, 34, g_dlg, (HMENU)IDCANCEL, wc.hInstance, nullptr);
    SetFocus(lista);
    voz::Decir(L"Packs de música libre para mezclar. Elige el género con las flechas y pulsa Intro para descargarlo. "
               L"Se guarda en Documentos. Son canciones Creative Commons y de dominio público.");
}

}
