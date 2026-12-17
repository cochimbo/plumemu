<p align="center"><img src="app/src/frontend/assets/logo.png" alt="PLUMEMU: el emú con su ciruela y la marquesina" width="480"></p>

# plumemu

**Un emulador de las consolas de 8 y 16 bits de Sega y Nintendo, de la PC Engine, de la WonderSwan, de las Atari 2600, 5200, 7800 y Lynx, de la Neo Geo, de la Neo Geo Pocket, de la ColecoVision, del MSX, de la Virtual Boy y de la Vectrex** para Windows
y Linux (también la Steam Deck), con un efecto **pseudo-3D** que separa las capas de la consola y las pone a
distintas profundidades, una biblioteca con carátulas y una estantería 3D donde las consolas
y las cajas de los juegos están en la misma sala.

Un solo programa, un solo instalador y una sola carpeta de ajustes para las veinticinco consolas:

| Familia | Consola | Ficheros |
|---|---|---|
| Sega | Mega Drive / Genesis | `.md` `.gen` `.bin` `.smd` |
| Sega | 32X | `.32x` |
| Sega | Mega CD / Sega CD (y Mega CD 32X) | `.cue` `.chd` `.iso` |
| Sega | Master System | `.sms` |
| Sega | Game Gear | `.gg` |
| Nintendo | Game Boy | `.gb` |
| Nintendo | Game Boy Color | `.gbc` |
| Nintendo | NES / Famicom | `.nes` |
| Nintendo | Super Nintendo / Super Famicom | `.sfc` `.smc` `.fig` `.swc` |
| Nintendo | Game Boy Advance | `.gba` |
| Nintendo | Virtual Boy (en anaglifo rojo y cian, o un solo ojo) | `.vb` |
| NEC | PC Engine / TurboGrafx-16 | `.pce` |
| NEC | PC Engine CD / TurboGrafx-CD (CD-ROM², Super CD-ROM² y Arcade Card) | `.cue` `.chd` |
| Bandai | WonderSwan | `.ws` |
| Bandai | WonderSwan Color | `.wsc` |
| Atari | Atari 2600 / VCS | `.a26` `.bin` |
| Atari | Atari 5200 SuperSystem (con la BIOS de Atari `5200.rom` o, sin ella, la de plumemu) | `.a52` `.bin` |
| Atari | Atari 7800 / ProSystem | `.a78` |
| Atari | Atari Lynx | `.lnx` `.lyx` |
| SNK | Neo Geo (AES y MVS) | `.zip` (los sets de MAME, con la BIOS `neogeo.zip` aparte) y `.neo` (NeoSD) |
| SNK | Neo Geo Pocket | `.ngp` |
| SNK | Neo Geo Pocket Color | `.ngc` `.npc` |
| Coleco | ColecoVision (con su BIOS `coleco.rom` aparte) | `.col` `.cv` |
| MSX | MSX2 (mappers Konami, Konami SCC y ASCII; también juega los del MSX) | `.rom` `.mx2` |
| MSX | MSX (el primero) | `.mx1`, o un `.rom` en una carpeta `msx1` |
| GCE | Vectrex (con su BIOS aparte, y el overlay de cada juego si lo pones a su lado) | `.vec` `.gam`, o un `.bin` de Vectrex |

