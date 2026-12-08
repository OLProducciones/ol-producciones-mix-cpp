#pragma once
// Archivos compartidos con la Mix v1.22 (PowerShell). Función propia de
// Ol Producciones Mix: las dos versiones leen y escriben los mismos datos,
// así pasar de una a otra no pierde nada.
#include <string>
#include <map>

namespace compat {

// Documentos\Ol Producciones Mix (la crea si no existe).
std::wstring CarpetaDatos();

// Historial de lo que sonó: historial-musica.txt, líneas "aaaa-MM-dd HH:mm|ruta".
void RegistrarHistorial(const std::wstring& ruta);

// Ritmos recordados: bpm.txt, líneas "ruta|bpm". Compartido con la v1.22:
// lo que una versión mide, la otra lo aprovecha y no vuelve a analizar.
double BuscarBpm(const std::wstring& ruta);   // 0 si no está
void GuardarBpm(const std::wstring& ruta, double bpm);

// Tono musical recordado: tonos.txt, líneas "ruta|tono". Compartido con la v1.22.
std::wstring BuscarTono(const std::wstring& ruta);   // vacío si no está
void GuardarTono(const std::wstring& ruta, const std::wstring& tono);

// Hot cues por canción: hotcues.txt, líneas "ruta|n|segundos" (n = 0..7).
void LeerHotCues(const std::wstring& ruta, double cues[8]);   // -1 donde no hay
void GuardarHotCue(const std::wstring& ruta, int n, double seg);

// Tablas "clave|valor" (niveles.txt, tonos.txt) en los dos sentidos.
std::map<std::wstring, std::wstring> LeerTabla(const std::wstring& archivo);
void GuardarTabla(const std::wstring& archivo, const std::map<std::wstring, std::wstring>& t);

// Prueba de compatibilidad: escribe y relee todos los formatos en una carpeta
// temporal y verifica que salen iguales. 0 = todo bien. Se usa con --autotest.
int AutoTest();

}
