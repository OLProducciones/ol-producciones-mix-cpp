// Ol Producciones Mix (C++) - biblioteca de música (M3), tecla L.
// Creado por Osvaldo Luis Ortiz Martínez.
#pragma once
#include <windows.h>
#include <string>
#include <functional>

namespace biblioteca {

// Abre la biblioteca como ventana modal: buscar escribiendo, Enter carga la
// canción elegida en el plato (con la función que le pasan), Escape cierra.
// Incluye el historial de lo que sonó (el mismo de la v1.22).
void Mostrar(HWND padre, HFONT fuente, const std::wstring& carpetaMusica,
             const std::function<void(const std::wstring& ruta)>& cargar);

} // namespace biblioteca
