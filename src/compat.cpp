#include "compat.h"
#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <vector>

namespace compat {

static std::string AUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    s.resize(n - 1);
    return s;
}
static std::wstring DeUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(n - 1);
    return w;
}

std::wstring CarpetaDatos() {
    wchar_t docs[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, docs))) return L".";
    std::wstring d = std::wstring(docs) + L"\\Ol Producciones Mix";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

static void AgregarLinea(const std::wstring& archivo, const std::wstring& linea) {
    std::ofstream f(archivo, std::ios::app | std::ios::binary);
    f << AUtf8(linea) << "\r\n";
}

static std::vector<std::wstring> LeerLineas(const std::wstring& archivo) {
    std::vector<std::wstring> v;
    std::ifstream f(archivo, std::ios::binary);
    if (!f) return v;
    std::stringstream ss; ss << f.rdbuf();
    std::wstring todo = DeUtf8(ss.str());
    size_t i = 0;
    while (i < todo.size()) {
        size_t j = todo.find_first_of(L"\r\n", i);
        std::wstring ln = (j == std::wstring::npos) ? todo.substr(i) : todo.substr(i, j - i);
        if (!ln.empty() && ln[0] == 0xFEFF) ln.erase(0, 1);   // quita BOM si lo hay
        if (!ln.empty()) v.push_back(ln);
        if (j == std::wstring::npos) break;
        i = j + 1;
        while (i < todo.size() && (todo[i] == L'\r' || todo[i] == L'\n')) i++;
    }
    return v;
}

void RegistrarHistorial(const std::wstring& ruta) {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t fh[32];
    swprintf(fh, 32, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    AgregarLinea(CarpetaDatos() + L"\\historial-musica.txt", std::wstring(fh) + L"|" + ruta);
}

std::map<std::wstring, std::wstring> LeerTabla(const std::wstring& archivo) {
    std::map<std::wstring, std::wstring> t;
    for (auto& ln : LeerLineas(archivo)) {
        size_t p = ln.find(L'|');
        if (p != std::wstring::npos && p > 0) t[ln.substr(0, p)] = ln.substr(p + 1);
    }
    return t;
}

void GuardarTabla(const std::wstring& archivo, const std::map<std::wstring, std::wstring>& t) {
    std::ofstream f(archivo, std::ios::trunc | std::ios::binary);
    for (auto& kv : t) f << AUtf8(kv.first) << '|' << AUtf8(kv.second) << "\r\n";
}

double BuscarBpm(const std::wstring& ruta) {
    auto t = LeerTabla(CarpetaDatos() + L"\\bpm.txt");
    auto it = t.find(ruta);
    if (it == t.end()) return 0;
    try { return std::stod(it->second); } catch (...) { return 0; }
}

void GuardarBpm(const std::wstring& ruta, double bpm) {
    std::wstringstream ss; ss.precision(4);
    ss << bpm;
    AgregarLinea(CarpetaDatos() + L"\\bpm.txt", ruta + L"|" + ss.str());
}

int AutoTest() {
    // Carpeta temporal propia; no toca los datos reales del usuario.
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"olmix-autotest";
    CreateDirectoryW(dir.c_str(), nullptr);
    int fallos = 0;
    auto chequea = [&](bool ok, const wchar_t* que) {
        if (!ok) { fallos++; }
        wchar_t m[256];
        swprintf(m, 256, L"%s: %s\r\n", ok ? L"OK" : L"FALLA", que);
        DWORD e; HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h && h != INVALID_HANDLE_VALUE) WriteConsoleW(h, m, (DWORD)wcslen(m), &e, nullptr);
    };
    // 1) Historial: formato "aaaa-MM-dd HH:mm|ruta", se lee con la primera barra vertical.
    std::wstring hist = dir + L"\\historial-musica.txt";
    DeleteFileW(hist.c_str());
    AgregarLinea(hist, L"2026-12-08 12:30|C:\\Música\\canción uno.mp3");
    auto lh = LeerLineas(hist);
    bool okH = lh.size() == 1;
    if (okH) {
        size_t p = lh[0].find(L'|');
        okH = p != std::wstring::npos && lh[0].substr(0, p) == L"2026-12-08 12:30"
              && lh[0].substr(p + 1) == L"C:\\Música\\canción uno.mp3";
    }
    chequea(okH, L"historial ida y vuelta con tildes");
    // 2) Tabla clave|valor (niveles/tonos/bpm usan el mismo formato).
    std::wstring tab = dir + L"\\niveles.txt";
    std::map<std::wstring, std::wstring> t1;
    t1[L"C:\\Música\\canción uno.mp3"] = L"-18.4";
    t1[L"D:\\Sets\\ salsa dura.wav"] = L"8A";
    GuardarTabla(tab, t1);
    auto t2 = LeerTabla(tab);
    chequea(t2 == t1, L"tabla clave-valor ida y vuelta");
    // 3) Hot cues: "ruta|slot|segundos".
    std::wstring hc = dir + L"\\hotcues.txt";
    AgregarLinea(hc, L"C:\\Música\\canción uno.mp3|3|45.25");
    auto lc = LeerLineas(hc);
    bool okC = lc.size() == 1;
    if (okC) {
        size_t p1 = lc[0].find(L'|'), p2 = lc[0].rfind(L'|');
        okC = p1 != p2 && lc[0].substr(p1 + 1, p2 - p1 - 1) == L"3" && lc[0].substr(p2 + 1) == L"45.25";
    }
    chequea(okC, L"hot cues ida y vuelta");
    return fallos;
}

}

