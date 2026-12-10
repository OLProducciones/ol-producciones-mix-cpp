#include "audio.h"
#include "decodificador.h"
#include "fx.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <algorithm>
#include <cstring>

#pragma comment(lib, "ole32")

namespace audio {

static const int NUM_PLATOS = 4;
static const int CANALES = 2;
static const int MUESTREO = 48000;

// Decodificador de un archivo a float32 estéreo 48 kHz con Media Foundation.


static IMMDeviceEnumerator* g_enum = nullptr;
// Preescucha (C): segundo dispositivo de salida (audífonos). Suena solo lo
// marcado con preescucha; no sale por el máster ni entra a la grabación.
static IMMDevice* g_cueDev = nullptr;
static IAudioClient* g_cueCli = nullptr;
static IAudioRenderClient* g_cueRender = nullptr;
static HANDLE g_cueEvento = nullptr;
static HANDLE g_cueHilo = nullptr;
static volatile bool g_cueVivo = false;
static UINT32 g_cueFramesBuffer = 0;
static IMMDevice* g_dev = nullptr;
static IAudioClient* g_cli = nullptr;
static IAudioRenderClient* g_render = nullptr;
// Micrófono en vivo
static IAudioClient* g_micCli = nullptr;
static IAudioCaptureClient* g_micCap = nullptr;
static volatile bool g_micOn = false;
static float g_micVol = 1.0f;
static float g_master = 1.0f;
static UINT32 g_micCan = 2;
// Eco del micrófono: línea de retardo propia con realimentación
static bool g_micEco = false;
static float* g_ecoBuf = nullptr;
static UINT32 g_ecoPos = 0;
static const UINT32 ECO_FRAMES = 48000 * 35 / 100;  // 0.35 s
static const float ECO_VOL = 0.4f, ECO_REAL = 0.35f;
// Eco claro de las canciones (Shift 2): se aplica a los platos nuevos y actuales.
static bool g_ecoMusica = false;
// Grabación de la mezcla
static FILE* g_grab = nullptr;
static UINT32 g_grabFrames = 0;
static HANDLE g_evento = nullptr;
static HANDLE g_hilo = nullptr;
static volatile bool g_vivo = false;
static UINT32 g_framesBuffer = 0;
static bool g_mfOk = false;

static std::mutex g_mutex;
static Plato g_platos[NUM_PLATOS];
static Eventos g_ev;

struct Suelto { Decodificador* dec; float vol; int id; bool lazo; };
static std::vector<Suelto> g_sueltos;

static void AplicarPasoFundido(Plato& p) {
    if (p.volPaso == 0.f) { p.volActual = p.volObjetivo; return; }
    float antes = p.volActual;
    p.volActual += p.volPaso;
    if ((p.volPaso > 0 && p.volActual >= p.volObjetivo) ||
        (p.volPaso < 0 && p.volActual <= p.volObjetivo)) {
        p.volActual = p.volObjetivo;
        p.volPaso = 0.f;
    }
    (void)antes;
}

// Mezcla los platos del bus indicado (cue=false máster, cue=true preescucha) en out.
// Llamar con g_mutex tomado, desde el hilo de audio que corresponda.
static void MezclarPlatosEn(float* out, UINT32 libres, float* tmp, bool cue) {
    for (int i = 0; i < NUM_PLATOS; i++) {
Plato& p = g_platos[i];
if (p.preescucha != cue) continue;
        if (!p.sonando || p.pausado || !p.decodificador) { p.volActual = 0; continue; }
        Decodificador* dec = (Decodificador*)p.decodificador;
        fx::CadenaFx* efectos = (fx::CadenaFx*)p.efectos;
        UINT32 quedan = libres;
        float* dest = out;
        while (quedan > 0) {
            if (p.lazoActivo && p.lazoFinSeg > p.lazoInicioSeg && p.posSeg >= p.lazoFinSeg - 0.001) {
                dec->IrA(p.lazoInicioSeg);
                p.posSeg = p.lazoInicioSeg;
            }
            UINT32 pedir = quedan > 8192 ? 8192 : quedan;
            if (p.lazoActivo && p.lazoFinSeg > p.lazoInicioSeg) {
                UINT32 hastaLazo = (UINT32)((p.lazoFinSeg - p.posSeg) * MUESTREO);
                if (hastaLazo < pedir) pedir = hastaLazo > 0 ? hastaLazo : 1;
            }
            UINT32 leidos = efectos ? efectos->Leer(dec, tmp, pedir) : dec->Leer(tmp, pedir);
            if (leidos == 0) {
                if (p.lazoActivo && p.lazoFinSeg > p.lazoInicioSeg) {
                    dec->IrA(p.lazoInicioSeg);
                    p.posSeg = p.lazoInicioSeg;
                    continue;
                }
                p.sonando = false;
                p.posSeg = p.cueSeg;
                p.volActual = 0;
                if (g_ev.termino) {
                    int idx = i;
                    // El aviso se manda al hilo de la interfaz.
                    PostMessageW(FindWindowW(L"OLMIX_VENTANA", nullptr),
                                 WM_APP + 10, (WPARAM)idx, 0);
                }
                break;
            }
            for (UINT32 f = 0; f < leidos; f++) {
                float v = p.volActual;
                dest[f * 2] += tmp[f * 2] * v;
                dest[f * 2 + 1] += tmp[f * 2 + 1] * v;
                AplicarPasoFundido(p);
                p.posSeg += 1.0 / MUESTREO;
            }
            dest += (size_t)leidos * CANALES;
            quedan -= leidos;
        }
    }
}

static DWORD WINAPI HiloAudio(LPVOID) {
    // MMCSS para latencia estable.
    DWORD indice = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &indice);
    float* tmp = new float[8192 * CANALES];
    while (g_vivo) {
        WaitForSingleObject(g_evento, 500);
        if (!g_vivo) break;
        UINT32 pad = 0;
        if (FAILED(g_cli->GetCurrentPadding(&pad))) continue;
        UINT32 libres = g_framesBuffer - pad;
        if (!libres) continue;
        BYTE* datos = nullptr;
        if (FAILED(g_render->GetBuffer(libres, &datos))) continue;
        float* out = (float*)datos;
        memset(out, 0, libres * CANALES * sizeof(float));

        {
            std::lock_guard<std::mutex> lk(g_mutex);
            MezclarPlatosEn(out, libres, tmp, false);
            // Sonidos sueltos (campanita, etc.)
            for (auto it = g_sueltos.begin(); it != g_sueltos.end();) {
                UINT32 leidos = it->dec->Leer(tmp, libres > 8192 ? 8192 : libres);
                for (UINT32 f = 0; f < leidos; f++) {
                    out[f * 2] += tmp[f * 2] * it->vol;
                    out[f * 2 + 1] += tmp[f * 2 + 1] * it->vol;
                }
                if (it->lazo && it->dec->fin) { it->dec->IrA(0); it->dec->fin = false; leidos = 1; }
                if (leidos == 0 || it->dec->fin) { delete it->dec; it = g_sueltos.erase(it); }
                else ++it;
            }
        }
        // Micrófono en vivo
        if (g_micOn && g_micCap) {
            UINT32 paq = 0;
            while (SUCCEEDED(g_micCap->GetNextPacketSize(&paq)) && paq > 0) {
                BYTE* mb = nullptr; UINT32 frames = 0; DWORD flags = 0;
                if (FAILED(g_micCap->GetBuffer(&mb, &frames, &flags, nullptr, nullptr))) break;
                float* mf = (float*)mb;
                UINT32 hasta = frames < libres ? frames : libres;
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && mb) {
                    for (UINT32 f = 0; f < hasta; f++) {
                        float m = (g_micCan >= 2) ? (mf[f * g_micCan] + mf[f * g_micCan + 1]) * 0.5f : mf[f * g_micCan];
                        if (g_micEco) {
                            if (!g_ecoBuf) { g_ecoBuf = new float[ECO_FRAMES](); g_ecoPos = 0; }
                            float eco = g_ecoBuf[g_ecoPos];
                            float entrada = m + eco * ECO_REAL;
                            g_ecoBuf[g_ecoPos] = entrada;
                            g_ecoPos = (g_ecoPos + 1) % ECO_FRAMES;
                            m += eco * ECO_VOL;
                        }
                        out[f * 2] += m * g_micVol;
                        out[f * 2 + 1] += m * g_micVol;
                    }
                }
                g_micCap->ReleaseBuffer(frames);
            }
        }
        if (g_master != 1.0f) for (UINT32 f = 0; f < libres * CANALES; f++) out[f] *= g_master;
        // Saturación suave.
        for (UINT32 f = 0; f < libres * CANALES; f++) {
            if (out[f] > 1.f) out[f] = 1.f;
            if (out[f] < -1.f) out[f] = -1.f;
        }
        if (g_grab) {
            short* pcm = new short[libres * CANALES];
            for (UINT32 f = 0; f < libres * CANALES; f++) {
                float v = out[f];
                if (v > 1.f) v = 1.f; else if (v < -1.f) v = -1.f;
                pcm[f] = (short)(v * 32767.f);
            }
            fwrite(pcm, 2, libres * CANALES, g_grab);
            g_grabFrames += libres;
            delete[] pcm;
        }
        g_render->ReleaseBuffer(libres, 0);
    }
    delete[] tmp;
    if (mm) AvRevertMmThreadCharacteristics(mm);
    return 0;
}

