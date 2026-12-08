// Auto-actualización del Mix C++: revisa cada 5 minutos (regla del jefe) con una consulta
// ligera (un JSON crudo del repo, sin gastar el límite de la API de GitHub).
// Nunca actualiza mientras el Mix está sonando o grabando.
#pragma once
#include <string>
#include <functional>

namespace actualiza {

// La versión de este programa compilado.
extern const wchar_t* VERSION;

// empieza el reloj de 5 minutos; avisar(texto, url) se llama en el hilo de la
// interfaz cuando hay una versión más nueva (url vacía = no hay releases aún).
void Iniciar(std::function<void(const std::wstring& texto, const std::wstring& url)> avisar);
void Cerrar();
void EnlazarVentana(void* hwnd, unsigned int msg);
std::wstring TextoPendiente();
std::wstring UrlPendiente();
void AvisarAhora();

// Descarga e instala solo la versión nueva encontrada (en un hilo aparte):
// avisa en voz alta, baja el zip, lo descomprime, cambia los archivos con un
// script y reabre el programa. No pide nada al usuario.
void AplicarAhora();

} // namespace actualiza
