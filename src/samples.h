#pragma once
// Samples importados desde la propia instalación de Virtual DJ del usuario
// (Documentos\VirtualDJ\Sampler). No se copia ni se incluye ningún audio de Virtual DJ:
// solo se leen las carpetas y archivos que el usuario ya tiene.
#include <windows.h>
namespace samples {
// Control más J: lista de categorías (subcarpetas) y samples; Intro toca, Escape sale o vuelve.
void MostrarDialogo(HWND padre);
}