// Estimación de BPM propia: envolvente de energía y autocorrelación (60-180 BPM).
double EstimarBpm(const std::wstring& ruta) {
    Decodificador dec;
    std::wstring err;
    if (!dec.Abrir(ruta, err)) return 0;
    // Envolvente: energía por bloques de 512 frames (~10.7 ms), hasta 60 s.
    const UINT32 BLOQ = 512;
    std::vector<float> env;
    float* buf = new float[BLOQ * CANALES];
    double dur = dec.Duracion();
    double limite = dur > 90 ? 60 : dur;  // salta intros raras: analiza desde el segundo 15 si es larga
    if (dur > 90) dec.IrA(15);
    while ((double)env.size() * BLOQ / MUESTREO < limite) {
        UINT32 n = dec.Leer(buf, BLOQ);
        if (n == 0) break;
        double e = 0;
        for (UINT32 i = 0; i < n * CANALES; i++) e += buf[i] * buf[i];
        env.push_back((float)std::sqrt(e / (n * CANALES)));
    }
    delete[] buf;
    size_t m = env.size();
    if (m < 400) return 0;
    // Novedad: subida de energía respecto al bloque anterior (solo lo positivo)
    std::vector<float> nov(m, 0.f);
    for (size_t i = 1; i < m; i++) { float d = env[i] - env[i-1]; nov[i] = d > 0 ? d : 0; }
    double media = 0; for (float v : nov) media += v; media /= m;
    // Autocorrelación: lag en bloques. BPM = 60*MUESTREO/(BLOQ*lag). 60 BPM -> lag 93.75, 180 -> 31.25
    double mejor = 0; int mejorLag = 0;
    for (int lag = 28; lag <= 100; lag++) {
        double corr = 0; int cnt = 0;
        for (size_t i = lag; i < m; i++) { corr += (nov[i] - media) * (nov[i - lag] - media); cnt++; }
        if (cnt > 0) corr /= cnt;
        // Preferencia suave por la zona de baile (90-140 BPM)
        double bpm = 60.0 * MUESTREO / (BLOQ * lag);
        double peso = 1.0 - 0.002 * (bpm - 120) * (bpm - 120) / 10.0;
        corr *= peso > 0.5 ? peso : 0.5;
        if (corr > mejor) { mejor = corr; mejorLag = lag; }
    }
    if (mejorLag == 0 || mejor <= 0) return 0;
    double bpm = 60.0 * MUESTREO / (BLOQ * mejorLag);
    if (bpm < 60) bpm *= 2; else if (bpm > 180) bpm /= 2;
    return std::floor(bpm * 10 + 0.5) / 10;
}