Todos también dentro de un `.zip`, y los de Atari también dentro de un `.7z`. plumemu no trae juegos ni BIOS, salvo la del MSX: [C-BIOS](https://cbios.sourceforge.net/), que es libre, y una propia para la Atari 5200.

## Qué tiene

- **Vista pseudo-3D** por planos o en vóxeles, con perfiles 3D por juego, luz lateral,
  cámara viva, pantalla ancha (16:9, 16:10 o a medida) y sprites sin límite.
- **Biblioteca** con varias carpetas, una pestaña por consola, carátulas y vídeos de
  ScreenScraper, manuales en PDF y una **estantería 3D** con las veinticinco consolas, sus cajas y
  sus cartuchos.
- **Estados guardados** (10 por juego, con fecha y miniatura), **rebobinado**, avance rápido,
  cámara lenta, *run-ahead* (con medidor de input lag por juego) y overclock.
- **Trucos** (Game Genie, Action Replay, GameShark, Pro Action Replay) con las listas de cada
  juego para elegir desde un menú.
- **Juego en red** a dos jugadores con *rollback* al estilo GGPO, por internet o en casa.
- **RetroAchievements**: logros, retos y clasificaciones, con modo hardcore.
- **Música**: el sonido Roland de la Mega Drive y el sintetizador General MIDI de las
  consolas de Nintendo, con su SoundFont, los editores de instrumentos, exportar canciones a
  MP3 y la **Partitura**, que enseña en pentagrama lo que suena. De los juegos de Game Boy
  Advance con el programa de sonido de Nintendo (m4a) se sacan sus canciones a MIDI y MP3, con
  sus instrumentos en un SoundFont; y de las HuCards de PC Engine y los cartuchos de WonderSwan y Lynx, a VGM y MP3, con su bucle.
- **Filtros** de imagen (scanlines, CRT, LCD), escalado experimental (xBR, Anime4K) y
  **refresco alto** a 100/120 Hz con vsync, con fotograma negro opcional (BFI).
- **Pistolas de luz** de Sega (Menacer, Justifier, Light Phaser) apuntadas con el ratón.
- **Grabación** de la partida en vídeo (`.avi`) o GIF.
- **Mapas de niveles** (Juego > Mapas de niveles): mientras juegas, junta el fondo de las
  pantallas por las que pasas en el mapa de cada nivel, sin el personaje ni los enemigos ni el
  marcador, que se recorre con el ratón y se guarda en PNG. Sale lo que se ha visto en pantalla.
  De Sonic 1, 2, 3, Sonic & Knuckles, Sonic 1 de Master System, Super Mario Bros., Super Mario
  Bros. 3 (y el mapa de cada mundo), The Legend of Zelda, Metroid, Mega Man 2 (con el castillo
  de Wily), Mega Man 3, 4, 5 y 6, Castlevania, Sonic 2 y Sonic Chaos de Master System, Sonic
  Triple Trouble de Game Gear, Pokémon Rojo, Azul y Amarillo (Kanto entera), Super Metroid,
  Super Mario World (y el mapa del mundo), Yoshi's Island, Super Castlevania IV, Donkey Kong
  Country, A Link to the Past (los dos mundos enteros), Link's Awakening DX (Koholint y sus
  mazmorras) y The Minish Cap (Hyrule entera y cada mazmorra) (los del icono del mapa en la
  biblioteca; la lista, con lo que sale de cada uno, en Ayuda > Juegos con mapas de niveles)
  lee el nivel entero del propio juego, y lo guarda solo.
  Con N, el mapa sale en una ventana aparte para ponerla al lado o en otra pantalla, centrado en
  ti y siguiéndote de nivel en nivel, o encima de la partida si lo prefieres. Juego > Visor de
  mapas enseña los guardados sin tener que jugar.
- Interfaz en **español, inglés, francés y portugués**, con un modo para jugar con mando y
  letra grande (Steam Deck, ROG Ally...).

La PC Engine, la PC Engine CD, la WonderSwan, las Atari 2600, 5200, 7800 y Lynx, la Neo Geo, las Neo Geo Pocket, la ColecoVision, el MSX, la Virtual Boy y la Vectrex son las últimas en llegar: todavía no tienen las funciones de
música (el sonido Roland, el sintetizador y la Partitura; de la Neo Geo sí se sacan sus canciones a VGM, MP3 y MIDI, con sus instrumentos en un SoundFont). Los juegos de la WonderSwan y de la Lynx que se juegan con la consola girada salen en
vertical.

## Descargar

