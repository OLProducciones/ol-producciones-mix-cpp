# Ol Producciones Mix (versión C++)

Reescritura nativa en C++ de Ol Producciones Mix, el programa de DJ para Windows
creado por Osvaldo Luis Ortiz Martínez. Accesible con NVDA, todo con teclado.

Etapa 1 (M1): 4 platos (carga, reproducir/pausar, volumen), fundidos cruzados,
automix, avisos hablados del tiempo restante, tecla Q (tocar/detener con cue),
voz por NVDA con respaldo SAPI.

Etapa 2 (M2, en curso): grabación de la mezcla a WAV con la tecla R,
micrófono en vivo con la tecla I (sale por el máster y entra a la grabación),
auto-actualización cada 90 minutos contra las releases públicas.

Siguiente: eco del micrófono, pads y efectos por páginas, packs de música y BPM.

Compilación: GitHub Actions (windows-latest, MSVC + CMake). Ver
`.github/workflows/build.yml`.

Programa gratis y de código cerrado. Ver LICENSE.txt.