void PonerBpm(int i, double bpm) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    g_platos[i].bpm = bpm;
}

bool PrenderMic() {
    if (g_micOn) return true;
    if (!g_enum) return false;
    IMMDevice* dev = nullptr;
    if (FAILED(g_enum->GetDefaultAudioEndpoint(eCapture, eConsole, &dev))) return false;
    IAudioClient* cli = nullptr;
    WAVEFORMATEX* mez = nullptr;
    IAudioCaptureClient* cap = nullptr;
    bool ok = false;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&cli))) {
        if (SUCCEEDED(cli->GetMixFormat(&mez)) && mez && mez->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
            if (SUCCEEDED(cli->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 200000, 0, mez, nullptr))) {
                if (SUCCEEDED(cli->GetService(__uuidof(IAudioCaptureClient), (void**)&cap))) {
                    g_micCan = mez->nChannels;
                    if (SUCCEEDED(cli->Start())) ok = true;
                }
            }
        }
    }
    if (ok) {
        g_micCli = cli; g_micCap = cap; g_micOn = true;
    } else {
        if (cap) cap->Release();
        if (cli) cli->Release();
    }
    if (mez) CoTaskMemFree(mez);
    dev->Release();
    return ok;
}

void ApagarMic() {
    g_micOn = false;
    if (g_micCli) { g_micCli->Stop(); g_micCli->Release(); g_micCli = nullptr; }
    if (g_micCap) { g_micCap->Release(); g_micCap = nullptr; }
}

