// Voz del programa: NVDA si está en marcha; si no, respaldo SAPI.
// Regla de Osvaldo: con NVDA abierto NUNCA habla la voz propia (evita la doble voz).
// Si el puente de NVDA falla pero el proceso nvda.exe sigue vivo, se reintenta por
// NVDA y no se cae a SAPI. Sin NVDA en marcha: SAPI; si SAPI falla, salida anterior.
#pragma once
#include <string>

namespace voz {
    bool Iniciar();                 // carga nvdaControllerClient.dll del directorio de la app
    void Cerrar();
    bool NvdaActiva();              // puente responde o existe el proceso nvda.exe
    void Decir(const std::wstring& texto);
    void Callar();                  // cancela el aviso en curso (NVDA y SAPI)
}
