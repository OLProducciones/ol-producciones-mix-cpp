// Ol Producciones Mix (C++) - efectos y tempo por plato (M3).
// Creado por Osvaldo Luis Ortiz Martínez.
#define _USE_MATH_DEFINES
#include "fx.h"
#include "decodificador.h"
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace fx {

static const int CANALES = 2;
static const int SR = 48000;
static const int SOLA_FRAME = (int)(SR * 0.04);   // 40 ms
static const int SOLA_HOP = SOLA_FRAME / 2;
static const int SOLA_BUSQUEDA = (int)(SR * 0.012);

CadenaFx::CadenaFx() {
    tempoCfg = 1.0; tempoEfec = 1.0; modoTempo = 0;
    keylock = false; flanger = false; reverb = false; eco = false; freno = false;
    vozModo = 0;
    for (int b = 0; b < 3; b++) { eqDb[b] = 0; eqAplicado[b] = 0; CalcularBiquad(b, 0); }
    memset(bqEstado, 0, sizeof(bqEstado));

    remLen = 0; remPos = 0; remFrac = 0; remFin = false;
    remBuf = (float*)malloc(sizeof(float) * 16384 * CANALES);

    solaInLen = 0; solaInPos = 0; solaAvance = 0; solaTienePrev = false;
    solaOutLen = 0; solaOutPos = 0; solaOutCap = (uint32_t)(SOLA_HOP * 4);
    solaFin = false;
    solaIn = (float*)calloc((size_t)(SOLA_FRAME * 2 + SOLA_BUSQUEDA * 2 + SOLA_HOP * 4 + 16384) * CANALES, sizeof(float));
    solaPrev = (float*)calloc(SOLA_FRAME * CANALES, sizeof(float));
    solaOut = (float*)calloc(solaOutCap * CANALES, sizeof(float));

    flaLen = (uint32_t)(0.012 * SR) * CANALES; if (flaLen < 2) flaLen = 2;
    flaPos = 0; flaFase = 0; flaSucio = false;
    flaBuf = (float*)calloc(flaLen, sizeof(float));

    int base = (int)(0.04 * SR);
    for (int c = 0; c < 3; c++) {
        int l = c == 0 ? base : (c == 1 ? (int)(base * 1.25) : (int)(base * 1.38));
        revLen[c] = (uint32_t)(l < 1 ? 1 : l); revPos[c] = 0;
        revBuf[c] = (float*)calloc(revLen[c], sizeof(float));
    }
    revApLen = (uint32_t)((int)(base * 0.37) < 1 ? 1 : (int)(base * 0.37));
    revApPos = 0; revSucio = false;
    revApBuf = (float*)calloc(revApLen, sizeof(float));

    ecoLen = (uint32_t)(0.32 * SR) * CANALES; if (ecoLen < 2) ecoLen = 2;
    ecoPos = 0; ecoSucio = false;
    ecoBuf = (float*)calloc(ecoLen, sizeof(float));
}

CadenaFx::~CadenaFx() {
    free(remBuf); free(solaIn); free(solaPrev); free(solaOut);
    free(flaBuf);
    for (int c = 0; c < 3; c++) free(revBuf[c]);
    free(revApBuf); free(ecoBuf);
}

void CadenaFx::Reiniciar() {
    remLen = 0; remPos = 0; remFrac = 0; remFin = false;
    solaInLen = 0; solaInPos = 0; solaAvance = 0; solaTienePrev = false;
    solaOutLen = 0; solaOutPos = 0; solaFin = false;
    memset(solaPrev, 0, sizeof(float) * SOLA_FRAME * CANALES);
    memset(flaBuf, 0, sizeof(float) * flaLen); flaFase = 0; flaSucio = false;
    for (int c = 0; c < 3; c++) { memset(revBuf[c], 0, sizeof(float) * revLen[c]); revPos[c] = 0; }
    memset(revApBuf, 0, sizeof(float) * revApLen); revApPos = 0; revSucio = false;
    memset(ecoBuf, 0, sizeof(float) * ecoLen); ecoPos = 0; ecoSucio = false;
    memset(bqEstado, 0, sizeof(bqEstado));
    tempoEfec = tempoCfg;
    modoTempo = 0;
}

void CadenaFx::PonerTempo(double t) {
    if (t < 0.8) t = 0.8; else if (t > 1.25) t = 1.25;
    tempoCfg = t;
}

void CadenaFx::PonerVoz(int modo) {
    if (modo < 0) modo = 0; else if (modo > 2) modo = 2;
    vozModo = modo;
}

void CadenaFx::PonerEqDb(int banda, int db) {
    if (banda < 0 || banda > 2) return;
    if (db < -12) db = -12; else if (db > 12) db = 12;
    eqDb[banda] = db;
}

// Filtros RBJ: estante de graves 105 Hz, campana 1 kHz, estante de agudos 8 kHz.
void CadenaFx::CalcularBiquad(int banda, int db) {
    double A = pow(10.0, db / 40.0);
    double w0, alpha, b0, b1, b2, a0, a1, a2;
    if (banda == 1) {
        w0 = 2 * M_PI * 1000.0 / SR;
        alpha = sin(w0) / (2 * 0.9);
        double cw = cos(w0);
        b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
        a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
    } else {
        double f = banda == 0 ? 105.0 : 8000.0;
        w0 = 2 * M_PI * f / SR;
        double cw = cos(w0);
        alpha = sin(w0) / 2 * sqrt(2.0);
        double ap1 = A + 1, am1 = A - 1;
        double dosAa = 2 * sqrt(A) * alpha;
        if (banda == 0) {
            b0 = A * (ap1 - am1 * cw + dosAa); b1 = 2 * A * (am1 - ap1 * cw); b2 = A * (ap1 - am1 * cw - dosAa);
            a0 = ap1 + am1 * cw + dosAa; a1 = -2 * (am1 + ap1 * cw); a2 = ap1 + am1 * cw - dosAa;
        } else {
            b0 = A * (ap1 + am1 * cw + dosAa); b1 = -2 * A * (am1 + ap1 * cw); b2 = A * (ap1 + am1 * cw - dosAa);
            a0 = ap1 - am1 * cw + dosAa; a1 = 2 * (am1 - ap1 * cw); a2 = ap1 - am1 * cw - dosAa;
        }
    }
    bq[banda][0] = b0 / a0; bq[banda][1] = b1 / a0; bq[banda][2] = b2 / a0;
    bq[banda][3] = a1 / a0; bq[banda][4] = a2 / a0;
}

void CadenaFx::AplicarEq(float* buf, uint32_t frames) {
    for (int b = 0; b < 3; b++) {
        int db = eqDb[b];
        if (db == 0 && eqAplicado[b] == 0) continue;
        if (db != eqAplicado[b]) { CalcularBiquad(b, db); eqAplicado[b] = db; }
        double b0 = bq[b][0], b1 = bq[b][1], b2 = bq[b][2], a1 = bq[b][3], a2 = bq[b][4];
        for (int c = 0; c < CANALES; c++) {
            float* e = bqEstado[b][c];
            float x1 = e[0], x2 = e[1], y1 = e[2], y2 = e[3];
            for (uint32_t f = 0; f < frames; f++) {
                float x = buf[f * CANALES + c];
                double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = x; y2 = y1; y1 = (float)y;
                buf[f * CANALES + c] = (float)y;
            }
            e[0] = x1; e[1] = x2; e[2] = y1; e[3] = y2;
        }
    }
}

// Quita-voz por centro/lados, como el modo karaoke del Mix de siempre.
void CadenaFx::AplicarVoz(float* buf, uint32_t frames) {
    int modo = vozModo;
    if (modo == 0) return;
    for (uint32_t f = 0; f < frames; f++) {
        float l = buf[f * 2], r = buf[f * 2 + 1];
        float centro = (l + r) * 0.5f;
        float lado = (l - r) * 0.5f;
        if (modo == 1) {
            float c = centro * 0.15f;
            buf[f * 2] = lado + c;
            buf[f * 2 + 1] = -lado + c;
        } else {
            buf[f * 2] = centro;
            buf[f * 2 + 1] = centro;
        }
    }
}

void CadenaFx::AplicarFlanger(float* buf, uint32_t frames) {
    if (!flanger) {
        if (flaSucio) { memset(flaBuf, 0, sizeof(float) * flaLen); flaSucio = false; }
        return;
    }
    flaSucio = true;
    const double pasoLfo = 2 * M_PI * 0.6 / SR;
    uint32_t total = frames * CANALES;
    for (uint32_t i = 0; i < total; i++) {
        flaFase += pasoLfo;
        if (flaFase > 2 * M_PI) flaFase -= 2 * M_PI;
        float lfo = (float)((sin(flaFase) + 1.0) * 0.5);
        uint32_t retardo = 1 + (uint32_t)(lfo * 0.4f * (flaLen - 2));
        int64_t atras = (int64_t)flaPos - retardo;
        if (atras < 0) atras += flaLen;
        float e = flaBuf[atras];
        float x = buf[i];
        flaBuf[flaPos] = x + e * 0.6f;
        float y = x + e * 0.6f;
        if (y > 1.f) y = 1.f; else if (y < -1.f) y = -1.f;
        buf[i] = y;
        flaPos = (flaPos + 1) % flaLen;
    }
}

void CadenaFx::AplicarReverb(float* buf, uint32_t frames) {
    if (!reverb) {
        if (revSucio) {
            for (int c = 0; c < 3; c++) { memset(revBuf[c], 0, sizeof(float) * revLen[c]); revPos[c] = 0; }
            memset(revApBuf, 0, sizeof(float) * revApLen); revApPos = 0;
            revSucio = false;
        }
        return;
    }
    revSucio = true;
    const float cfb = 0.72f, ag = 0.5f, rmix = 0.45f;
    uint32_t total = frames * CANALES;
    for (uint32_t i = 0; i < total; i++) {
        float x = buf[i];
        float r = 0;
        for (int k = 0; k < 3; k++) {
            float cv = revBuf[k][revPos[k]];
            revBuf[k][revPos[k]] = x + cv * cfb;
            revPos[k] = (revPos[k] + 1) % revLen[k];
            r += cv;
        }
        r /= 3.f;
        float av = revApBuf[revApPos];
        revApBuf[revApPos] = r + av * ag;
        revApPos = (revApPos + 1) % revApLen;
        float rev = av - ag * r;
        float y = x * (1 - rmix) + (x + rev) * rmix;
        if (y > 1.f) y = 1.f; else if (y < -1.f) y = -1.f;
        buf[i] = y;
    }
}

// Eco claro: un rebote cada tercio de segundo, como el Shift 2 del Mix de siempre.
void CadenaFx::AplicarEco(float* buf, uint32_t frames) {
    if (!eco) {
        if (ecoSucio) { memset(ecoBuf, 0, sizeof(float) * ecoLen); ecoSucio = false; }
        return;
    }
    ecoSucio = true;
    for (uint32_t f = 0; f < frames * CANALES; f++) {
        float e = ecoBuf[ecoPos];
        float x = buf[f];
        ecoBuf[ecoPos] = x + e * 0.55f;
        float y = x + e * 0.75f;
        if (y > 1.f) y = 1.f; else if (y < -1.f) y = -1.f;
        buf[f] = y;
        ecoPos = (ecoPos + 1) % ecoLen;
    }
}

// Remuestro lineal: tempo sin keylock (el tono cambia, como tornamesa).
uint32_t CadenaFx::Remuestrear(audio::Decodificador* dec, float* dst, uint32_t frames) {
    double paso = tempoEfec;
    uint32_t hechos = 0;
    while (hechos < frames) {
        // Asegura al menos 2 frames de entrada disponibles.
        while (remLen - remPos < 2 && !remFin) {
            // compacta
            uint32_t quedan = remLen - remPos;
            if (remPos > 0 && quedan > 0)
                memmove(remBuf, remBuf + (size_t)remPos * CANALES, (size_t)quedan * CANALES * sizeof(float));
            remLen = quedan; remPos = 0;
            uint32_t leidos = dec->Leer(remBuf + (size_t)remLen * CANALES, 4096);
            if (leidos == 0) { remFin = true; break; }
            remLen += leidos;
        }
        if (remLen - remPos < 2) {
            // fin: saca lo que quede como silencio detrás del último frame
            if (remLen - remPos == 1 && hechos < frames) {
                dst[hechos * 2] = remBuf[remPos * 2];
                dst[hechos * 2 + 1] = remBuf[remPos * 2 + 1];
                hechos++; remPos++;
            }
            break;
        }
        float* p0 = remBuf + (size_t)remPos * CANALES;
        float* p1 = p0 + CANALES;
        float t = (float)remFrac;
        dst[hechos * 2] = p0[0] + (p1[0] - p0[0]) * t;
        dst[hechos * 2 + 1] = p0[1] + (p1[1] - p0[1]) * t;
        hechos++;
        remFrac += paso;
        while (remFrac >= 1.0) { remFrac -= 1.0; remPos++; }
    }
    return hechos;
}

// SOLA (overlap-add sincronizado): tempo con keylock, el tono no cambia.
void CadenaFx::SolaLlenar(audio::Decodificador* dec) {
    if (solaInPos > 0) {
        uint32_t quedan = solaInLen - solaInPos;
        if (quedan > 0)
            memmove(solaIn, solaIn + (size_t)solaInPos * CANALES, (size_t)quedan * CANALES * sizeof(float));
        solaInLen = quedan; solaInPos = 0;
    }
    uint32_t cap = (uint32_t)((SOLA_FRAME * 2 + SOLA_BUSQUEDA * 2 + SOLA_HOP * 4 + 16384));
    while (cap - solaInLen >= 4096 && !solaFin) {
        uint32_t n = dec->Leer(solaIn + (size_t)solaInLen * CANALES, 4096);
        if (n == 0) { solaFin = true; break; }
        solaInLen += n;
    }
}

void CadenaFx::SolaAsegurarSalida(uint32_t n) {
    if ((solaOutLen + n) * CANALES > solaOutCap * CANALES) {
        uint32_t nuevaCap = (solaOutLen + n) * 2;
        float* nuevo = (float*)calloc(nuevaCap * CANALES, sizeof(float));
        if (solaOutLen - solaOutPos > 0)
            memcpy(nuevo, solaOut + (size_t)solaOutPos * CANALES, (solaOutLen - solaOutPos) * CANALES * sizeof(float));
        solaOutLen -= solaOutPos; solaOutPos = 0;
        free(solaOut); solaOut = nuevo; solaOutCap = nuevaCap;
    }
}

uint32_t CadenaFx::Sola(audio::Decodificador* dec, float* dst, uint32_t frames) {
    while (solaOutLen - solaOutPos < frames) {
        double tempo = tempoEfec;
        if (tempo < 0.5) tempo = 0.5; else if (tempo > 2.0) tempo = 2.0;
        uint32_t necesario = (uint32_t)(SOLA_FRAME + SOLA_BUSQUEDA + (int)(SOLA_HOP * tempo) + 1);
        while (solaInLen - solaInPos < necesario && !solaFin) SolaLlenar(dec);
        uint32_t disp = solaInLen - solaInPos;
        if (disp == 0) break;
        if (disp < (uint32_t)SOLA_FRAME) {
            // final de la canción: saca lo que queda tal cual
            SolaAsegurarSalida(disp);
            memcpy(solaOut + (size_t)solaOutLen * CANALES, solaIn + (size_t)solaInPos * CANALES, disp * CANALES * sizeof(float));
            solaOutLen += disp; solaInPos += disp;
            continue;
        }
        int kMin = -(int)(SOLA_BUSQUEDA < solaInPos ? SOLA_BUSQUEDA : solaInPos);
        int mejorK = 0;
        if (solaTienePrev) {
            double mejor = -1e300;
            for (int k = kMin; k <= SOLA_BUSQUEDA; k += 2) {
                double corr = 0;
                int baseIn = ((int)solaInPos + k) * CANALES;
                for (int i = 0; i < SOLA_HOP; i += 4)
                    corr += solaIn[baseIn + i * CANALES] * solaPrev[(SOLA_HOP + i) * CANALES];
                if (corr > mejor) { mejor = corr; mejorK = k; }
            }
        }
        uint32_t segBase = ((uint32_t)((int)solaInPos + mejorK));
        SolaAsegurarSalida(SOLA_HOP);
        for (int i = 0; i < SOLA_HOP; i++) {
            double t = (double)i / SOLA_HOP;
            for (int c = 0; c < CANALES; c++) {
                float s2 = solaIn[((size_t)segBase + i) * CANALES + c];
                float p = solaTienePrev ? solaPrev[(SOLA_HOP + i) * CANALES + c] : 0.f;
                solaOut[((size_t)solaOutLen + i) * CANALES + c] = (float)(p * (1 - t) + s2 * t);
            }
        }
        solaOutLen += SOLA_HOP;
        memcpy(solaPrev, solaIn + (size_t)segBase * CANALES, SOLA_FRAME * CANALES * sizeof(float));
        solaTienePrev = true;
        solaAvance += SOLA_HOP * tempo;
        uint32_t adv = (uint32_t)solaAvance;
        solaAvance -= adv;
        solaInPos += adv;
        if (solaInLen - solaInPos == 0 && solaFin) break;
    }
    uint32_t hay = solaOutLen - solaOutPos;
    uint32_t n = hay < frames ? hay : frames;
    if (n > 0) {
        memcpy(dst, solaOut + (size_t)solaOutPos * CANALES, n * CANALES * sizeof(float));
        solaOutPos += n;
        if (solaOutPos == solaOutLen) { solaOutPos = 0; solaOutLen = 0; }
    }
    return n;
}

uint32_t CadenaFx::Leer(audio::Decodificador* dec, float* dst, uint32_t frames) {
    // Suaviza el tempo para el freno de tornamesa (baja o sube en ~0.7 s).
    double objetivo = freno ? 0.0 : (double)tempoCfg;
    double pasoSuave = (double)frames / SR * 1.6;
    if (tempoEfec < objetivo) { tempoEfec += pasoSuave; if (tempoEfec > objetivo) tempoEfec = objetivo; }
    else if (tempoEfec > objetivo) { tempoEfec -= pasoSuave; if (tempoEfec < objetivo) tempoEfec = objetivo; }

    if (tempoEfec < 0.02) {
        memset(dst, 0, frames * CANALES * sizeof(float));
        return frames;                       // frenado del todo: silencio sin avanzar
    }

    uint32_t n;
    bool llave = keylock;
    double t = tempoEfec;
    int modo = (t < 0.995 || t > 1.005) ? (llave ? 2 : 1) : 0;
    if (modo != modoTempo) {
        // Al cambiar de modo, el otro camino tenía audio viejo guardado: se bota.
        if (modo != 2) { solaInLen = 0; solaInPos = 0; solaAvance = 0; solaTienePrev = false; solaOutLen = 0; solaOutPos = 0; solaFin = false; }
        if (modo != 1) { remLen = 0; remPos = 0; remFrac = 0; remFin = false; }
        modoTempo = modo;
    }
    if (modo == 2) {
        n = Sola(dec, dst, frames);
    } else if (modo == 1) {
        n = Remuestrear(dec, dst, frames);
    } else {
        n = dec->Leer(dst, frames);
    }
    if (n == 0) return 0;

    AplicarVoz(dst, n);
    AplicarEq(dst, n);
    AplicarFlanger(dst, n);
    AplicarReverb(dst, n);
    AplicarEco(dst, n);
    return n;
}

} // namespace fx