bool MicPrendido() { return g_micOn; }
void AlternarEcoMic() {
    g_micEco = !g_micEco;
    if (!g_micEco && g_ecoBuf) { memset(g_ecoBuf, 0, ECO_FRAMES * sizeof(float)); g_ecoPos = 0; }
}
bool EcoMicPrendido() { return g_micEco; }
void PonerVolumenMaster(int v) { if (v < 0) v = 0; if (v > 100) v = 100; g_master = v / 100.0f; }
int LeerVolumenMic() { return (int)(g_micVol * 100.0f + 0.5f); }
int LeerVolumenMaster() { return (int)(g_master * 100.0f + 0.5f); }
void PonerVolumenMic(int v) { if (v < 0) v = 0; if (v > 100) v = 100; g_micVol = v / 100.0f; }

static void CabeceraWav(FILE* f, UINT32 frames) {
    UINT32 datos = frames * CANALES * 2;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f);
    UINT32 riff = 36 + datos; fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    UINT32 tam = 16; fwrite(&tam, 4, 1, f);
    unsigned short fmt = 1, can = CANALES, bits = 16;
    UINT32 sr = 48000, byteRate = 48000 * CANALES * 2;
    unsigned short bloque = CANALES * 2;
    fwrite(&fmt, 2, 1, f); fwrite(&can, 2, 1, f);
    fwrite(&sr, 4, 1, f); fwrite(&byteRate, 4, 1, f);
    fwrite(&bloque, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&datos, 4, 1, f);
}

bool IniciarGrabacion(const std::wstring& ruta) {
    if (g_grab) return false;
    FILE* f = nullptr;
    if (_wfopen_s(&f, ruta.c_str(), L"wb") != 0 || !f) return false;
    CabeceraWav(f, 0);
    g_grabFrames = 0;
    g_grab = f;
    return true;
}

void PararGrabacion() {
    FILE* f = g_grab;
    g_grab = nullptr;
    if (f) {
        CabeceraWav(f, g_grabFrames);
        fclose(f);
    }
}

bool Grabando() { return g_grab != nullptr; }

bool MarcarLazoInicio(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado) return false;
    p.lazoInicioSeg = p.posSeg;
    p.lazoFinSeg = -1;
    p.lazoActivo = false;
    return true;
}

int MarcarLazoFin(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || p.lazoInicioSeg < 0) return 0;
    if (p.lazoActivo) {
        p.lazoActivo = false;
        p.lazoInicioSeg = -1;
        p.lazoFinSeg = -1;
        return 2;
    }
    if (p.posSeg <= p.lazoInicioSeg + 0.05) return 0; // el final tiene que ser después del inicio
    p.lazoFinSeg = p.posSeg;
    p.lazoActivo = true;
    return 1;
}

int LazoAuto(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || p.bpm <= 0) return -1;
    if (p.lazoActivo && p.lazoInicioSeg >= 0) {
        double tiempos = (p.lazoFinSeg - p.lazoInicioSeg) * p.bpm / 60.0;
        if (tiempos < 5.5) { p.lazoFinSeg = p.lazoInicioSeg + 8 * 60.0 / p.bpm; return 8; }
        if (tiempos < 12) { p.lazoFinSeg = p.lazoInicioSeg + 16 * 60.0 / p.bpm; return 16; }
        p.lazoActivo = false; p.lazoInicioSeg = -1; p.lazoFinSeg = -1;
        return 0;
    }
    p.lazoInicioSeg = p.posSeg;
    p.lazoFinSeg = p.posSeg + 4 * 60.0 / p.bpm;
    p.lazoActivo = true;
    return 4;
}

bool LazoMitad(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.lazoActivo || p.lazoFinSeg <= p.lazoInicioSeg) return false;
    double mitad = (p.lazoFinSeg - p.lazoInicioSeg) / 2.0;
    if (mitad < 0.05) return false;
    p.lazoFinSeg = p.lazoInicioSeg + mitad;
    return true;
}

