// Auto-actualización del Mix C++ con WinINet. Sin dependencias externas.
#include "update.h"
#include "audio.h"
#include <windows.h>
#include <cstdio>
#include <wininet.h>
#include <bcrypt.h>
#include <vector>
#include <thread>
#include <atomic>

#pragma comment(lib, "wininet")

namespace actualiza {

const wchar_t* VERSION = L"0.3.1";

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
static std::atomic<bool> g_aplicando{false};
static std::wstring g_sha;

static std::string CampoJson(const std::string& json, const char* nombre) {
    std::string clave = std::string("\"") + nombre + "\"";
    size_t pos = json.find(clave);
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + clave.size());
    if (pos == std::string::npos) return "";
    size_t fin = json.find('"', pos + 1);
    if (fin == std::string::npos) return "";
    return json.substr(pos + 1, fin - pos - 1);
}

static void Revisar() {
    // No actualizar si el Mix está en uso (sonando o grabando): se intenta en la próxima vuelta.
    if (audio::EnUso()) return;
    // Consulta ligera: un archivo JSON crudo del repositorio, sin gastar el límite de la API de GitHub.
    std::string json = Descargar(L"https://raw.githubusercontent.com/OLProducciones/ol-producciones-mix-cpp/main/version-cpp.json");
    if (json.empty()) return; // sin internet; se intenta en la próxima vuelta
    std::string tag = CampoJson(json, "version");
    std::string url = CampoJson(json, "url");
    std::string sha = CampoJson(json, "sha256");
    if (tag.empty() || url.empty()) return;
    std::wstring tagW(tag.begin(), tag.end());
    if (!MasNueva(VERSION, tagW)) return;
    g_texto = L"Hay una versión nueva del Mix, la " + tagW + L". La versión que tienes es la " + VERSION + L".";
    g_url.assign(url.begin(), url.end());
    g_sha.assign(sha.begin(), sha.end());
    if (g_avisoHwnd && g_msg) PostMessageW(g_avisoHwnd, g_msg, 0, 0);
}

void Iniciar(std::function<void(const std::wstring&, const std::wstring&)> avisar) {
    g_avisar = avisar;
    g_vivo = true;
    g_hilo = std::thread([] {
        // Primera revisión al minuto de arrancar, y luego cada hora a hora y media (regla del jefe).
        for (int espera = 60; g_vivo; espera = 3600 + (int)(GetTickCount() % 1801)) {
            for (int i = 0; i < espera && g_vivo; i++) Sleep(1000);
            if (!g_vivo) break;
            Revisar();
        }
    });
    g_hilo.detach();
}

void Cerrar() { g_vivo = false; }

// Descarga un archivo HTTPS a disco (binario).
static bool DescargarArchivo(const wchar_t* url, const std::wstring& destino) {
    HINTERNET hInet = InternetOpenW(L"OlProduccionesMix/1.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!hInet) return false;
    HINTERNET hUrl = InternetOpenUrlW(hInet, url, nullptr, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE, 0);
    if (!hUrl) { InternetCloseHandle(hInet); return false; }
    FILE* f = _wfopen(destino.c_str(), L"wb");
    if (!f) { InternetCloseHandle(hUrl); InternetCloseHandle(hInet); return false; }
    char buf[16384]; DWORD leidos = 0; bool ok = true;
    while (InternetReadFile(hUrl, buf, sizeof(buf), &leidos) && leidos > 0) {
        if (fwrite(buf, 1, leidos, f) != leidos) { ok = false; break; }
    }
    fclose(f);
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hInet);
    return ok;
}

// sha256 de un archivo con BCrypt (viene con Windows).
static bool Sha256Archivo(const std::wstring& ruta, std::wstring& hex) {
    BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_HASH_HANDLE h = nullptr; bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    DWORD tamObj = 0, tamDatos = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&tamObj, sizeof(tamObj), &tamDatos, 0);
    std::vector<UCHAR> obj(tamObj); std::vector<UCHAR> res(32);
    FILE* f = _wfopen(ruta.c_str(), L"rb");
    if (f && BCryptCreateHash(alg, &h, obj.data(), tamObj, nullptr, 0, 0) == 0) {
        char buf[65536]; size_t n;
        ok = true;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            if (BCryptHashData(h, (PUCHAR)buf, (ULONG)n, 0) != 0) { ok = false; break; }
        if (ok && BCryptFinishHash(h, res.data(), 32, 0) == 0) {
            wchar_t* p = new wchar_t[65];
            for (int i = 0; i < 32; i++) swprintf(p + i * 2, 3, L"%02x", res[i]);
            p[64] = 0; hex = p; delete[] p;
        } else ok = false;
        BCryptDestroyHash(h);
    }
    if (f) fclose(f);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static void Hablar(const std::wstring& t) {
    if (g_avisar) g_avisar(t, L"");
}