Las versiones están en [releases](https://github.com/cochimbo/plumemu/releases): el
instalador de Windows (`plumemu-<versión>-setup.exe`) y la AppImage de Linux
(`plumemu-<versión>-x86_64.AppImage`, que en la Steam Deck se añade como juego externo, sin
Proton).

**Si usabas plumsg o plumnin**, los emuladores de los que sale plumemu: la primera vez que
se abre copia sus ajustes, controles, perfiles por juego, estados guardados, trucos,
carátulas y sonidos a su propia carpeta (`plumemu/plumemu`: `%APPDATA%\plumemu\plumemu` en
Windows, `~/.local/share/plumemu/plumemu` en Linux), sin tocar los originales.

**BIOS y firmware.** El Mega CD necesita la BIOS de la región del disco: se indica dónde
está en **Consola > BIOS**. La PC Engine CD necesita una System Card (mejor la 3.0, que vale para
todos los discos), que se elige en la misma ventana. Algunos juegos de Super Nintendo llevan un chip
con su propio programa (DSP-1 a DSP-4, ST010, ST011): su fichero (`dsp1b.rom`...) va junto
al juego o en la carpeta `firmware` junto a `plumemu.ini`.

## Desde la línea de órdenes

```sh
plumemu juego.md                 # abre un juego (de cualquiera de las veinticinco consolas)
plumemu --library ~/roms --boxes # la biblioteca como estantería 3D
plumemu --help                   # todas las opciones
```

`plumemu-headless` es el emulador sin ventana, sin sonido y sin tarjeta gráfica, para tests,
CI y reproducir fallos: corre un juego los fotogramas que se le digan con un guion de
botones, guarda capturas, el sonido o el hash de cada fotograma, y comprueba que salgan los
mismos que otra vez.

```sh
plumemu-headless juego.sfc --frames 600 --png ultimo.png
plumemu-headless juego.gb --input jugada.txt --hash-log hashes.txt
plumemu-headless --help
```

`plumemu-mcp` es plumemu como servidor [MCP](https://modelcontextprotocol.io): un cliente de IA
(Claude Code, Claude Desktop...) carga un juego, avanza fotogramas, pulsa botones de los dos
jugadores, ve la pantalla y lee la RAM. Sirve para depurar y probar, para que un modelo juegue
de jugador 2 en juegos lentos y para estudiar la RAM al hacer bots. Véase [docs/mcp.md](docs/mcp.md).

```sh
claude mcp add plumemu -- build/app/plumemu-mcp
```

## Compilar

Hacen falta CMake 3.16, un compilador de C++17, SDL2 (si no está instalado se descarga y se
compila) y OpenGL 3.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

`plumemu_ui` prueba la interfaz de verdad: la dibuja en una ventana que nadie ve (con `xvfb-run`
si está instalado; sin pantalla se salta) y la maneja con un mando virtual. Compara capturas del
inicio, la biblioteca, los ajustes y la pausa con las de `app/tests/ui_golden/` (con tolerancia) y
comprueba que el mando llega a los controles y que B cierra cada pantalla. Tras un cambio de
aspecto a propósito, se regeneran las capturas con
`xvfb-run -s "-screen 0 1920x1080x24" build/app/plumemu_ui_tests app/tests/ui_golden /tmp/ui --update`
y se revisan antes de subirlas.

plumemu y plumemu-headless salen en `build/app/`. Opciones:

| Opción | Por defecto | Qué hace |
|---|---|---|
| `PLUM_BUILD_FRONTEND` | `ON` | La ventana (necesita SDL2 y OpenGL); en `OFF`, solo los núcleos, plumemu-headless y los tests |
| `PLUM_BUILD_TESTS` | `ON` | Los programas de prueba |
| `PLUM_FETCH_SDL2` | `ON` | Descarga y compila SDL2 si no está instalado |
| `PLUM_BUILD_SEGA`, `PLUM_BUILD_NINTENDO`, `PLUM_BUILD_PCENGINE` | `ON` | Con alguna en `OFF` se compilan solo los otros núcleos con sus tests (sin plumemu) |
| `PLUMEMU_VERSION` | git describe | La versión que enseñan Acerca de y los informes de fallo |

## Tests

No hay ROMs comerciales en el repositorio ni en la CI. Cada núcleo tiene sus tests
(`sega/tests`, `nintendo/tests`), con programas de prueba propios y las suites libres de
siempre: los tests de un paso de Tom Harte del 68000, ZEXDOC del Z80, la 240p Test Suite,
los de blargg, mooneye y acid2 de Game Boy, los de la NES, los de krom y SingleStepTests de
la Super Nintendo. [`tools/reference`](tools/reference/README.md) guarda la imagen y el
sonido de una serie de ejecuciones, y la CI comprueba en cada PR que no cambien sin querer.

## Cómo está organizado

| Carpeta | Qué hay |
|---|---|
| [`app/`](app/CMakeLists.txt) | plumemu: la consola que lleva un juego de Sega o de Nintendo, la interfaz, la biblioteca, la estantería 3D, la migración de datos, el instalador (`app/installer`) y la AppImage (`app/tools/linux`) |
| [`common/`](common/CMakeLists.txt) | Lo que no depende de la consola: la ventana y su bucle, buena parte de la interfaz, los ajustes, la red, los logros, el sonido General MIDI, la vista 3D, el runner headless y los textos comunes |
| [`sega/`](sega/README.md) | El núcleo de Sega (68000, Z80, VDP, YM2612, 32X, Mega CD...), el sonido Roland, la Partitura y sus tests |
| [`nintendo/`](nintendo/README.md) | El núcleo de Nintendo (Game Boy, NES, Super Nintendo y los chips de sus cartuchos), el sintetizador y sus tests |
| `third_party/` | Bibliotecas de terceros incluidas en el repositorio |

Lo que trae cada versión está en el [CHANGELOG](CHANGELOG.md). Un fallo o una idea:
[issues](https://github.com/cochimbo/plumemu/issues).

## Licencias

El código propio es [MIT](LICENSE). Las bibliotecas de terceros, los modelos 3D de las
consolas (con sus créditos en `models/CREDITS-sega.txt`, `models/CREDITS-nintendo.txt` y
`models/CREDITS-pcengine.txt` y `models/CREDITS-vectrex.txt` de la instalación), la SoundFont GeneralUser GS, PDFium, el codificador shine y C-BIOS (la BIOS del MSX, BSD) tienen sus
propias licencias, que van con el instalador; el detalle está en las secciones de licencias
de [sega/README.md](sega/README.md#licenses) y [nintendo/README.md](nintendo/README.md#license).
Los registros y tablas de los chips de protección de Neo Geo (`neogeo/src/core/protection.cpp`)
y el descifrado de sus cartuchos (`neogeo/src/core/cmc.cpp`) siguen a los de MAME
(BSD-3-Clause, con su aviso en esos archivos) y a la NeoGeo Development Wiki.