bool LazoDoble(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.lazoActivo || p.lazoFinSeg <= p.lazoInicioSeg) return false;
    p.lazoFinSeg = p.lazoInicioSeg + (p.lazoFinSeg - p.lazoInicioSeg) * 2.0;
    if (p.duracionSeg > 0 && p.lazoFinSeg > p.duracionSeg) p.lazoFinSeg = p.duracionSeg;
    return true;
}

bool FijarHotCue(int i, int n) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || n < 0 || n > 7) return false;
    p.hotcues[n] = p.posSeg;
    return true;
}

double IrAHotCue(int i, int n) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || n < 0 || n > 7 || p.hotcues[n] < 0 || !p.decodificador) return -1;
    ((Decodificador*)p.decodificador)->IrA(p.hotcues[n]);
    p.posSeg = p.hotcues[n];
    return p.hotcues[n];
}

// C: 1 ahora suena en los audífonos, 2 volvió al máster, 0 no se pudo (sin
// audífonos aparte o plato vacío).
static bool AbrirCue();
int AlternarPreescucha(int i) {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        Plato& p = g_platos[i];
        if (!p.cargado) return 0;
        if (p.preescucha) { p.preescucha = false; return 2; }
    }
    if (!AbrirCue()) return 0;
    std::lock_guard<std::mutex> lk(g_mutex);
    g_platos[i].preescucha = true;
    return 1;
}

void PonerHotCues(int i, const double cues[8]) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (int n = 0; n < 8; n++) g_platos[i].hotcues[n] = cues[n];
}

bool EnUso() {
    if (g_grab) return true;
    std::lock_guard<std::mutex> lk(g_mutex);
    for (int i = 0; i < NUM_PLATOS; i++)
        if (g_platos[i].sonando && !g_platos[i].pausado) return true;
    return false;
}

static DWORD WINAPI HiloCue(LPVOID) {
    DWORD indice = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &indice);
    float* tmp = new float[8192 * CANALES];
    while (g_cueVivo) {
        WaitForSingleObject(g_cueEvento, 500);
        if (!g_cueVivo) break;
        UINT32 pad = 0;
        if (FAILED(g_cueCli->GetCurrentPadding(&pad))) continue;
        UINT32 libres = g_cueFramesBuffer - pad;
        if (!libres) continue;
        BYTE* datos = nullptr;
        if (FAILED(g_cueRender->GetBuffer(libres, &datos))) continue;
        float* out = (float*)datos;
        memset(out, 0, libres * CANALES * sizeof(float));
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            MezclarPlatosEn(out, libres, tmp, true);
        }
        for (UINT32 f = 0; f < libres * CANALES; f++) {
            if (out[f] > 1.f) out[f] = 1.f;
            if (out[f] < -1.f) out[f] = -1.f;
        }
        g_cueRender->ReleaseBuffer(libres, 0);
    }
    delete[] tmp;
    if (mm) AvRevertMmThreadCharacteristics(mm);
    return 0;
}

