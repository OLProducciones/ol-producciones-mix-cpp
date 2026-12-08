#pragma once
// Packs de música libre para mezclar (Creative Commons / dominio público).
// Mismo origen y misma carpeta que la v1.22: Documentos\Ol Producciones Mix\Packs de música.
#include <windows.h>
#include <string>
#include <vector>

namespace packs {

struct Pack { const wchar_t* nombre; const char* archivo; };
const std::vector<Pack>& Lista();

// Abre el diálogo de packs (tecla P). Descarga y descomprime en segundo plano;
// avisa por voz al empezar y al terminar. hwnd = ventana principal.
void MostrarDialogo(HWND hwnd);

// true si hay una descarga en marcha.
bool Descargando();

}
