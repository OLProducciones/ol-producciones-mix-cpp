// Ol Producciones Mix (C++) - efectos y tempo por plato (M3).
// Todo hecho desde cero, sin copiar código de otros programas.
// Creado por Osvaldo Luis Ortiz Martínez.
#pragma once
#include <cstdint>

namespace audio { class Decodificador; }

namespace fx {

// Cadena de efectos de un plato: tempo (con o sin keylock), quita-voz,
// ecualizador de 3 bandas, flanger, reverb y eco. Estéreo 48 kHz float.
// Se usa solo desde el hilo de audio; la configuración se cambia con
// funciones atómicas sencillas (volátiles) desde el hilo de la interfaz.
class CadenaFx {
public:
    CadenaFx();
    ~CadenaFx();
    void Reiniciar();                       // al cargar otra canción

    // Configuración (seguras de llamar desde la interfaz).
    void PonerTempo(double t);              // 0.8 a 1.25
    double Tempo() const { return tempoCfg; }
    void PonerKeylock(bool k) { keylock = k; }
    bool Keylock() const { return keylock; }
    void PonerVoz(int modo);                // 0 completa, 1 sin voz, 2 solo voz
    int Voz() const { return vozModo; }
    void PonerEqDb(int banda, int db);      // banda 0 graves, 1 medios, 2 agudos; -12..12
    int EqDb(int banda) const { return eqDb[banda]; }
    void PonerFlanger(bool a) { flanger = a; }
    bool Flanger() const { return flanger; }
    void PonerReverb(bool a) { reverb = a; }
    bool Reverb() const { return reverb; }
    void PonerEco(bool a) { eco = a; }
    bool Eco() const { return eco; }
    void PonerFreno(bool f) { freno = f; }  // mantener N: tornamesa frenándose
    bool Freno() const { return freno; }

    // Llena dst con frames ya procesados, sacando del decodificador al ritmo del tempo.
    // Devuelve frames producidos (0 = se acabó la canción).
    uint32_t Leer(audio::Decodificador* dec, float* dst, uint32_t frames);

private:
    // configuración (escritas por la interfaz, leídas por el hilo de audio)
    volatile double tempoCfg;
    volatile bool keylock, flanger, reverb, eco, freno;
    volatile int vozModo;
    volatile int eqDb[3];
    double tempoEfec;                       // suavizado para el freno
    int modoTempo;                          // 0 directo, 1 remuestreo, 2 sola

    // remuestro por interpolación lineal (tempo sin keylock)
    float* remBuf; uint32_t remLen, remPos; double remFrac; bool remFin;

    // SOLA para keylock (master tempo)
    float* solaIn; uint32_t solaInLen, solaInPos; double solaAvance;
    float* solaPrev; bool solaTienePrev;
    float* solaOut; uint32_t solaOutLen, solaOutPos, solaOutCap;
    bool solaFin;

    // ecualizador: 3 biquads por canal
    double bq[3][5];                        // b0,b1,b2,a1,a2 por banda
    float bqEstado[3][2][4];                // [banda][canal][x1,x2,y1,y2]
    int eqAplicado[3];

    // flanger
    float* flaBuf; uint32_t flaLen, flaPos; double flaFase; bool flaSucio;
    // reverb
    float* revBuf[3]; uint32_t revLen[3], revPos[3];
    float* revApBuf; uint32_t revApLen, revApPos; bool revSucio;
    // eco
    float* ecoBuf; uint32_t ecoLen, ecoPos; bool ecoSucio;

    uint32_t Remuestrear(audio::Decodificador* dec, float* dst, uint32_t frames);
    uint32_t Sola(audio::Decodificador* dec, float* dst, uint32_t frames);
    void SolaLlenar(audio::Decodificador* dec);
    void SolaAsegurarSalida(uint32_t n);
    void AplicarEq(float* buf, uint32_t frames);
    void AplicarVoz(float* buf, uint32_t frames);
    void AplicarFlanger(float* buf, uint32_t frames);
    void AplicarReverb(float* buf, uint32_t frames);
    void AplicarEco(float* buf, uint32_t frames);
    void CalcularBiquad(int banda, int db);
};

} // namespace fx