// Abre el segundo dispositivo de salida (el primero que no sea el máster).
static bool AbrirCue() {
    if (g_cueCli) return true;
    if (!g_enum) return false;
    IMMDeviceCollection* col = nullptr;
    if (FAILED(g_enum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return false;
    UINT n = 0; col->GetCount(&n);
    LPWSTR idMaster = nullptr;
    if (g_dev) g_dev->GetId(&idMaster);
    IMMDevice* elegido = nullptr;
    for (UINT k = 0; k < n && !elegido; k++) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(k, &d)) || !d) continue;
        LPWSTR id = nullptr;
        d->GetId(&id);
        bool esMaster = idMaster && id && wcscmp(id, idMaster) == 0;
        if (id) CoTaskMemFree(id);
        if (esMaster) { d->Release(); continue; }
        elegido = d;
    }
    if (idMaster) CoTaskMemFree(idMaster);
    col->Release();
    if (!elegido) return false;   // no hay audífonos aparte

    if (FAILED(elegido->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&g_cueCli))) { elegido->Release(); return false; }
    WAVEFORMATEXTENSIBLE fmt{};
    fmt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    fmt.Format.nChannels = CANALES;
    fmt.Format.nSamplesPerSec = MUESTREO;
    fmt.Format.wBitsPerSample = 32;
    fmt.Format.nBlockAlign = CANALES * 4;
    fmt.Format.nAvgBytesPerSec = MUESTREO * CANALES * 4;
    fmt.Format.cbSize = 22;
    fmt.Samples.wValidBitsPerSample = 32;
    fmt.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    fmt.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    HRESULT hr = g_cueCli->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                      AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                      600000, 0, (WAVEFORMATEX*)&fmt, nullptr);
    if (FAILED(hr)) { g_cueCli->Release(); g_cueCli = nullptr; elegido->Release(); return false; }
    g_cueEvento = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_cueCli->SetEventHandle(g_cueEvento);
    g_cueCli->GetBufferSize(&g_cueFramesBuffer);
    if (FAILED(g_cueCli->GetService(__uuidof(IAudioRenderClient), (void**)&g_cueRender))) {
        g_cueCli->Release(); g_cueCli = nullptr; elegido->Release(); return false;
    }
    g_cueDev = elegido;
    BYTE* datos = nullptr;
    if (SUCCEEDED(g_cueRender->GetBuffer(g_cueFramesBuffer, &datos))) {
        memset(datos, 0, g_cueFramesBuffer * CANALES * 4);
        g_cueRender->ReleaseBuffer(g_cueFramesBuffer, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    g_cueCli->Start();
    g_cueVivo = true;
    g_cueHilo = CreateThread(nullptr, 0, HiloCue, nullptr, 0, nullptr);
    return true;
}

bool Iniciar() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return false;
    hr = MFStartup(MF_VERSION);
    g_mfOk = SUCCEEDED(hr);
    if (!g_mfOk) return false;

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), (void**)&g_enum);
    if (FAILED(hr)) return false;
    hr = g_enum->GetDefaultAudioEndpoint(eRender, eConsole, &g_dev);
    if (FAILED(hr)) return false;
    hr = g_dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&g_cli);
    if (FAILED(hr)) return false;

    WAVEFORMATEXTENSIBLE fmt{};
    fmt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    fmt.Format.nChannels = CANALES;
    fmt.Format.nSamplesPerSec = MUESTREO;
    fmt.Format.wBitsPerSample = 32;
    fmt.Format.nBlockAlign = CANALES * 4;
    fmt.Format.nAvgBytesPerSec = MUESTREO * CANALES * 4;
    fmt.Format.cbSize = 22;
    fmt.Samples.wValidBitsPerSample = 32;
    fmt.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    fmt.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    // Buffer de ~60 ms: bajo para que los fundidos y paradas respondan rápido.
    hr = g_cli->Initialize(AUDCLNT_SHAREMODE_SHARED,
                           AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                           AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                           AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                           600000, 0, (WAVEFORMATEX*)&fmt, nullptr);
    if (FAILED(hr)) return false;
    g_evento = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_cli->SetEventHandle(g_evento);
    hr = g_cli->GetBufferSize(&g_framesBuffer);
    if (FAILED(hr)) return false;
    hr = g_cli->GetService(__uuidof(IAudioRenderClient), (void**)&g_render);
    if (FAILED(hr)) return false;

    // Prellenar y arrancar.
    BYTE* datos = nullptr;
    if (SUCCEEDED(g_render->GetBuffer(g_framesBuffer, &datos))) {
        memset(datos, 0, g_framesBuffer * CANALES * 4);
        g_render->ReleaseBuffer(g_framesBuffer, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    g_vivo = true;
    g_hilo = CreateThread(nullptr, 0, HiloAudio, nullptr, 0, nullptr);
    g_cli->Start();
    return true;
}

void Cerrar() {
    ApagarMic();
    PararGrabacion();
    g_vivo = false;
    if (g_evento) SetEvent(g_evento);
    if (g_hilo) { WaitForSingleObject(g_hilo, 2000); CloseHandle(g_hilo); g_hilo = nullptr; }
    if (g_cli) g_cli->Stop();
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (int i = 0; i < NUM_PLATOS; i++) {
            if (g_platos[i].decodificador) { delete (Decodificador*)g_platos[i].decodificador; }
            if (g_platos[i].efectos) { delete (fx::CadenaFx*)g_platos[i].efectos; }
            g_platos[i] = Plato();
        }
        for (auto& s : g_sueltos) delete s.dec;
        g_sueltos.clear();
    }
    if (g_render) g_render->Release();
    if (g_cli) g_cli->Release();
    if (g_dev) g_dev->Release();
    if (g_enum) g_enum->Release();
    if (g_evento) CloseHandle(g_evento);
    if (g_mfOk) MFShutdown();
}

