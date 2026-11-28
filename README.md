# plumemu

Emulador de las consolas de 8 y 16 bits de Sega y Nintendo. Junta en un solo repositorio
los dos emuladores que antes vivían aparte, con toda su historia:

| Carpeta | Programa | Consolas | Antes en |
|---|---|---|---|
| [`sega/`](sega/README.md) | plumsg | Mega Drive, 32X, Mega CD, Master System y Game Gear | [cochimbo/plumsg](https://github.com/cochimbo/plumsg) |
| [`nintendo/`](nintendo/README.md) | plumnin | Game Boy, Game Boy Color, NES y Super Nintendo | [cochimbo/plumnin](https://github.com/cochimbo/plumnin) |

Ahora son **un solo programa, plumemu**, que abre los juegos de las nueve consolas con
una sola biblioteca, unos solos ajustes (`plumemu/plumemu`) y un solo instalador. La
primera vez que se abre se trae los datos de plumsg y plumnin (ajustes, partidas,
carátulas, trucos...), sin tocar los originales. El código que comparten las dos familias
está una sola vez en [`common/`](common/CMakeLists.txt) (namespace `plum`): la ventana y
su bucle, buena parte de la interfaz, los ajustes, la red, los logros, el sonido General
MIDI, las grabaciones, el rebobinado, la vista 3D, los textos y sus traducciones, y el
runner headless con sus tests (`tests/common`).

En `sega/` y `nintendo/` quedan los núcleos de cada familia y lo que solo ella hace (el
sonido Roland, la Partitura y las pistolas de Sega; el sintetizador y el firmware de
Nintendo, los editores de instrumentos...). [`app/`](app/CMakeLists.txt) los junta en
plumemu: la consola que lleva un juego de cualquiera de las dos, la interfaz, la
biblioteca con ScreenScraper, la estantería 3D de las nueve consolas, la migración de
datos, sus textos propios, el instalador (`app/installer`) y la AppImage
(`app/tools/linux`). Las bibliotecas de terceros están en `third_party/`.

## Compilar

Los dos a la vez, desde la raíz:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

plumemu y plumemu-headless salen en `build/app/`. Opciones:

| Opción | Por defecto | Qué hace |
|---|---|---|
| `PLUM_BUILD_SEGA` | `ON` | Compila las consolas de Sega |
| `PLUM_BUILD_NINTENDO` | `ON` | Compila las consolas de Nintendo |
| `PLUM_BUILD_FRONTEND` | `ON` | Los programas con ventana (necesitan SDL2 y OpenGL); en `OFF`, solo los núcleos, los headless y los tests |
| `PLUM_BUILD_TESTS` | `ON` | Los programas de prueba |
| `PLUM_FETCH_SDL2` | `ON` | Descarga y compila SDL2 si no está instalado |

Cada carpeta se sigue pudiendo compilar sola (`cmake -S sega -B build-sega`), con sus
opciones `PLUMSG_*` o `PLUMNIN_*` de siempre.

## Versiones

Una etiqueta `v*` (`v0.0.1-alpha`, `v1.2.0`) publica plumemu: el instalador de Windows y
la AppImage de Linux van en la misma release. Las etiquetas con sufijo (`-alpha`,
`-beta`, `-rc`) salen como prerelease.

## Comprobar que nada cambia

[`tools/reference`](tools/reference/README.md) guarda cómo se ven y cómo suenan una
serie de ejecuciones de los dos headless antes de juntarlos, y la CI lo compara en cada PR.
