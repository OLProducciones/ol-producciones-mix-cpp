// Detección de tono musical (cromagrama + Krumhansl-Schmuckler), función propia
// de Ol Producciones Mix. Lenta: llamar en un hilo aparte.
#pragma once
#include <string>

namespace tono {

// Analiza el archivo y devuelve el tono en texto, por ejemplo "La menor (8A)".
// Vacío si no se pudo. Guarda aparte el código Camelot para las combinaciones.
std::wstring EstimarTono(const std::wstring& ruta);

// Con qué tonos combina uno dado (rueda de Camelot): mismo, vecinos y relativo.
std::wstring Combinaciones(const std::wstring& tonoTexto);

} // namespace tono