bool Cargar(int i, const std::wstring& ruta, std::wstring& error) {
    if (i < 0 || i >= NUM_PLATOS) return false;
    Decodificador* dec = new Decodificador();
    if (!dec->Abrir(ruta, error)) { delete dec; return false; }
    double dur = dec->Duracion();
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (p.decodificador) delete (Decodificador*)p.decodificador;
    if (p.efectos) delete (fx::CadenaFx*)p.efectos;
    std::wstring nombre = ruta;
    size_t b = nombre.find_last_of(L"\\/");
    if (b != std::wstring::npos) nombre = nombre.substr(b + 1);
    size_t punto = nombre.find_last_of(L'.');
    if (punto != std::wstring::npos) nombre = nombre.substr(0, punto);
    p = Plato();
    p.cargado = true;
    p.archivo = ruta;
    p.nombre = nombre;
    p.duracionSeg = dur;
    p.decodificador = dec;
    p.efectos = new fx::CadenaFx();
    ((fx::CadenaFx*)p.efectos)->Reiniciar();
    ((fx::CadenaFx*)p.efectos)->PonerEco(g_ecoMusica);
    p.volumen = 80;
    return true;
}

void Descargar(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (p.decodificador) delete (Decodificador*)p.decodificador;
    if (p.efectos) delete (fx::CadenaFx*)p.efectos;
    p = Plato();
}

bool Reproducir(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || !p.decodificador) return false;
    Decodificador* dec = (Decodificador*)p.decodificador;
    if (!p.sonando) {
        dec->IrA(p.cueSeg);
        p.posSeg = p.cueSeg;
        p.sonando = true;
        p.pausado = false;
        p.volActual = p.volumen / 100.f;
        p.volObjetivo = p.volActual;
        p.volPaso = 0;
    } else if (p.pausado) {
        dec->IrA(p.posSeg);
        p.pausado = false;
        p.volActual = p.volumen / 100.f;
        p.volObjetivo = p.volActual;
    }
    return true;
}

void Pausar(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_platos[i].pausado = true;
}

void Parar(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    p.sonando = false;
    p.pausado = false;
    p.posSeg = p.cueSeg;
    p.volActual = 0;
    p.volPaso = 0;
}

bool MarcarCue(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.cargado || !p.decodificador) return false;
    p.cueSeg = p.posSeg;
    return true;
}

void PonerVolumen(int i, int v) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    p.volumen = v;
    if (p.sonando && !p.pausado && p.volPaso == 0.f) {
        p.volObjetivo = v / 100.f;
        p.volActual = p.volObjetivo;
    }
}

void FundirHacia(int i, double segundos) {
    std::lock_guard<std::mutex> lk(g_mutex);
    double frames = segundos * MUESTREO;
    for (int k = 0; k < NUM_PLATOS; k++) {
        Plato& p = g_platos[k];
        if (k == i) {
            if (!p.cargado) continue;
            if (!p.sonando) {
                Decodificador* dec = (Decodificador*)p.decodificador;
                dec->IrA(p.posSeg > 0 ? p.posSeg : p.cueSeg);
                p.sonando = true;
                p.pausado = false;
                p.volActual = 0;
            }
            p.volObjetivo = p.volumen / 100.f;
            p.volPaso = (p.volObjetivo - p.volActual) / (float)frames;
        } else if (p.sonando && !p.pausado) {
            p.volObjetivo = 0.f;
            p.volPaso = (0.f - p.volActual) / (float)frames;
        }
    }
}

void PararTodos() {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (int i = 0; i < NUM_PLATOS; i++) {
        Plato& p = g_platos[i];
        p.sonando = false;
        p.pausado = false;
        p.posSeg = p.cueSeg;
        p.volActual = 0;
        p.volPaso = 0;
    }
}

Plato Info(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato copia = g_platos[i];
    copia.decodificador = nullptr;
    copia.efectos = nullptr;
    return copia;
}

std::vector<Plato> InfoTodos() {
    std::lock_guard<std::mutex> lk(g_mutex);
    std::vector<Plato> v;
    for (int i = 0; i < NUM_PLATOS; i++) {
        Plato c = g_platos[i];
        c.decodificador = nullptr;
        c.efectos = nullptr;
        v.push_back(c);
    }
    return v;
}

static int g_sigPadId = 1;

// Pads: suelta un wav con id; con lazo=true repite hasta PararPad. Devuelve el id (0 si falla).
int TocarPad(const std::wstring& ruta, bool lazo) {
    if (!g_mfOk) return 0;
    Decodificador* dec = new Decodificador();
    std::wstring err;
    if (!dec->Abrir(ruta, err)) { delete dec; return 0; }
    std::lock_guard<std::mutex> lk(g_mutex);
    int id = g_sigPadId++;
    g_sueltos.push_back({ dec, 0.9f, id, lazo });
    return id;
}