namespace compat {

std::wstring BuscarTono(const std::wstring& ruta) {
    auto t = LeerTabla(CarpetaDatos() + L"\\tonos.txt");
    auto it = t.find(ruta);
    return it == t.end() ? L"" : it->second;
}

void GuardarTono(const std::wstring& ruta, const std::wstring& tono) {
    auto t = LeerTabla(CarpetaDatos() + L"\\tonos.txt");
    t[ruta] = tono;
    GuardarTabla(CarpetaDatos() + L"\\tonos.txt", t);
}

void LeerHotCues(const std::wstring& ruta, double cues[8]) {
    for (int n = 0; n < 8; n++) cues[n] = -1;
    for (auto& ln : LeerLineas(CarpetaDatos() + L"\\hotcues.txt")) {
        size_t p1 = ln.rfind(L'|');
        if (p1 == std::wstring::npos) continue;
        size_t p2 = ln.rfind(L'|', p1 - 1);
        if (p2 == std::wstring::npos) continue;
        if (ln.substr(0, p2) != ruta) continue;
        int n = _wtoi(ln.substr(p2 + 1, p1 - p2 - 1).c_str());
        if (n < 0 || n > 7) continue;
        cues[n] = _wtof(ln.substr(p1 + 1).c_str());
    }
}

void GuardarHotCue(const std::wstring& ruta, int n, double seg) {
    // Reescribe el archivo sin las líneas de este ruta+n y agrega la nueva.
    std::vector<std::wstring> quedan;
    for (auto& ln : LeerLineas(CarpetaDatos() + L"\\hotcues.txt")) {
        size_t p1 = ln.rfind(L'|');
        if (p1 == std::wstring::npos) { quedan.push_back(ln); continue; }
        size_t p2 = ln.rfind(L'|', p1 - 1);
        if (p2 == std::wstring::npos) { quedan.push_back(ln); continue; }
        if (ln.substr(0, p2) == ruta && _wtoi(ln.substr(p2 + 1, p1 - p2 - 1).c_str()) == n) continue;
        quedan.push_back(ln);
    }
    wchar_t num[64];
    swprintf(num, 64, L"%d|%.3f", n, seg);
    quedan.push_back(ruta + L"|" + num);
    std::ofstream f(CarpetaDatos() + L"\\hotcues.txt", std::ios::trunc | std::ios::binary);
    for (auto& ln : quedan) f << AUtf8(ln) << "\r\n";
}

} // namespace compat
