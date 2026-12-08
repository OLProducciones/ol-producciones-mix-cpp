#include "tono.h"
#include "decodificador.h"
#include <cmath>
#include <vector>
#include <algorithm>

namespace tono {

// Perfiles de Krumhansl-Schmuckler (mayor y menor), uno por clase de altura.
static const double MAYOR[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
static const double MENOR[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

static const wchar_t* NOMBRES[12] = {
    L"Do", L"Do sostenido", L"Re", L"Mi bemol", L"Mi", L"Fa",
    L"Fa sostenido", L"Sol", L"Sol sostenido", L"La", L"Si bemol", L"Si"};

// Rueda de Camelot: cada clase de altura tiene su número (1-12) y letra (A menor, B mayor).
static int CamelotNum(int clase, bool mayor) {
    // Mayor (B): Do=8, Sol=9, Re=10, La=11, Mi=12, Si=1, Fa#=2, Reb=3, Lab=4, Mib=5, Sib=6, Fa=7
    static const int NUM_B[12] = {8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1};
    // Menor (A): La=8, Mi=9, Si=10, Fa#=11, Do#=12, Sol#=1, Mib=2, Sib=3, Fa=4, Do=5, Sol=6, Re=7
    static const int NUM_A[12] = {5, 12, 7, 2, 9, 4, 1, 6, 3, 8, 5, 10};
    (void)NUM_A;
    if (mayor) return NUM_B[clase];
    // Menor: relativo menor está 3 semitonos abajo y su número es el mismo que el mayor relativo.
    // La menor (clase 9) = 8A: misma regla: número del mayor relativo (clase+3 mod 12).
    int relativoMayor = (clase + 3) % 12;
    return NUM_B[relativoMayor];
}

static double Correlacion(const double* croma, const double* perfil) {
    double mc = 0, mp = 0;
    for (int i = 0; i < 12; i++) { mc += croma[i]; mp += perfil[i]; }
    mc /= 12; mp /= 12;
    double num = 0, dc = 0, dp = 0;
    for (int i = 0; i < 12; i++) {
        double a = croma[i] - mc, b = perfil[i] - mp;
        num += a * b; dc += a * a; dp += b * b;
    }
    if (dc <= 0 || dp <= 0) return 0;
    return num / sqrt(dc * dp);
}

std::wstring EstimarTono(const std::wstring& ruta) {
    audio::Decodificador dec;
    std::wstring err;
    if (!dec.Abrir(ruta, err)) return L"";
    double dur = dec.Duracion();
    if (dur <= 5) return L"";

    // Cromagrama: energía por clase de altura (12 notas), con ventanas de 4096
    // muestras cada 16384, repartidas por toda la canción (saltamos el inicio).
    double croma[12] = {0};
    const int VENT = 4096;
    std::vector<float> buf(VENT * 2);
    int ventanas = 0;
    // Frecuencias por clase de altura en las octavas audibles de la música (A2..A6).
    for (double pos = dur * 0.1; pos < dur * 0.95 && ventanas < 220; pos += 2.0) {
        dec.IrA(pos);
        UINT32 leidos = dec.Leer(buf.data(), VENT);
        if (leidos < VENT) continue;
        // Mezcla a mono
        static thread_local std::vector<double> mono;
        mono.resize(VENT);
        for (int i = 0; i < VENT; i++) mono[i] = (buf[i * 2] + buf[i * 2 + 1]) * 0.5;
        // Goertzel por cada nota de 3 octavas (110 Hz a 1760 Hz aprox.)
        for (int semitono = 0; semitono < 12; semitono++) {
            for (int oct = 0; oct < 4; oct++) {
                double freq = 110.0 * pow(2.0, semitono / 12.0 + oct);
                if (freq >= 24000) continue;
                double w = 2.0 * 3.14159265358979323846 * freq / 48000.0;
                double coef = 2.0 * cos(w);
                double s0 = 0, s1 = 0, s2 = 0;
                for (int i = 0; i < VENT; i++) {
                    s0 = mono[i] + coef * s1 - s2;
                    s2 = s1; s1 = s0;
                }
                double pot = s1 * s1 + s2 * s2 - coef * s1 * s2;
                croma[semitono] += pot / (1.0 + oct); // menos peso a las octavas altas
            }
        }
        ventanas++;
    }
    dec.Cerrar();
    if (ventanas < 10) return L"";

    // Mejor correlación contra los 24 perfiles (12 mayores + 12 menores).
    double mejor = -2; int mejorClase = 0; bool mejorMayor = true;
    for (int raiz = 0; raiz < 12; raiz++) {
        double rotMayor[12], rotMenor[12];
        for (int i = 0; i < 12; i++) {
            rotMayor[i] = MAYOR[(i + 12 - raiz) % 12];
            rotMenor[i] = MENOR[(i + 12 - raiz) % 12];
        }
        double cMa = Correlacion(croma, rotMayor);
        double cMe = Correlacion(croma, rotMenor);
        if (cMa > mejor) { mejor = cMa; mejorClase = raiz; mejorMayor = true; }
        if (cMe > mejor) { mejor = cMe; mejorClase = raiz; mejorMayor = false; }
    }
    if (mejor < 0.3) return L"";
    int num = CamelotNum(mejorClase, mejorMayor);
    std::wstring t = NOMBRES[mejorClase];
    t += mejorMayor ? L" mayor (" : L" menor (";
    t += std::to_wstring(num) + (mejorMayor ? L"B)" : L"A)");
    return t;
}

std::wstring Combinaciones(const std::wstring& tonoTexto) {
    // Espera "... (8A)" o "... (12B)".
    size_t a = tonoTexto.find(L'(');
    size_t b = tonoTexto.find(L')', a == std::wstring::npos ? 0 : a);
    if (a == std::wstring::npos || b == std::wstring::npos || b - a < 3) return L"";
    std::wstring cod = tonoTexto.substr(a + 1, b - a - 1);
    wchar_t letra = cod.back();
    if (letra != L'A' && letra != L'B') return L"";
    int num = _wtoi(cod.substr(0, cod.size() - 1).c_str());
    if (num < 1 || num > 12) return L"";
    wchar_t otra = letra == L'A' ? L'B' : L'A';
    int abajo = num == 1 ? 12 : num - 1;
    int arriba = num == 12 ? 1 : num + 1;
    return std::to_wstring(num) + letra + L" (el mismo), " +
           std::to_wstring(abajo) + letra + L", " + std::to_wstring(arriba) + letra +
           L" y " + std::to_wstring(num) + otra;
}

} // namespace tono