void PararPad(int id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (auto it = g_sueltos.begin(); it != g_sueltos.end(); ++it) {
        if (it->id == id) { delete it->dec; g_sueltos.erase(it); return; }
    }
}

void TocarWav(const std::wstring& ruta) {
    Decodificador* dec = new Decodificador();
    std::wstring err;
    if (!dec->Abrir(ruta, err)) { delete dec; return; }
    std::lock_guard<std::mutex> lk(g_mutex);
    g_sueltos.push_back({ dec, 0.9f, 0, false });
}

// Devuelve 0 si no hay aviso nuevo, o 1 (5 min), 2 (1 min), 3 (30 s), 4 (10 s).
// Marca el aviso como dado para que no se repita. La posición la lleva el hilo
// de audio, así que esta comprobación se hace aquí, donde están las marcas.
int AvisoPendiente(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.sonando || p.pausado) return 0;
    double r = p.duracionSeg - p.posSeg;
    if (r <= 300 && !p.aviso5) { p.aviso5 = true; return 1; }
    if (r <= 62 && !p.aviso1) { p.aviso1 = true; return 2; }
    if (r <= 32 && !p.aviso30) { p.aviso30 = true; return 3; }
    if (r <= 12 && !p.aviso10) { p.aviso10 = true; return 4; }
    return 0;
}

void PonerEventos(const Eventos& ev) {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_ev = ev;
}

double SegundosRestantes(int i) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Plato& p = g_platos[i];
    if (!p.sonando) return -1;
    return p.duracionSeg - p.posSeg;
}

void PonerFlanger(int i, bool a) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerFlanger(a);
}
bool EstadoFlanger(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return false;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos && ((fx::CadenaFx*)g_platos[i].efectos)->Flanger();
}
void PonerReverb(int i, bool a) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerReverb(a);
}
bool EstadoReverb(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return false;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos && ((fx::CadenaFx*)g_platos[i].efectos)->Reverb();
}
int CiclarVoz(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return 0;}
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_platos[i].efectos) return 0;
    fx::CadenaFx* efx = (fx::CadenaFx*)g_platos[i].efectos;
    int m = (efx->Voz() + 1) % 3;
    efx->PonerVoz(m);
    return m;
}
int ModoVoz(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return 0;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos ? ((fx::CadenaFx*)g_platos[i].efectos)->Voz() : 0;
}
void PonerEqDb(int i, int banda, int db) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerEqDb(banda, db);
}
int LeerEqDb(int i, int banda) {
    if (i < 0 || i >= NUM_PLATOS){ return 0;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos ? ((fx::CadenaFx*)g_platos[i].efectos)->EqDb(banda) : 0;
}
double AjustarTempo(int i, double deltaPct) {
    if (i < 0 || i >= NUM_PLATOS){ return 1.0;}
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_platos[i].efectos) return 1.0;
    fx::CadenaFx* efx = (fx::CadenaFx*)g_platos[i].efectos;
    double t = efx->Tempo() + deltaPct / 100.0;
    efx->PonerTempo(t);
    return efx->Tempo();
}
void PonerTempoPct(int i, int pct) {
    if (i < 0 || i >= NUM_PLATOS) return;
    if (pct < 80) pct = 80;
    if (pct > 125) pct = 125;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerTempo(pct / 100.0);
}
void TempoNormal(int i) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerTempo(1.0);
}
double LeerTempo(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return 1.0;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos ? ((fx::CadenaFx*)g_platos[i].efectos)->Tempo() : 1.0;
}
void PonerKeylock(int i, bool k) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerKeylock(k);
}
bool EstadoKeylock(int i) {
    if (i < 0 || i >= NUM_PLATOS){ return false;}
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_platos[i].efectos && ((fx::CadenaFx*)g_platos[i].efectos)->Keylock();
}
void PonerFreno(int i, bool f) {
    if (i < 0 || i >= NUM_PLATOS) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerFreno(f);
}
void AlternarEcoMusica() {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_ecoMusica = !g_ecoMusica;
    for (int i = 0; i < NUM_PLATOS; i++)
        if (g_platos[i].efectos) ((fx::CadenaFx*)g_platos[i].efectos)->PonerEco(g_ecoMusica);
}
bool EstadoEcoMusica() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_ecoMusica;
}

} // namespace audio
