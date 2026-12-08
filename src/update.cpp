// Auto-actualización del Mix C++ con WinINet. Sin dependencias externas.
#include "update.h"
#include <windows.h>
#include <wininet.h>
#include <thread>
#include <atomic>

#pragma comment(lib, "wininet")

namespace actualiza {

const wchar_t* VERSION = L"0.2.0";

static std::atomic<bool> g_vivo{false};
static std::thread g_hilo;
static HWND g_avisoHwnd = nullptr;
static UINT g_msg = 0;
static std::wstring g_texto, g_url;

// Compara "0.2.0" con "0.10.0": true si b es más nueva.
static bool MasNueva(const std::wstring& a, const std::wstring& b) {
    int pa[3] = {0,0,0}, pb[3] = {0,0,0};
    swscanf_s(a.c_str(), L"%d.%d.%d", &pa[0], &pa[1], &pa[2]);
    swscanf_s(b.c_str(), L"%d.%d.%d", &pb[0], &pb[1], &pb[2]);
    for (int i = 0; i < 3; i++) {
        if (pb[i] != pa[i]) return pb[i] > pa[i];
    }
    return false;
}

// Descarga una página HTTPS entera como texto.
static std::string Descargar(const wchar_t* url) {
    std::string salida;
    HINTERNET hInet = InternetOpenW(L"OlProduccionesMix/1.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!hInet) return salida;
    HINTERNET hUrl = InternetOpenUrlW(hInet, url, nullptr, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE, 0);
    if (hUrl) {
        char buf[8192];
        DWORD leidos = 0;
        while (InternetReadFile(hUrl, buf, sizeof(buf), &leidos) && leidos > 0)
            salida.append(buf, leidos);
        InternetCloseHandle(hUrl);
    }
    InternetCloseHandle(hInet);
    return salida;
}

static std::function<void(const std::wstring&, const std::wstring&)> g_avisar;

static void Revisar() {
    std::string json = Descargar(L"https://api.github.com/repos/OLProducciones/ol-producciones-mix-cpp/releases/latest");
    if (json.empty()) return; // sin internet o sin releases; se intenta en la próxima vuelta
    size_t pos = json.find("\"tag_name\"");
    if (pos == std::string::npos) return;
    pos = json.find('"', pos + 10);
    if (pos == std::string::npos) return;
    size_t fin = json.find('"', pos + 1);
    if (fin == std::string::npos) return;
    std::string tag = json.substr(pos + 1, fin - pos - 1);
    std::wstring tagW(tag.begin(), tag.end());
    if (!tagW.empty() && tagW[0] == L'v') tagW = tagW.substr(1);
    if (!MasNueva(VERSION, tagW)) return;
    // URL del primer asset (el instalador)
    std::wstring url;
    size_t pa = json.find("\"browser_download_url\"");
    if (pa != std::string::npos) {
        pa = json.find('"', pa + 22);
        size_t f2 = json.find('"', pa + 1);
        if (pa != std::string::npos && f2 != std::string::npos) {
            std::string u = json.substr(pa + 1, f2 - pa - 1);
            url.assign(u.begin(), u.end());
        }
    }
    g_texto = L"Hay una versión nueva del Mix, la " + tagW + L". La versión que tienes es la " + VERSION + L".";
    g_url = url;
    if (g_avisoHwnd && g_msg) PostMessageW(g_avisoHwnd, g_msg, 0, 0);
}

void Iniciar(std::function<void(const std::wstring&, const std::wstring&)> avisar) {
    g_avisar = avisar;
    g_vivo = true;
    g_hilo = std::thread([] {
        // Primera revisión al minuto de arrancar, y luego cada 90 minutos, aunque la ventana esté quieta.
        for (int espera = 60; g_vivo; espera = 90 * 60) {
            for (int i = 0; i < espera && g_vivo; i++) Sleep(1000);
            if (!g_vivo) break;
            Revisar();
        }
    });
    g_hilo.detach();
}

void Cerrar() { g_vivo = false; }

// Llamar desde la interfaz para recibir el aviso en su propio hilo.
void EnlazarVentana(void* hwnd, unsigned int msg) { g_avisoHwnd = (HWND)hwnd; g_msg = (UINT)msg; }
std::wstring TextoPendiente() { return g_texto; }
std::wstring UrlPendiente() { return g_url; }
void AvisarAhora() { if (g_avisar) g_avisar(g_texto, g_url); }

} // namespace actualiza
