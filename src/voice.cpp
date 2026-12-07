#include "voice.h"
#include <windows.h>
#include <tlhelp32.h>
#include <sapi.h>
#include <wchar.h>

namespace voz {

typedef long (WINAPI *FnTest)();
typedef long (WINAPI *FnSpeak)(const wchar_t*);
typedef long (WINAPI *FnCancel)();

static HMODULE g_dll = nullptr;
static FnTest g_test = nullptr;
static FnSpeak g_speak = nullptr;
static FnCancel g_cancel = nullptr;
static ISpVoice* g_sapi = nullptr;
static CRITICAL_SECTION g_cs;
static bool g_csOk = false;

static bool ProcesoNvdaVivo() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool vivo = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"nvda.exe") == 0) { vivo = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return vivo;
}

bool Iniciar() {
    if (!g_csOk) { InitializeCriticalSection(&g_cs); g_csOk = true; }
    // La DLL se busca junto al exe: NVDA\x64\nvdaControllerClient.dll
    wchar_t dir[MAX_PATH]{};
    GetModuleFileNameW(nullptr, dir, MAX_PATH);
    wchar_t* barra = wcsrchr(dir, L'\\');
    if (barra) *(barra + 1) = 0;
    std::wstring ruta = std::wstring(dir) + L"NVDA\\x64\\nvdaControllerClient.dll";
    g_dll = LoadLibraryW(ruta.c_str());
    if (!g_dll) g_dll = LoadLibraryW(L"nvdaControllerClient.dll");
    if (g_dll) {
        g_test = (FnTest)GetProcAddress(g_dll, "nvdaController_testIfRunning");
        g_speak = (FnSpeak)GetProcAddress(g_dll, "nvdaController_speakText");
        g_cancel = (FnCancel)GetProcAddress(g_dll, "nvdaController_cancelSpeech");
    }
    HRESULT hr = CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL,
                                  IID_ISpVoice, (void**)&g_sapi);
    if (FAILED(hr)) g_sapi = nullptr;
    return g_dll != nullptr || g_sapi != nullptr;
}

void Cerrar() {
    if (g_sapi) { g_sapi->Release(); g_sapi = nullptr; }
    if (g_dll) { FreeLibrary(g_dll); g_dll = nullptr; }
    g_test = nullptr; g_speak = nullptr; g_cancel = nullptr;
}

bool NvdaActiva() {
    if (g_test && g_test() == 0) return true;
    return ProcesoNvdaVivo();
}

static bool DecirPorNvda(const std::wstring& texto) {
    if (!g_speak) return false;
    return g_speak(texto.c_str()) == 0;
}

void Decir(const std::wstring& texto) {
    EnterCriticalSection(&g_cs);
    if (NvdaActiva()) {
        // Con NVDA en marcha jamás habla la voz propia.
        if (g_speak) {
            if (!DecirPorNvda(texto)) {
                Callar();               // puente en mal estado: reintenta limpio
                DecirPorNvda(texto);    // sigue sin voz propia aunque falle
            }
        }
        // Si no hay DLL pero el proceso vive, no se hace nada: NVDA leerá la
        // interfaz por accesibilidad; nunca SAPI encima.
    } else if (g_sapi) {
        g_sapi->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr); // limpia cola
        if (FAILED(g_sapi->Speak(texto.c_str(), SPF_ASYNC, nullptr))) {
            OutputDebugStringW((L"[olmix voz] " + texto + L"\n").c_str());
        }
    } else {
        OutputDebugStringW((L"[olmix voz] " + texto + L"\n").c_str());
    }
    LeaveCriticalSection(&g_cs);
}

void Callar() {
    if (NvdaActiva()) {
        if (g_cancel) g_cancel();
    } else if (g_sapi) {
        g_sapi->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
    }
}

} // namespace voz
