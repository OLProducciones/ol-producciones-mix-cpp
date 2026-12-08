// Motor de audio del Mix: WASAPI (modo compartido) + Media Foundation.
// Mezcla 4 platos en tiempo real con volumen por plato y fundidos cruzados.
// Todo el audio del programa pasa por aquí; de aquí se alimenta también la grabación.
#pragma once
#include <string>
#include <vector>
#include <functional>
#include <mutex>

namespace audio {

struct Plato {
    double bpm = 0;            // ritmo estimado de la canción cargada
    bool cargado = false;
    bool sonando = false;
    std::wstring archivo;        // ruta completa
    std::wstring nombre;         // nombre corto para avisos
    double duracionSeg = 0;
    double posSeg = 0;
    double cueSeg = 0;           // punto de cue (0 por ahora; sin marcado manual)
    int volumen = 80;            // 0..100 (lo que pone el deslizante)
    // estado interno
    void* decodificador = nullptr;   // Decodificador* (opaco)
    void* efectos = nullptr;         // fx::CadenaFx* (opaco)
    float volActual = 0.f;           // volumen aplicado ahora (para fundidos)
    float volObjetivo = 0.f;
    float volPaso = 0.f;             // cambio por frame de audio durante fundido
    bool pausado = false;
    bool aviso5 = false, aviso1 = false, aviso30 = false, aviso10 = false;
};

// Eventos que el motor comunica a la interfaz (siempre en el hilo de la interfaz).
struct Eventos {
    std::function<void(int plato)> termino;          // la canción llegó al final
    std::function<void()> nada;
};

bool Iniciar();                 // abre el dispositivo WASAPI y arranca el hilo
void Cerrar();

// Platos (índices 0..3). Llamar solo desde el hilo de la interfaz.
bool Cargar(int i, const std::wstring& ruta, std::wstring& error);
void Descargar(int i);
bool Reproducir(int i);         // desde el cue si lo hay
void Pausar(int i);
void Parar(int i);              // detiene y vuelve al cue
void PonerVolumen(int i, int v);
void FundirHacia(int i, double segundos = 3.0);
void PararTodos();
Plato Info(int i);              // copia segura del estado visible
std::vector<Plato> InfoTodos();

// Campanita y otros sonidos sueltos (wav por ruta), sin plato.
void TocarWav(const std::wstring& ruta);
int TocarPad(const std::wstring& ruta, bool lazo);
void PararPad(int id);

// Avisos de tiempo restante: 0 = nada, 1 = 5 min, 2 = 1 min, 3 = 30 s, 4 = 10 s.
int AvisoPendiente(int i);

void PonerEventos(const Eventos& ev);
double SegundosRestantes(int i);

// Estima los BPM de un archivo (60-180). Lenta: llamar en un hilo aparte. 0 si no se puede.
double EstimarBpm(const std::wstring& ruta);
void PonerBpm(int i, double bpm);

// Micrófono en vivo: sale por el máster y entra a la grabación.
bool PrenderMic();
void ApagarMic();
bool MicPrendido();
void PonerVolumenMic(int v);   // 0..100
void AlternarEcoMic();
bool EcoMicPrendido();

// Efectos y tempo por plato (M3): mismas teclas que el Mix de siempre.
void PonerFlanger(int i, bool a);   // V
bool EstadoFlanger(int i);
void PonerReverb(int i, bool a);    // B
bool EstadoReverb(int i);
int CiclarVoz(int i);               // U: 0 completa, 1 sin voz, 2 solo voz
int ModoVoz(int i);
void PonerEqDb(int i, int banda, int db);  // banda 0 graves, 1 medios, 2 agudos; -12..12
int LeerEqDb(int i, int banda);
double AjustarTempo(int i, double deltaPct);  // Retroceso baja, Shift Retroceso sube (0.8..1.25)
void TempoNormal(int i);
double LeerTempo(int i);
void PonerKeylock(int i, bool k);   // K: tempo sin cambiar el tono
bool EstadoKeylock(int i);
void PonerFreno(int i, bool f);     // mantener N
void AlternarEcoMusica();           // Shift 2: eco claro de las canciones
bool EstadoEcoMusica();

// Grabación de la mezcla a WAV 16 bits 48 kHz estéreo (todo el audio del programa).
bool IniciarGrabacion(const std::wstring& ruta);
void PararGrabacion();
bool Grabando();
bool EnUso();   // true si algún plato suena o se está grabando (no actualizar entonces)

} // namespace audio