void AplicarAhora() {
    if (g_aplicando.exchange(true)) return;   // ya hay una actualización en curso
    std::wstring url = g_url, tag = g_texto;
    std::thread([url] {
        wchar_t tmp[MAX_PATH]{}; GetTempPathW(MAX_PATH, tmp);
        std::wstring zip = std::wstring(tmp) + L"olmix-act.zip";
        std::wstring carpeta = std::wstring(tmp) + L"olmix-act";
        std::wstring bat = std::wstring(tmp) + L"olmix-act.bat";
        wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring appDir = exe;
        size_t b = appDir.find_last_of(L"\\");
        if (b != std::wstring::npos) appDir = appDir.substr(0, b);

        Hablar(L"Descargando la versión nueva del Mix. Espera un momento.");
        if (url.empty() || !DescargarArchivo(url.c_str(), zip)) {
            Hablar(L"No se pudo descargar la versión nueva. Se intentará de nuevo en la próxima revisión.");
            g_aplicando = false;
            return;
        }
        if (!g_sha.empty()) {
            std::wstring real;
            if (!Sha256Archivo(zip, real) || _wcsicmp(real.c_str(), g_sha.c_str()) != 0) {
                Hablar(L"La descarga no pasó la verificación de seguridad. No se cambió nada; se intentará en la próxima revisión.");
                g_aplicando = false;
                return;
            }
        }
        Hablar(L"Descarga lista. Preparando la actualización.");
        // Descomprime con PowerShell (viene con Windows).
        std::wstring ps = L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command \"Remove-Item -Recurse -Force -ErrorAction SilentlyContinue '"
            + carpeta + L"'; Expand-Archive -Force -LiteralPath '" + zip + L"' -DestinationPath '" + carpeta + L"'\"";
        std::wstring cmd = L"powershell.exe " + ps;
        STARTUPINFOW si{ sizeof(si) }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            Hablar(L"No se pudo preparar la actualización."); g_aplicando = false; return;
        }
        WaitForSingleObject(pi.hProcess, 120000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        if (GetFileAttributesW((carpeta + L"\\olmix.exe").c_str()) == INVALID_FILE_ATTRIBUTES) {
            Hablar(L"La descarga no trajo el programa completo. No se cambió nada; se intentará en la próxima revisión.");
            g_aplicando = false;
            return;
        }
        // Script que espera a que el Mix cierre, cambia los archivos y lo vuelve a abrir.
        FILE* f = _wfopen(bat.c_str(), L"wb");
        if (!f) { Hablar(L"No se pudo preparar la actualización."); g_aplicando = false; return; }
        std::string contenido = "@echo off\r\ntaskkill /f /im olmix.exe >nul 2>&1\r\ntimeout /t 2 /nobreak >nul\r\n";
        contenido += "robocopy \"" + std::string(carpeta.begin(), carpeta.end()) + "\" \"" + std::string(appDir.begin(), appDir.end()) + "\" /e /is >nul\r\n";
        contenido += "start \"\" /d \"" + std::string(appDir.begin(), appDir.end()) + "\" \"" + std::string(appDir.begin(), appDir.end()) + "\\olmix.exe\"\r\n";
        fwrite(contenido.data(), 1, contenido.size(), f);
        fclose(f);
        Hablar(L"El Mix se cierra un momento para actualizarse y vuelve a abrir solo, ya actualizado. No apagues la computadora.");
        Sleep(2500);
        std::wstring cmdBat = L"cmd.exe /c \"" + bat + L"\"";
        STARTUPINFOW si2{ sizeof(si2) }; si2.dwFlags = STARTF_USESHOWWINDOW; si2.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi2{};
        if (CreateProcessW(nullptr, cmdBat.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si2, &pi2)) {
            CloseHandle(pi2.hProcess); CloseHandle(pi2.hThread);
            if (g_avisoHwnd) PostMessageW(g_avisoHwnd, WM_CLOSE, 0, 0);
        } else {
            Hablar(L"No se pudo terminar la actualización. El Mix sigue como estaba.");
        }
        g_aplicando = false;
    }).detach();
}

// Llamar desde la interfaz para recibir el aviso en su propio hilo.
void EnlazarVentana(void* hwnd, unsigned int msg) { g_avisoHwnd = (HWND)hwnd; g_msg = (UINT)msg; }
std::wstring TextoPendiente() { return g_texto; }
std::wstring UrlPendiente() { return g_url; }
void AvisarAhora() { if (g_avisar) g_avisar(g_texto, g_url); }

} // namespace actualiza
