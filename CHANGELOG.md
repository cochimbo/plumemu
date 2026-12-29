# Changelog

What each version of plumemu brings, newest first. Installers and AppImages are on the
[releases](https://github.com/cochimbo/plumemu/releases) page. What plumsg and plumnin
brought before they joined is in [sega/CHANGELOG.md](sega/CHANGELOG.md) and in plumnin's
releases.

## Unreleased

- **Game Boy: el APU arranca como en el hardware.** Al encenderlo, el divisor del canal de ruido empieza de cero
  y, si el bit del DIV que mueve el secuenciador está alto, su primer paso se pierde. Pasan cinco tests más de
  SameSuite y tres de Gambatte; otros tres de Gambatte, pares de un ciclo de diferencia, cambian de lado.
- **Game Boy: escribir en STAT con la pantalla apagada** mueve la interrupción de LY=LYC con la comparación que
  quedó guardada.
- **Game Boy: el barrido del canal 1 como en el hardware.** La siguiente frecuencia se calcula por adelantado y se
  aplica en el paso de barrido; la comprobación de desbordamiento llega cuando el desplazador ha corrido tantos
  ciclos de 1 MHz como indica el desplazamiento, y reiniciar el canal o escribir NR10 mientras tanto tiene los
  efectos del hardware (el modelo de SameBoy). Pasan los tres tests de barrido de SameSuite.

- **Game Boy: la envolvente de volumen y el glitch de NRx2.** La envolvente cuenta hacia atrás en el paso 7 del
  secuenciador, levanta su reloj medio paso después y cambia el volumen en el paso siguiente; se bloquea al llegar
  a 0 o 15. Escribir NRx2 con el canal sonando altera el volumen como en el hardware ("zombie mode", cifras de
  SameBoy para Color D/E). Pasan 5 tests más (channel_1_volume, los dos nrx2_glitch y dos de Gambatte); un test de
  Gambatte de la misma pareja (ch2_init_reset_env_counter_timing_14) deja de pasar.

- **Game Boy: el canal de ruido con el contador del hardware.** Un contador de 14 bits avanza cada 4r ticks de
  2 MHz y el LFSR se desplaza cuando sube el bit s; el contador sigue corriendo entre notas y el disparo recarga su
  cuenta según la fase de los relojes de 2 y 1 MHz (el modelo de SameBoy). Pasan 5 tests más de SameSuite
  (channel_4 align, delay, lfsr_7_15, lfsr_restart y lfsr_restart_fast).

- **Game Boy: los canales de pulso arrancan con el retardo del hardware.** Al dispararse, el primer paso llega un
  poco después de un periodo completo (más si el canal estaba callado, y según la fase de 1 MHz), y un canal que
  estaba callado no suena hasta ese primer paso. Pasan 36 tests más (17 de SameSuite, 19 de Gambatte); 6 tests de
  temporización de Gambatte tras cambios de velocidad dejan de pasar.

- **Game Boy: el reloj del cable serie como en el hardware.** El reloj interno cambia de nivel en cada flanco de
  bajada del bit 7 del divisor (bit 2 en el modo rápido del Color) y saca un bit en cada bajada; empezar una
  transferencia lo deja en su mitad baja, así que el primer bit sale entre medio y un periodo después. SB va
  recibiendo los unos bit a bit en lugar de todos al final, y la lógica de interrupciones ve el final de la
  transferencia un poco antes que el registro IF. Pasan los 46 tests de serie de Gambatte (22 más).

- **Game Boy Color: la HDMA arranca a mitad de instrucción.** El bloque de 16 bytes de cada HBlank empieza en el
  primer acceso a memoria tras el comienzo del HBlank, no al terminar la instrucción en curso (salvo durante el salto
  a una interrupción). Pasan 8 tests más de Gambatte (hdma_start, hdma_late_*).

- **SNES: el DSP de sonido va ciclo a ciclo.** Cada una de las ocho voces lee sus registros y la RAM (dirección del
  sample, ADSR, tono, cabecera BRR) y escribe ENDX, ENVX y OUTX en sus propios ciclos de los 32 de cada muestra, y el
  eco lee, filtra y escribe en los suyos, como el chip. El programa de sonido ve los cambios cuando los vería en una
  consola de verdad, y F8 y F9 son registros propios, no la RAM que tienen debajo. Pasa spc_dsp6 de blargg entero
  (antes fallaba desde la lectura de la cabecera BRR al pulsar KON). Las partidas guardadas antes siguen cargando.

- **68000 y PC Engine: más exactos en sus tests de procesador.** Un MOVE a (xxx).L desde un registro o un inmediato
  apila el PC una palabra más allá si da error de dirección (de 40 fallos de los tests de Tom Harte a 3, imposibles en
  un 68000 de verdad), y las transferencias de bloque del HuC6280 guardan Y, A y X en la pila antes de copiar y los
  recuperan después, así que una copia encima de la pila los cambia (de 77 fallos a 0).

- **Game Boy Color: el cambio de velocidad se toma su tiempo.** Tras el STOP que cambia de velocidad, el procesador
  duerme 0x20008 ciclos (si no hay una interrupción pendiente) mientras el resto sigue: el PPU, el timer y el sonido
  avanzan, la DMA de OAM espera y la HDMA no copia en los HBlank que caen dentro. Además el Color arranca una línea
  más tarde, como deja su boot ROM. Pasan 79 tests más de Gambatte (sobre todo speedchange: de 105 a 179).

- **Game Boy Color: GDMA y cambio de velocidad más exactos.** El procesador sigue un poco después del último bloque de
  una DMA general (HDMA5 con el bit 7 a 0), y el reinicio del divisor al hacer STOP (con o sin cambio de velocidad)
  puede hacer avanzar el timer, el sonido y el puerto serie, como al escribir DIV. Pasan 20 tests más de Gambatte.

- **Game Boy: la DMA de OAM ocupa el bus.** Mientras copia, el procesador no puede usar el bus que la DMA está
  leyendo (cartucho y RAM, o la VRAM; en el Color la RAM de trabajo va por su propio bus): una lectura recibe el byte
  que lee la DMA y una escritura acaba en la OAM en vez de en memoria. El Color tiene además RAM en FEA0-FEFF. Pasan
  278 tests más de Gambatte (oamdma).

- **Game Boy: el timer interrumpe en el ciclo exacto.** Cuando TIMA se desborda, el bit del timer en IF se ve al
  leer IF un ciclo después (con la recarga desde TMA), una escritura a IF en el ciclo del desbordamiento no lo borra,
  y un HALT despierta con él en ese mismo ciclo de recarga. Pasan 48 tests más (Gambatte tima y gbmicrotest).

- **Game Boy: el modo 3 se dibuja píxel a píxel.** El procesador de imagen ya no pinta cada línea de golpe al final:
  un fetcher llena una FIFO (fondo, ventana y sprites) y sale un píxel por punto, así que cambiar SCX, SCY, BGP, las
  paletas Color, LCDC o la ventana a mitad de línea afecta solo a los píxeles siguientes, como en el hardware, y la
  duración del modo 3 sale de esas lecturas. La búsqueda de sprites del modo 2 lee la OAM de dos en dos puntos y las
  paletas del Color quedan bloqueadas mientras se dibuja. Pasan 209 tests más (Gambatte, age, Mealybug).

- **Modelos de Game Boy: DMG, Pocket, Light, Color y Super Game Boy.** En Ajustes > Consola (y por juego, en las
  opciones del juego) se elige en qué Game Boy corre cada juego y con qué colores se ve su pantalla. La Game Boy
  original es verde, la Pocket gris, la Light retroiluminada; el arranque deja los registros de cada modelo (la A de
  la Pocket y la Light, la de la Color...). En una **Game Boy Color** los juegos antiguos se pintan con las paletas de
  su boot ROM, elegidas por el título como en la consola (o las de cada dirección del pad con A/B al arrancar). La
  **Super Game Boy** y la **Super Game Boy 2** hablan su protocolo por el registro del mando (PAL01-PAL12, ATTR_*,
  PAL_SET, MASK_EN, MLT_REQ, y PAL_TRN, CHR_TRN, PCT_TRN y ATTR_TRN, que leen los datos de la pantalla): los juegos con
  mejoras SGB dibujan sus colores y su **borde** (imagen de 256x224), las 32 paletas incorporadas (1-A a 4-H) se dan
  por título como en la consola, y se puede fijar una a mano. La paleta se elige aparte del modelo (`gb_model`,
  `gb_palette`, `gb_custom`), con cuatro colores propios. Un juego solo para Game Boy Color corre siempre en una Color.
  Las tablas de paletas salen de SameBoy (MIT); el borde por defecto de la Super Game Boy es un marco sencillo, porque
  el de Nintendo es arte con derechos. Quedan fuera de esta versión el 61,17 Hz de la Super Game Boy original, la
  música y los efectos que el SGB reproduce y la animación de arranque.

- **El efecto 3D se nota más al jugar.** La cámara viva (ahora activada por defecto) además de seguir la acción flota
  despacio aunque la imagen esté quieta, y tiene su control «Amplitud del balanceo». La sombra de los sprites sobre
  los planos de detrás es más oscura y más larga, con un control «Intensidad de la sombra». Ambos se guardan en los
  perfiles 3D por juego (`sway_3d`, `shadow_strength_3d`); desmarcando «Cámara viva» la vista queda fija.

- Neo Geo: World Heroes Perfect ya muestra los escenarios y el fondo de la selección de personaje, que salían en negro. Un sprite de más de 32 filas se dibuja en todas las líneas, como en el hardware (y en MAME), y no solo en las primeras (#172).

- **Todo el programa se maneja con mando, también fuera del modo consola.** Antes, con el mando solo se
  manejaban el inicio, la biblioteca, la pausa y el teclado en pantalla; las demás pantallas (Ajustes, Controles,
  Trucos, BIOS, Scraping, Red, editores de instrumentos, visor de mapas...) solo respondían al ratón si no estabas en
  modo consola. Ahora, en cuanto el último dispositivo usado es el mando, la cruceta mueve el foco por cualquier
  pantalla, A pulsa, B cierra (también las ventanas flotantes: Acerca de, cuenta de RetroAchievements, Géneros,
  Medios de ScreenScraper) y, al escribir en una caja de texto, sale el teclado en pantalla. El ratón recupera el
  control al moverlo.
- **Biblioteca con mando: la barra de arriba.** Cruceta arriba desde la primera fila de juegos entra en la barra
  (buscar, géneros, «con mapa», vistas, orden, Vista..., Fondo..., Herramientas, Inicio) y las herramientas; B vuelve
  a los juegos. Las ventanas que se abren desde la biblioteca (Trucos, Opciones de este juego, BIOS, Medios) ya se manejan
  con el mando.
- **Mapas y Partitura con mando**: con el cursor sobre el mapa (Visor de mapas, Mapas de niveles) o sobre un
  pentagrama, el stick derecho se mueve, L2 / R2 acercan o alejan, Y lo muestra entero (en la Partitura, A reproduce
  o pausa). Los medios de ScreenScraper (miniaturas) se abren con A.
- Con el mando se usa el explorador de archivos propio en vez del diálogo del sistema (que el mando no maneja), y un
  botón que se espera en Controles se abandona solo a los 8 segundos (o con un botón del mando al pedir una tecla).

- Neo Geo: World Heroes Perfect ya no deja partes del escenario en negro. Las ROM C de cada par van en su sitio, con el hueco que deja un par más pequeño (como las carga MAME); también lo arregla en King of Fighters '95, Kizuna Encounter y el bootleg de Metal Slug 5 (#172).

- Interfaz: el editor de instrumentos (Sega y Nintendo) y la Partitura pasan a pantalla completa, como el resto de pantallas; se cierran con B o Esc.

- Interfaz: pantalla de Ajustes a pantalla completa (Opciones, Sonido, Consola, Scraping, Red, Logros, Ayuda) con L1/R1 y B; sustituye a los menús desplegables. La barra de menús queda oculta por defecto (se puede activar en Ajustes > Opciones) y Esc abre la Pausa en juego. Nuevo `--settings-page N` para capturas.

- **The interface now looks like a 16-bit game's menu, in pixel art (phase 1 and 2 of the new GUI).**
  New theme: VT323 for text and Press Start 2P for titles (both OFL, built in; Chakra Petch is
  gone), a night-blue palette with plumemu's red and a gold cursor, hard black frames lit on the
  inside, bevelled square buttons and pad icons, no anti-aliasing. The start screen is now a
  pixel-art night sky with moving mountains, the emu bobbing over its marquee and four big
  buttons (Continuar, Biblioteca, Abrir ROM, Salir) the pad, keyboard and mouse all move through.
  Under the emu, a carousel with a card per console that has games (open the library on that
  console). The library is now a full screen: a header with the emu, the consoles and their
  counts in a list on the left, the games in the middle, the chosen game's data on the right and
  the buttons' help at the foot (folders, ScreenScraper and BIOS moved behind «Herramientas»).
  Games without a cover get their own little pixel-art scene instead of a black box. The menu
  bar and the other windows still work as before; the next phases turn them into full-screen pages.
- **The game's menu (L3 or Esc) is now a full screen over the dimmed game**: PAUSA in big letters,
  its pages (Estados, Imagen, 3D, Sonido, Velocidad, Sistema) in a vertical list on the left that
  L1 / R1 and the mouse move through, and the chosen page in a framed panel on the right.
- **Sincronizar la tarjeta gráfica no longer slows high refresh down.** With vsync, its glFinish
  after presenting made some drivers wait for one more refresh, so the loop lost every other one
  and the game and its music went slow. It now waits before presenting, starts off for everyone
  (`gpu_finish`; the old `gpu_sync` is not read), and if the loop still misses refreshes it
  switches it off by itself, then the frame delay, with a notice.
- **Run-ahead and the input lag measurement no longer slow games down.** Both saved and loaded
  the game's state every frame compressed (and every load compressed a backup too): on the Super
  Nintendo run-ahead 1 took 11 of the 16.7 ms a frame has, and the measurement more, so games
  and their music went slow. They now keep uncompressed snapshots in memory (run-ahead 1 on
  Super Mario World: 11 ms to 4 ms a frame). The measurement only runs on turns with time to
  spare, and a computer that falls behind with run-ahead gets one frame less, with a notice.
- **Sacar canciones: Kirby's Dream Land 2 (Game Boy) now gives its whole soundtrack, 34 songs
  instead of one.** The game asks for a song through a routine that is only a `JP HL` (a bank call),
  so the routine itself was never seen being called and its song numbers never tried. A routine
  whose first instruction is a jump now hands the call on to where it jumps, both in the
  extraction and in the synthesizer's watch of the live game. Other Game Boy games give the same
  songs as before.
- **Input lag: measured for each game, and cut.** While a game is played, plumemu measures by
  itself how many frames it takes to show a press (RetroArch's frame-advance method, a little each
  frame so the game never stops) and keeps it per game. Speed > *Run-ahead medido* can then be
  turned on where there is lag to remove: each measured game runs ahead by exactly its lag (up
  to 4). New latency settings: *Retardo de fotograma* (frame delay) and *Sincronizar la tarjeta
  gráfica* (glFinish) for high refresh with vsync, and Sound > *Latencia del sonido* (25 to 80 ms;
  it was always 50). `plumemu-lag` measures without a window, from a savestate, and times
  run-ahead's cost. See [docs/input-lag.md](docs/input-lag.md).
- **Synthesizer: holding Kirby's inhale no longer brings in a cymbal.** The game's drum noise also
  plays the inhale; each long hold counted towards how long that noise rings, until the hi-hat
  came out as an open hat and a cymbal. A noise held more than a second and a half is a sound
  effect now and does not count.
- **Hotkey K switches the music between Original and Synthesizer** while playing (M is the mute),
  with a notice on screen. It can be rebound in the controls window like the other hotkeys
  (`music_mode` in the controls file).
- **Synthesizer: Game Boy bass is softer, and a sound effect no longer turns a hi-hat into a
  cymbal.** A bass in the low register is now a finger bass (the synth bass buzzed over the tune
  with the wave channel's bright waves), and a noise held a moment or two three times by an effect
  (Kirby's swallowing, let go) stays a closed hi-hat: the rules need four held notes before they
  take it for an open hat or a cymbal.
- **`plumemu-mcp`: plumemu as an MCP server.** An AI client (Claude Code, Claude Desktop...) can
  load a game of any console, run frames, push the buttons of players 1 and 2, take screenshots,
  read and write RAM, search it for a value (lives, health...) and save and load states, over
  stdio. Made for debugging and testing, for a model that plays as player 2 in slow games, and
  as the way to study a game's RAM before writing a fast bot. Bots (`define_bot`, `set_bot`) are
  JSON rules over the game's RAM that the emulator plays by itself on every frame, with no model
  in the loop. In the window, Game > Player 2 with a bot loads a bot file (`game.bot.json` next to
  the game loads by itself) and plays player 2 with it; a small robot shows while the game has one.
  See [docs/mcp.md](docs/mcp.md).
- **3D shelf: a real Vectrex.** The Vectrex in the library's 3D view is now the model by Sanic
  Team Model Archive (CC BY 4.0, credits in `models/CREDITS-vectrex.txt`) instead of the plain
  black box: 241 mm wide, its screen dark while it is empty and showing the game's cover once a
  cartridge is in, the cartridge going in from its right side.
- **Neo Geo: test button and DIP switches of the MVS.** The pad's R is the board's test button: it
  opens the BIOS menu (difficulty, blood, continues...) while held. The DIP switches (setting
  mode, free play) are in Settings > Console > Neo Geo, per game too, and `--dip` in the headless.
  Only on an MVS BIOS; on AES plumemu says they do nothing.
- **Synthesizer: a wave channel that plays the bass and the tune no longer cuts the tune's notes
  short.** Kirby's Dream Land plays both on one wave (Green Greens), and the rules took it for a
  synth bass, which dies away by itself, so the held notes of the tune faded before the game let
  them go. A voice with a good part of its notes above the bass register is now a bassoon (it
  holds its notes); one that is nearly all bass stays a bass. The chip's own sound, the VGM
  and the score were already right.
- **Super Nintendo: `.fig` and `.swc` ROMs open.** Besides `.sfc` and `.smc`, also inside a zip
  or 7z; the copier's 512-byte header is dropped as with `.smc`.
- **3D shelf: the seams of a whole sleeve are found in the picture.** Where the back ends, the
  spine is and the front starts differs by a few pixels from one scan to the next (a banner or a
  frame runs over into the spine), so a Game Boy, Game Boy Color, Game Boy Advance or NES sleeve is
  now read for the two columns where the picture changes most abruptly and redrawn with the seams
  where the boxes cut it. The front and back no longer leave a strip of themselves on the side;
  when the seams are not clear the old fixed cut is used. NES boxes' faces are a little wider
  and the side narrower.
- **3D shelf: the manual slides out of an opened Nintendo box.** Opening a Game Boy, Game Boy
  Color, Game Boy Advance, NES or Super Nintendo box to see its cartridge now slides the manual out
  past the left edge of the box, more than half of it showing, its cover (its first page once
  drawn) to the front. It no longer rides up behind the flap, where it could not be seen.
- **Illusion of Gaia (Super Nintendo): the place you are in.** Each town, house, ruin or
  dungeon whole, read from the cartridge with its tiles and colours.
- **Illusion of Gaia no longer hangs after its title screen.** The sound chip no longer runs
  ahead of the main processor, so it reads each byte the game sends it when the game has
  written it (the songs reached it garbled and the game waited for an answer forever).
- **3D shelf: whole sleeves, Super Nintendo spines and a real Game Boy Advance cartridge.** A
  whole sleeve downloaded under Medios > Portada completa now wins over a front-only cover in
  the covers folder (Tetris, Tetris Attack). Super Nintendo sleeves are cut at their real
  seams (the spine is 2.8 cm, no longer showing the back's text or the front's band) and
  their boxes lie on the shelf with the spine, the one with the drawing, to the viewer. Game
  Boy Advance games come out of the box as Vxcl's cartridge model (CC BY 4.0, credits in
  `models/CREDITS-nintendo.txt`).
- **3D boxes: the right shape for every system.** A whole sleeve is now cut where its faces
  really are (measured on The Cover Project's scans): the Game Boy, Color and Advance boxes
  are 1.8 cm deep and as wide as their front says, the Virtual Boy's no longer assume a thick
  box, so the cover no longer spreads over the sides. A Super Nintendo sleeve's back is no
  longer upside down (its front and back are the other way up from each other in the scan),
  and its spine is on the bottom edge of the box. A cover with only its front paints the back
  and sides with its own colours instead of leaving them white or stretched.
- **The NES passes all 147 of AccuracyCoin's tests (143 before).** A 2007 read fills the
  read buffer a few dots later, through the PPU's data state machine: while rendering, the
  buffer gets whatever the fetch on that dot reads, the scroll counters move then, and a
  read that lands as a fetch sets up its address leaves that fetch reading through the
  stale octal latch (the "ALE + Read" artifact of boing2k7). Sprite fetching's first dummy
  nametable read uses v from before the horizontal reset. Turning rendering off on a line
  with sprite evaluation corrupts a row of OAM the next time it renders, as on the
  console. A 1-byte DMC sample whose fetch ends just before the bit counter restarts
  halts the processor for one cycle (the implicit DMA abort).

- **The NES plays MMC5 and Konami VRC cartridges.** The MMC5 (Castlevania III, Just Breed,
  Uchuu Keibitai SDF, the Koei games) with its PRG RAM banks, its two sets of CHR banks for
  8x16 sprites, ExRAM as a nametable, as a tile and palette for each background tile or as
  RAM, the fill nametable, the vertical split, the scanline IRQ it finds by watching the
  PPU's reads, the multiplier and its two pulses and PCM. Konami's VRC1, VRC2, VRC3, VRC4
  and VRC6 (mappers 21-26, 73 and 75: Akumajou Densetsu, Contra and Gradius II in Japan,
  Crisis Force, Salamander, Madara...), the VRC6 with its two pulses and sawtooth. Without
  an NES 2.0 submapper, the VRC2 and VRC4 boards are told apart as Mesen does. It passes
  Quietust's MMC5 ExRAM test, Drag's MMC5 CHR bank test and the VRC2a CHR banking test,
  now in Full checks.

- **The NES plays VRC7 cartridges with their FM sound** (mapper 85: Lagrange Point, Tiny
  Toon Adventures 2 in Japan). The six FM channels come from ymfm's YM2413 variant with
  the VRC7's own instrument set.

- **Castlevania: Circle of the Moon (Game Boy Advance): the whole castle.** Its 257 rooms, each
  where the castle's map puts them, read from the cartridge with their tiles and colours, and
  where you are on it.
- **Music to MP3 from scripts.** In `plumemu-headless`, `--extract-songs` (Mega Drive and
  friends) and `--rip-songs` (Game Boy, Color, NES, Super Nintendo) take `--rip-mp3` to write
  each song also as an .mp3 (twice round its loop, faded out), through the Roland sound or the
  synthesizer with `--roland` / `--synth` and in the chips' own sound ("Original sound")
  without them; and `--rip-only LIST` to take just some songs. The PC Engine, WonderSwan,
  Lynx, Neo Geo and Game Boy Advance already wrote .mp3 files. `--list-songs` only lists them
  (number, length, loop). `--mp3-bitrate`, `--mp3-loops`, `--mp3-fade` and `--mp3-max` set
  the quality, the times round the loop, the fade and the longest length of every MP3.
- **Bit rate in Exportar a MP3.** The instrument editors' export popup has a "Calidad"
  selector (64 to 320 kbps, 192 by default) that the settings remember (`[audio] mp3_bitrate`).

- **Final Fantasy II (WonderSwan Color): every town, castle and dungeon.** The map you are in,
  whole, as the game unpacks it, with its tiles and colours. Its world is not read yet.
- **Final Fantasy (WonderSwan Color): the whole world, and every town, castle and dungeon.**
  The first map for the WonderSwan: the world whole (255 by 255 squares), and the map you
  are in, read from the cartridge with the tiles and colours the game has loaded for it.
- **Every setting from the command line.** `--set section.key=value` (repeatable) gives any
  setting of plumemu.ini for that run only, without touching the file; keys it does not know
  are refused. Shortcuts for the usual ones: `--no-sprite-limit`, `--auto-save-on-exit`,
  `--auto-load`, `--auto-save-minutes N`, `--volume N`, `--mute`, `--scale`, `--window-scale`,
  `--run-ahead`, `--rewind`, `--overclock`, `--language` and `--ui-size`. `--help` lists them
  and `--help-set` prints every setting with its default and what it does.
- **Automatic state.** Two options in the Estado menu: "Guardar estado al salir" saves a state
  when the game is closed (or another replaces it) and "Cargar último estado al iniciar" loads
  it when the game is opened. It has a slot of its own, so the ten manual ones are untouched.
  "Autoguardado cíclico" rewrites that same state every 1 to 30 minutes while playing.
- **Vampire Killer: every stage whole.** The first map for the MSX: the stage being played,
  all its screens side by side in the game's own order, with the castle's tiles and colours
  (and the prologue at the gate). The cartridge is found by its code, whatever the file is
  called.
- **Mega Man X2 and X3: every stage whole.** The stage being played, scene by scene as the
  game unpacks it (the American cartridges, now that the Cx4 needs no firmware). Their far
  backgrounds are not read yet.
- **Mega Man X2 and X3 without cx4.rom.** The Cx4's table of constants is now built from its
  formulas, word for word the chip's own (the same CRC as cx4.rom), so these two games run
  with no firmware file, exactly as with it.
- **Dragon's Curse: every room, whole.** The room being played, all its screens side by
  side, as the game unpacks them, with the room's own tiles and colours (the American
  card).
- **3D shelf, NES and Super Nintendo boxes and cartridges.** A Super Nintendo sleeve scanned
  stacked (front, spine, back) now shows its back on the box, not a bare black card. A box
  whose cover is only the front no longer gets a strip of the picture on its spine, but the
  colours of its edge; and an NES sleeve is split into back, spine and front by the spine's
  width, so a wider (European) front leaves nothing of itself on the spine, and its box is as
  wide as that front. The cover on an NES cartridge is cut at the sides to the label's shape
  instead of squashed, and the strip above its label no longer reads "Mike Tyson's Punch-Out!!".
- **Media and video from the game's panel.** A "Medios..." button right under Jugar opens
  what was downloaded from ScreenScraper (covers, sleeves, screenshots, videos...), and
  when the game has its video a play button shows it in a window in front of everything,
  with sound, pause, restart and volume (Space pauses, Esc closes). On Windows it plays
  with Media Foundation; elsewhere it opens the file with the system's player.
- **Sacar canciones: Golden Axe and Mr. Driller (WonderSwan Color) give their music.**
  The hunt now tries a routine that queues the request with its other registers as the
  game set them (Golden Axe asks with "play" in AL and the song in DL: 76 songs), and
  looks at the WonderSwan's high registers too (Mr. Driller's song goes in DH: 12 songs).
- **Neutopia II: the houses, the caves and the labyrinths.** Besides the overworld, each
  of the game's other three maps whole: every house and cave, and both maps of
  labyrinths, each part with its own tiles and colours; the screens no room uses are left
  black.
- **Mega Man X: every stage whole, with its background.** The stage being played, scene by
  scene as the game unpacks it, and its far background as a scene of its own (the American
  cartridge). Parts of a stage that load other tiles further on come out with the tiles
  loaded now.
- **Wonder Boy III: The Dragon's Trap: every room, whole.** The room being played, all its
  screens side by side, as the game unpacks them, with the room's own tiles and colours (the
  Master System cartridge sold in America and Europe).
- **Wario Land 4: every room of every level, whole.** Read from the cartridge: the room
  being played with its three layers in the game's order (the translucent ones blended), and
  its far background as a scene of its own. Every passage's levels and bosses (the
  cartridge sold in America and Europe).
- **Overdrive 2 (Titan's demo) shows almost every scene as it should** (plumsg #205). The
  Mega Drive's VDP now has its test register at $C0001C: the demo forces a layer onto
  the picture with it to blend planes and sprites (the greetings, the arcade, the
  checkerboards and the tunnels were garbage). In 128 KB VRAM mode each word writes one
  byte in one slot, at the address the hardware gives it, which the demo's fast 8-bit
  DMA uploads count on (the OVERDRIVE logo and the coloured tunnel at the end). The
  arcade scene still shows black bands at times: it opens the bottom border and keeps
  its HINT chain going across frames, which plumemu does not follow yet.
- **More accuracy tests, and what they found fixed.** The Z80 (Master System, Game Gear,
  Mega Drive, ColecoVision, MSX, Neo Geo) passes ZEXALL and all of SingleStepTests' Z80
  tests: the undocumented flags of LDIR, CPIR, INIR and OTIR when they go round again, and
  those of SCF and CCF after another instruction, are now the real chip's. The NES's
  processor passes SingleStepTests' 2A03 tests, and AccuracyCoin runs (118 of its 147
  tests pass). The Game Boy runs SameSuite, age, Mealybug Tearoom and gbmicrotest as well
  (506 tests pass), and the Color's PCM12 and PCM34 registers read what the sound channels
  put out.
- **The SNES passes gilyon's 65816 test, and the Game Boy Advance jsmolka's tests.** On the
  SNES, (dp,X) in emulation mode with the direct page off a page boundary reads its
  pointer as the real chip does. The Game Boy Advance passes all of jsmolka's tests (ARM,
  Thumb, memory, BIOS calls, saves) with the BIOS plumemu stands in for.
- **The NES passes 134 of AccuracyCoin's 147 tests (118 before).** Writing to 2002 no
  longer writes to the PPU's memory (it corrupted the palette or VRAM, and bumped the
  address). The pads are strobed on the APU's "put" cycles only, and a read while
  strobed no longer shifts them. A 4015 read clears the frame IRQ on the next "get"
  cycle, and the flag shows for two cycles even with the IRQ inhibited. On the DMC: a
  4010 write as the timer reloads takes effect at once, a sample started by 4015 waits
  for its own delay, and a DMA reading over 4015 or the pads mixes with them as on the
  real console. SHA, SHX, SHY and TAS store the plain register when a DMA halted the
  processor just before the write. A write to 2004 while rendering aligns OAMADDR, and
  2002 reads the sprite flags a moment after VBlank.
- **The NES passes Holy Mapperel on every board it knows.** It runs Action 53 (mapper 28),
  Holy Diver and Cosmo Carrier (mapper 78), and TxSROM (mapper 118, the MMC3 whose CHR banks
  pick the nametables). On SNROM boards, CHR bank 0's bit 4 turns the PRG RAM off, as it
  does on the board.
- **The WonderSwan passes FluBBa's CPU and hardware tests.** The V30MZ now does what
  WSCpuTest measured on the console:
  - Shift and rotate counts are taken modulo 32, and the flags follow the console's rules.
  - DAA, DAS, AAA and AAS set their flags as the console does. AAM and AAD use their second
    byte instead of always 10.
  - The multiplies and divisions set their flags as the console does. That includes the
    multiply zero flag, which differs between the Color and the mono model, and the flags a
    division leaves when it faults. IDIV faults on a quotient of -128, and 0x8000 / 0 gives
    0x81 (0x80000000 / 0 gives 0x8001).
  - A register operand to LEA, LES, LDS or a far CALL or JMP picks one of the console's
    extra addressing modes.
  - FE /2-/6 work as FF; F6/F7 C8 and FF /7 do nothing.
  - A far CALL pushes the return address before it reads where to go.

  WSHWTest found these:
  - A timer counter at 1 raises its interrupt even with the timer off.
  - Every I/O port reads back only the bits the console keeps.
  - The interrupt base, 0xA0 and the serial port behave as on the console.

  From WSTimingTest, segment prefixes take no time, and IN AL,imm, INS/OUTS, POPA, BOUND,
  DAS, IMUL imm and MOV r,seg take the console's cycles.
- **The Super Nintendo passes blargg's SPC tests** (the sound processor's instructions,
  timers and memory timing). spc_dsp6 is listed as a known failure: it times the DSP's BRR
  reads to the cycle, and plumemu's DSP works a sample at a time.
- **The NES passes 143 of AccuracyCoin's 147 tests (134 before).** The PPU's sprite
  search treats OAMADDR as the chip does, misaligned addresses included, and sprite 0 is
  whichever sprite the search starts on. Each sprite is fetched through the secondary OAM
  address, so toggling rendering mid-line can freeze or shift it, and the pre-render line
  draws leftover sprites on line 0. A 2001 write takes effect a few dots later, sprite X
  counters keep counting with rendering off, and 2004 reads what the sprite search reads.
  The four left (an implicit DMA abort, OAM corruption, and two PPU address-bus latch
  tests) are listed as known failures.
- **The Game Boy Advance's processor passes SingleStepTests' ARM7TDMI tests.** Multiplies
  that set the flags now leave the carry the real chip's multiplier does (from zaydlang's
  model of it), where they used to keep the old one. The tests' UNPREDICTABLE
  instructions are not run.
- **The Game Boy's and the PC Engine's processors pass SingleStepTests' tests too.** On the
  PC Engine, TMA with more than one bit ORs the MPRs it picks, and SBC in decimal mode
  works digit by digit as the 65C02 does, without touching V (nor does ADC).
- **Zelda: Oracle of Seasons and Oracle of Ages: every dungeon, floor by floor.** Each floor
  whole, its large rooms where the dungeon's map puts them, laid out by the game's own
  routines like the overworld.
- **Neutopia II: the whole overworld, the first PC Engine map.** Its 16x16 screens read
  from the cartridge as the game unpacks them, each part of the world with the tiles and
  colours the game's own routines load for it (the American card).
- **Zelda: Oracle of Seasons and Oracle of Ages: the whole overworld.** Holodrum (each part in
  the season it has when Link walks in; the one he is in, as it is now) and Subrosia; Labrynna
  in the present and in the past. Each room laid out by the game's own routines, with its
  graphics and colours, read from the cartridge (the American one).
- **Metroid II: each area whole.** The part of the map the camera can scroll over, every
  screen of it, with the tiles and the shades the game has loaded; the rooms of other parts
  that share the map, behind doors, are left out.
- **Castlevania: Aria of Sorrow and Harmony of Dissonance: the whole castle.** Every room where
  the castle's map puts it, read from the cartridge (the American one), at half size: Aria of
  Sorrow's castle with the Chaotic Realm, and Harmony of Dissonance's castle A or B, the one
  being played. The far backgrounds are left out.
- **Super Metroid: each area whole.** Crateria, Brinstar, Norfair, the Wrecked Ship, Maridia and
  Tourian drawn with every room where the area's map puts it, read from the cartridge (the
  American and Japanese one; the others, and Ceres, still show the room being played). The
  larger areas are drawn at half size, and the far backgrounds from the library are left out.
- **The Vectrex.** Its 6809, its VIA and its AY-3-8912, and the beam: plumemu follows it as
  the integrators move it and draws its lines, with the phosphor's glow and a little of the
  frame before. Each game's overlay goes over the screen if it is beside it (`game.overlay.png`)
  or in an `overlays` folder (`game.png`), and can be hidden (Console menu). It needs the
  console's BIOS (chosen in the BIOS window, or `vectrex.bin` beside the game). It has its own
  tab, its place on the 3D shelf, savestates, netplay, achievements and cheats (`C880:09`).
- **The Virtual Boy.** Its V810, its VIP (the worlds: normal, H-bias, affine and objects, drawn
  into each eye's frame buffers) and its sound, with the cartridge's battery saves. The two
  eyes show at once in red and cyan for anaglyph glasses, or one of them alone in red (Console
  menu). It sits in the Nintendo tab, on the 3D shelf with its stand and visor, with
  savestates, netplay, achievements and cheats (`1A2B:09`, an address of the RAM and its byte).
  The controller's right cross goes on pad 2's cross.
- **Whole maps of Pokémon Gold, Silver and Crystal, the Game Boy Advance Pokémon and both
  Metroids for the Game Boy Advance.** Read from the cartridge the first time a place is
  entered: all of Johto, or of Kanto, outside, every town and route where its connections put
  it, with each town's roof and the colours of the time of day, and each indoor map; all of
  Hoenn (Ruby, Sapphire, Emerald; at half size, it is that wide) or of Kanto and each Sevii
  island (FireRed, LeafGreen) outside, and each indoor map; and each area of Metroid:
  Zero Mission and each sector of Metroid Fusion whole, every room where the game's own map
  puts it. The American cartridges.
- **Whole level maps of fourteen more games.** Mega Man 3 (the Robot Masters', Doc Robot's and
  Wily's stages), Mega Man 4 and 5 (every stage with all its paths, the branches included, and
  Cossack's, Proto Man's and Wily's castles), Mega Man 6 (every stage with its paths, Mr. X's
  fortress and Wily's castle, put together from the objects that move the screen), Castlevania
  (every stage, its two parts one under the other), Sonic the Hedgehog 2 and Sonic Chaos for
  the Master System and Sonic Triple Trouble for the Game Gear (every act), Pokémon Red, Blue
  and Yellow (all of Kanto outside, each town and route where its connections put it, and each
  indoor map), A Link to the Past (the whole Light World and Dark World, and each room
  indoors), Donkey Kong Country (every level) and Super Castlevania IV (each part of each
  block, as the game holds it while it is played). Each is read from the game's own data, as
  the ones before.
- **The Minish Cap, the first Game Boy Advance game with level maps.** All of Hyrule's
  overworld at once, and each dungeon and each set of houses and caves with all its rooms,
  read from the cartridge the first time one of its rooms is entered: the ground and what
  stands over it (tree tops, roofs), each room with its own graphics and colours.
- **The live level map works with Game Boy Advance backgrounds.** It keeps the scenery the
  player walks on and leaves out the status bar and layers that move on their own, such as
  Minish Cap's clouds.

- **More games with whole level maps.** Sonic the Hedgehog for the Master System (every act,
  and the special stages), Yoshi's Island (each area of each level, read from the game as
  the Super FX leaves it), Mega Man 2's Wily castle stages besides the eight Robot Masters',
  and Super Mario World's overworld map besides its levels.
- **Ayuda > Juegos con mapas de niveles.** A table for each system with the games whose
  levels plumemu reads whole, and what comes out of each.
- **The level map opens in a window of its own.** Juego > Mapa del nivel (N), or Jugar con
  el mapa in the library, shows the map in a separate window, to put next to the game or on
  another screen. Volver a la ventana del juego, in its menu, brings it back over the game,
  and it keeps opening there until En otra ventana is picked again.
- **Metroid's songs (NES).** Sacar canciones gave only one of Metroid's songs, and not well:
  Metroid keeps a copy of its sound driver in each area's bank, with that area's music, and
  the copy running in the other bank was taken for the game, so the bytes the game asks for
  its songs with were missed. A copy of the driver (the same code at the same address in
  another bank) now counts as the driver, and every number is asked for again with each
  copy's bank mapped in: Metroid gives 11 songs.

- **The emu everywhere.** The installer's pages (the big image on the first and last ones and
  the small one in the corner of the rest) show the pixel-art emu instead of the plum, and
  the main logo carries it next to the PLUMEMU marquee: on the start screen, in Acerca de
  and at the top of the README.
- **A new icon: an emu with a plum, in pixel art.** plum-emu: the window, plumemu.exe, the
  installer, the AppImage and the start screen show an emu holding a plum in its beak,
  drawn in pixels with a 24-colour palette and a dark outline, with each size of the Windows
  icon (16, 24, 32, 48, 64, 128 and 256 px) made on its own so it still reads in the
  taskbar. On the start screen and in Acerca de it is enlarged with square pixels.
- **Only the games with maps.** A Con mapa box next to the library's search box leaves only
  the games whose whole levels plumemu reads (the ones with the map icon), to play with the map.
- **The Roland sound keeps the game's balance between instruments.** Each instrument came
  out as loud as the SoundFont has it, not as the chip plays it: in Sonic 2's second song
  the melody, on strings, sounded some 8 dB under the bass and the snare. Now each one
  (an FM instrument, a PSG tone or the noise, for what it plays as and in each octave) is
  measured once, alone, on the chip and on the SoundFont, and its notes are brought to the
  chip's loudness; that song's instruments stay within about 3 dB of the original. The
  PSG no longer starts at half volume, which this does better. Velocities and expression
  are played as a GM module plays them (their squares as the gain), so a song exported to
  MIDI keeps the same balance. Games with a YM2413 are left as they were.
- **Genres in the library.** A Géneros button next to the search box lists every genre of
  the tab's games, with how many have each one and the subgenres under their genre
  ("Plataformas / Corre y Salta"): tick several to see the games with any of them, or with
  all of them. The chosen ones show as tags to take off. The genres come from the
  ScreenScraper sheets already downloaded (read from disk, up to six per game), else from
  libretro-database's, and Géneros..., in a game's menu (or Cambiar... in the details
  panel), sets them by hand, with tags of your own; those go in plumemu.ini. The list view's
  Género column and the sort by genre use them too.
- **Sacar canciones in the instrument editor for every console that has it.** The editor
  opened without the game for the Neo Geo, the Game Boy Advance, the PC Engine, the
  WonderSwan and the Lynx, so its Sacar canciones button never showed: their songs could only
  be taken out from Sonido > Sacar las canciones de este juego, with the game running. Now
  the editor (from the Sonido menu or the game's menu in the library) opens with the game,
  offers its Sacar canciones with its progress, and lists the songs already taken out, each
  opened with a double click in the system's player.
- **Controls for each console.** Opciones > Controles has a Consola list: Todas keeps the
  general buttons (and the hotkeys), and each console shows its own page with how many ports
  for pads it has (none on a handheld), what can be plugged into each one (the Mega Drive's
  3 or 6-button pads and Menacer or Justifier, the Master System's pad, Light Phaser or
  paddle, the NES's Zapper, the Super Nintendo's Super Scope, the PC Engine's multitap...),
  and its buttons by their own names (the Game Boy's A, B, Start and Select; the PC Engine's
  I, II, Run...), only those it has. "Botones propios de..." gives a console buttons of its
  own for all its games, kept in `controls/<console>.ini`; a game's own still go first. The
  Consola menu shows only the ports of the running game's console, and a game's options
  (Puertos de mando and its Controles tab) only what its console takes. The ports are kept
  per console in plumemu.ini (`ports_megadrive = 6, menacer`...); the old `pad1`, `pad2` and
  `nintendo_pad2` are read onto the consoles they were for. `--controls` opens the window on
  the game's console (or `--controls nes`, any console by its key). Each console, port and
  thing that can be plugged in has a picture: the console's own pad as ScreenScraper has it
  (fetched once, when it has your account), photos of the 6-button pad, the Menacer, the
  Justifier, the Light Phaser, the Zapper and the Super Scope built into plumemu (from
  Wikimedia Commons), and plumemu's own drawing for the rest.

- **Metroid Fusion's songs.** Sacar canciones gave only 7 of Metroid Fusion's songs, its sound
  effects' table: its song headers keep a number in their second byte, which was taken to
  mean "not a song". Now it gives 55.
- **Art of Fighting's songs.** Sacar canciones found none in Art of Fighting: its sound
  program plays nothing until the game tells it 0x07 after resetting it. When a game gives
  nothing, the ripper now tries again telling it, after each reset, what the game told it
  at boot before any sound (not always: Metal Slug's 0x04 would stop its songs), and Art of
  Fighting gives 29 songs.
- **High refresh (100/120 Hz).** Opciones > Vídeo > Refresco alto: on a monitor of 100 Hz or
  more, with vsync, each console frame is shown on two refreshes, without the stutter of
  pacing 60 frames on a faster monitor. PAL games (50 Hz) ask the monitor for 100 Hz in
  fullscreen when it has that mode; the Neo Geo (59.18 Hz) runs a hair faster, at 60. With
  black frame insertion (BFI) the second refresh is black: less motion blur for a darker
  picture. Off in netplay, and off by itself if the driver will not wait for the monitor.
  The instrument editor's song player keeps its pace with PAL games too.

- **Encrypted Neo Geo sets.** MAME's sets of the later cartridges, whose sprites (with the
  fix layer at their end), Z80 program and samples are encrypted by the NEO-CMC (CMC42,
  CMC50) and NEO-PCM2 chips, are now decrypted as they load, as MAME does: Zupapa!, Ganryu,
  Strikers 1945 Plus, Prehistoric Isle 2, Bang Bead, Nightmare in the Dark, Sengoku 3, The
  King of Fighters 2001 and 2000 (its unencrypted-program set), Metal Slug 3 and 4, Rage of
  the Dragons, Pochi and Nyaa, Jockey Grand Prix and the other sets whose program is not
  encrypted too. And the games whose 68000 program is encrypted as well, by the NEO-SMA (with
  its own ROM, `ka.neo-sma`...), the KOF 2002 board or the NEO-PVC: The King of Fighters '99,
  2000, 2002 and 2003, Garou, Metal Slug 3 and 5, SNK vs. Capcom, Matrimelee and Samurai
  Shodown V and V Special. Their bootlegs, each scrambled its own way, still need a
  decrypted set or a .neo. Garou's home cartridge (garouh) now banks as its own SMA does.
- **The level map follows the player into the next level.** Over the game, entering another
  act or area reads that one from the game too (or goes back to it if already read), instead
  of staying on the first. Jugar con el mapa no longer also captures frames for games it can
  read (the game was not loaded yet when it chose), which cost time every frame.
- **Map viewer.** Juego > Visor de mapas shows the maps saved for every game, with their
  thumbnails, to drag and zoom without playing, and saves enlarged copies (x2 to x4). The
  levels read from the game are now kept there by themselves. `--maps viewer` opens it.
- **The map in its own window.** En otra ventana (in the map's menu or the window's buttons)
  takes the map out to a window of the system's own, to put on another screen; closing it
  closes the map. `--maps window` opens it so.
- **Neo Geo instruments.** Sacar las canciones de este juego, with a Neo Geo game, also
  writes each song as a MIDI (`Canción 01.mid`) and the game's instruments as
  `Instrumentos.sf2`, the SoundFont the MIDIs play with, as for the Game Boy Advance: the
  four FM channels' notes with each FM patch an instrument sampled from the chip, the SSG's
  squares, the ADPCM-B samples at the pitch they are played at and the ADPCM-A samples as a
  drum kit on the tenth channel, with the song's loop between the markers `loopStart` and
  `loopEnd`. `plumemu-headless --rip-songs` writes them too (`song01.mid`, `instruments.sf2`).
- The SoundFonts written for the Game Boy Advance's songs end their preset list as the
  format asks: some players read past the last instrument before.
- **Neo Geo songs as MP3 too.** Sacar las canciones de este juego (and the library's batch
  and `plumemu-headless --rip-songs`) saves each Neo Geo song as an MP3 next to its .vgz, as
  with the other consoles: twice round its loop and faded out, or once through if it ends.
- **Neo Geo song loops.** Songs whose sound program never comes back to the same memory
  (Metal Slug's gives each note the next free channel, and its tempo is not a whole number
  of the chip's timer ticks) now get their loop, found from their notes: the FM, ADPCM-A and
  ADPCM-B key-ons, whatever channel plays them, the same again a little earlier or later.
  Metal Slug went from no song with a loop to 21 of 56.
- **Neo Geo sound timing.** The YM2610 keeps up with the Z80 all the time, not only when the
  Z80 touches it, so its timers interrupt the sound program on time: tempos no longer
  wobble.
- `plumemu-headless --rip-songs` with a Neo Geo game creates the output folder.
- **Paprium's X, Y and Z buttons work.** The Mega Drive's 6-button pad counts TH rising
  edges, as the real one does, not falling ones. Paprium leaves TH low between reads, and
  counting falls it never saw the 6-button pad's 0000, so it read it as a 3-button one.

## 0.0.11-alpha

- **Level maps.** Juego > Mapas de niveles makes a map of each level while it is played:
  the background of every screen passed through, laid where the camera was (followed by
  matching each frame against the last), without the player, the enemies or the score bar,
  and with a new scene at each cut. Each scene has a thumbnail; the map can be dragged,
  zoomed, and saved as PNG (with or without the back plane, transparent, at x1 to x4).
  For Sonic the Hedgehog 1, 2 and 3, Sonic & Knuckles and Super Mario Bros. the whole level
  is read from the game itself instead (Leer el nivel del juego): the Sonics' layouts, chunks
  and blocks from work RAM with the VDP's tiles; Super Mario Bros.' areas laid by the game's
  own routines, column by column, from a savestate it goes back to. Those games carry a
  map icon in the library and a Jugar con el mapa entry. While playing, N (or the F4 menu,
  or Juego) shows only the map over the game, translucent if wanted and centred on the
  player, with the screen framed on it. `--maps` and `--maps read` open it from the command
  line, and `plumemu-headless --map` / `--read-level` save maps without a window.

- **Lynx music.** Sonido > Sacar las canciones de este juego, with a Lynx game, takes out
  its songs the way the PC Engine's and the WonderSwan's are: each as `Canción 01.vgz`
  (Mikey's sound registers, VGM 1.72, as VGM players play them) and `Canción 01.mp3`, with
  the boot ROM chosen in Consola > BIOS. Sacar la música de todos los juegos does the
  library's Lynx games too, and `plumemu-headless --rip-songs` takes them out.
- **WonderSwan music.** Sonido > Sacar las canciones de este juego, with a WonderSwan or
  WonderSwan Color game, takes out its songs the way the PC Engine's are: each as
  `Canción 01.vgz` (the sound chip's ports and its waveforms in RAM, as VGM players play
  them) and `Canción 01.mp3`. The hunt for how a game asks for its songs is now one for
  every console whose music plays from an interrupt. Sacar la música de todos los juegos
  does the library's WonderSwan games too, and `plumemu-headless --rip-songs` takes them
  out. The hunt also got better at real games: it tries first the bytes the sound program
  takes its number from and clears, it only counts a way that makes songs (sounds on two
  voices or more), it keeps apart what plays without asking for anything, it finds loops in
  songs played over a stream of samples, and the interrupts keep running when the game had
  them held off. Bonk's Adventure gives 36 songs and Soldier Blade 23; of the WonderSwan
  Color games tried, Final Fantasy gives 15, while Golden Axe and Mr. Driller give none yet.
- **PC Engine music.** Sonido > Sacar las canciones de este juego, with a HuCard, takes
  out every song of the game: the game runs for a while (Run pressed now and then) while
  plumemu watches how its main program asks its sound program for music (a routine called
  with the song's number, or a byte of RAM the interrupt reads), then asks for every number
  in turn with only the interrupts running and records what sounds, until the sound
  program's memory repeats (the loop) or it falls silent. Each song is saved as
  `Canción 01.vgz` (the PSG's writes, with its loop, as vgmrips.net keeps the PC Engine's
  music) and `Canción 01.mp3` (twice round its loop and faded out); sound effects and
  repeats are left out. Sacar la música de todos los juegos does the library's HuCards too,
  and `plumemu-headless --rip-songs` takes them out. Not the CD games: their music is CD
  audio.
- **Game Boy Advance music.** Sonido > Sacar las canciones de este juego, with a Game Boy
  Advance game that plays its music with Nintendo's sound driver (m4a, "Sappy": most of
  them), reads its scores straight from the cartridge, without running the game: each song
  is saved as `Canción 01.mid` (its tracks, tempo, instruments and loop, marked with
  `loopStart` and `loopEnd`) and `Canción 01.mp3` (played as the console plays it: its
  samples, the Game Boy's square, wave and noise channels, key splits and drum kits, with
  their envelopes, twice round its loop and a fade), and the game's instruments as
  `Instrumentos.sf2`, the SoundFont its MIDIs play with. Sound effects are left out and each
  song comes once. Sacar la música de todos los juegos does the library's Advance games
  too, and `plumemu-headless --rip-songs` takes them out. Checked against the console:
  Golden Sun's and Pokémon FireRed's songs come out with the same notes and tempo.
- **The Sound menu** only shows the instrument editor and the options to take music out
  with the consoles whose music plumemu takes out (for now Sega's cartridges, Nintendo's
  consoles, the Neo Geo, the PC Engine's HuCards, the WonderSwan and the Lynx): never with the
  oldest (Atari 2600, 5200, ColecoVision, MSX) nor with the discs (Mega CD, PC Engine CD,
  MSU-MD), whose music is CD audio.
- **Atari 5200.** In the Atari core: the 6502 at 1.79 MHz, ANTIC (the display list with its
  character and map modes, scrolling, the players' and missiles' graphics and its
  interrupts, the cycles it takes from the processor, WSYNC), the GTIA (colours, players and
  missiles with their sizes, priorities and collisions, the GTIA's own modes, the triggers)
  and the POKEY (its sound, timers and interrupts, the keypads and the analogue sticks).
  Cartridges of 4 to 32 KB, the 16 KB ones with one chip or two (told from their code).
  They start with Atari's BIOS (`5200.rom`, chosen in Console > BIOS or left beside the
  game) or, without it, with plumemu's own: written from scratch with the same entry points
  and RAM vectors, it shows the cartridge's title and runs the interrupts the way games
  expect. The stick is the cross (at its ends and centre), A and B the top and bottom fire
  buttons, and the keypad's keys games use most are on the rest (Start, Select Pause, Y 1,
  X 2, L `*`, R `#`). `.a52` files, and `.bin` ones told by how they end, also in a `.zip`,
  under the Atari tab, the console and its wide cartridges on the 3D shelf, states,
  rewind, netplay and RAM cheats (`0310:09`). Tried with Ballblazer, Rescue on Fractalus!,
  Pitfall!, H.E.R.O., Megamania, QIX, Pengo, Gremlins, Space Dungeon, The Dreadnaught
  Factor and the Sinistar conversion.

## 0.0.10-alpha

- **ColecoVision.** A new core in `coleco/`: the Z80 (the Mega Drive's), the TMS9918A, the
  SN76489 and the two controllers with their keypads, whose keys go on the pad's other
  buttons (Start 1, Select 2, Y 3, X 4, L `*`, R `#`). Cartridges of up to 32 KB and the
  MegaCart's bigger ones. The games start with Coleco's BIOS (`coleco.rom`, chosen in
  Console > BIOS or left beside the game); without it a few bytes of plumemu's start them,
  enough for the games that do not call the BIOS. `.col` and `.cv` files, also in a `.zip`,
  under their own Coleco tab, the console on the 3D shelf, states, rewind, netplay and RAM
  cheats (`7010:09`).
- **MSX and MSX2.** A new core in `msx/`: the Z80, the V9938 (in the TMS9918A's modes on the
  MSX, all of its own on the MSX2, with its commands), the AY-3-8910, Konami's SCC, the PPI
  with the keyboard, the slots and the MSX2's memory mapper and clock. Cartridges plain or
  with Konami's mappers (with and without the SCC) or ASCII's of 8 and 16 KB, guessed from
  the game's code. The BIOS is [C-BIOS](https://cbios.sourceforge.net/), free, built into
  plumemu: nothing to bring. `.rom` (an MSX cartridge's, by its header), `.mx1` and `.mx2`
  files, also in a `.zip`. They play on an MSX2, which plays the first MSX's games too; a
  `.mx1`, or a game in a folder named `msx1`, plays on the first MSX.
  The joysticks are the pads, and the keys the games use most are on the first pad's
  buttons (A space, B M, Start F1, Select Esc, X Return, Y N, L F2, R F3). Under their own
  MSX tab, the computers on the 3D shelf, states, rewind, netplay and RAM cheats
  (`E010:09`).
## 0.0.9-alpha

- **plumemu starts at once with a big library.** The library's folders were searched
  before the window showed, looking inside every file each time (with some 800 games,
  about 20 seconds of a frozen window; Game Boy Advance zips were unpacked whole just to
  tell their console). Now the search runs in the background, the library says so while
  it looks, and what it finds is kept in `cache/library.txt`: the next start only looks
  into the files that changed. Zips are no longer read whole to list their files.
- **Neo Geo: the protected cartridges play.** Metal Slug 3, The King of Fighters '99 and
  2000 and Garou (their NEO-SMA chip: its banks, its random numbers), Metal Slug 5, SNK vs.
  Capcom and The King of Fighters 2003 (the NEO-PVC: its colours and banks), Metal Slug X
  and The King of Fighters '98 work from their decrypted programs (a .neo). The fix layer's
  banks of King of Fighters 2000 and 2003, SNK vs. Capcom and Garou too: their text and
  life bars were garbled.
- **Neo Geo: the games that stopped at the WARNING screen start.** Metal Slug 2, The King of
  Fighters '96, Samurai Shodown III, Pulstar and others test the board's watchdog at boot
  (a copy without one gets the WARNING); the watchdog is now there: a program that does not
  write 0x300001 for about eight frames starts again, as on the real board.

## 0.0.8-alpha

- **Neo Geo games as `.neo`**, the files of TerraOnion's NeoSD (and MiSTer's): the whole
  game in one file, read as its MAME set would be, in the library and from Abrir.

## 0.0.7-alpha

- **Neo Geo Pocket and Neo Geo Pocket Color.** A new core in `ngpocket/`: the TLCS-900/H
  with its timers, interrupt controller and micro DMA, the K2GE (and the black and white
  K1GE it can be), the T6W28 and its DACs, and the Mega Drive's own Z80 playing the sound.
  There is no BIOS to bring: plumemu does what SNK's does for the games (its system calls,
  its font, the clock) and starts them as it leaves the console. Games save to their
  cartridge's flash as on the real one, kept beside the game's other saves. `.ngp`, `.ngc`
  and `.npc` files, also in a `.zip`, under SNK in the library; a `.ngp` plays on the black
  and white one, in greys. Japanese when the region is Japan, else English. The 3D shelf
  has both consoles, and states, rewind, netplay and RAM cheats (`4A2B:09`) work as on the
  other consoles.
- **Neo Geo music to VGM.** Sound > "Sacar las canciones de este juego" (and the music
  batch of the library) asks the game's sound program for every song number in turn, with
  the 68000 stopped, and writes each song it plays as a `.vgz` (the YM2610's writes and
  only the samples of the V ROMs it plays, as vgmrips.net keeps them), leaving out the
  effects and the repeats. A song whose loop is found loops; the rest are recorded until
  they end or for five minutes. `plumemu-headless --rip-songs DIR` does the same.
- **Neo Geo games no longer show up as Mega Drive games.** Sets whose chips are named
  otherwise than MAME's (`030-p1h.bin`, `257-pg1.bin`, `kf2k1_c1.rom`, `262-c1-08-e0.bin`)
  and clones without their parent beside them went to the Mega Drive's list. Now any
  zip of a set's chips is the Neo Geo's (and hidden when it cannot be played), clones
  find the parents MAME gives them (burningh's is burningf), and a clone with only its
  P1 takes its parent's P2 (sengokh).
- **The pad's Select (Back) is Select again, not the 3D effect,** for those whose
  controls came from plumsg's (Back on the 3D effect, Mode on no button): their file is
  brought to plumemu's, Back on Mode/Select (a coin on the Neo Geo's MVS) and the 3D effect
  on the right stick's click.

## 0.0.6-alpha

- **Game Boy Advance.** A new core in `nintendo/src/core/gba`, written from the hardware
  documentation: the ARM7TDMI (ARM and Thumb, with its prefetch pipeline), the memory
  with its waitstates, DMA, timers, the video (tiled, affine and bitmap backgrounds,
  sprites, windows, mosaic, blending) and the sound (the Game Boy's channels plus the two
  DirectSound FIFOs). Saves in SRAM, Flash or EEPROM, found by themselves, and the
  cartridge clock. With the console's BIOS (`gba_bios.bin`, chosen in Console > BIOS)
  games start with its logo; without it plumemu does what the BIOS would. `.gba` files,
  in a `.zip` or a `.7z`, under Nintendo in the library; the 3D shelf has a Game Boy
  Advance; states, rewind, netplay and RAM cheats (`02001234:0F`, or unencrypted
  CodeBreaker) work as on the other consoles. Taking its music out is still to come.
- **Super Nintendo covers from ScreenScraper**, which come as the whole sleeve (back,
  spine and front, turned a quarter), are set upright and only the front is shown.
- **Neo Geo (AES and MVS).** A new core in `neogeo/`, on the Mega Drive's own 68000 and
  Z80: the sprites with their shrinking and chains, the fix layer, the palettes, the timer
  and the MVS's calendar, and the YM2610 (ymfm's, as the Mega Drive's YM2612: FM, SSG and
  ADPCM-A/B). Games are MAME's `.zip` sets (a clone takes what it lacks from its parent's
  zip beside it); the BIOS is MAME's `neogeo.zip`, which plumemu does not bring: chosen in
  Console > BIOS (AES, MVS or Universe BIOS) or found beside the games, and hidden from the
  library. The library shows the games under SNK with their titles, the 3D shelf has an
  AES, and states, rewind, netplay and cheats (`10XXXX:YY`) work as on the other consoles.
  The sets with encrypted chips (the later ones, from 1999) do not play yet.
## 0.0.5-alpha

- **The library's tabs by maker.** Sixteen consoles no longer fit in one row of tabs:
  after Todos, Histórico and Favoritos come Sega, Nintendo, NEC, Bandai and Atari (only
  those with games), and under each one a row with all of its consoles together and each
  console with games. `system =` in plumemu.ini takes `sega`, `nintendo`, `nec`, `bandai`
  and `atari` too. L/R and Page Up/Down go through the makers and their consoles.
- **The consoles' icons from ScreenScraper.** Downloading from ScreenScraper also brings
  the icon of each console of those games (once, into `screenscraper/_consolas/`), and the
  library's row of consoles shows it.
- **Atari 2600: the `.bin` cartridges.** Many collections name 2600 games `.bin`, as the
  Mega Drive's; plumemu took them for Sega games and they did not show as the 2600's. A
  `.bin` (alone or in a `.zip`) is now looked at: a 2600 cartridge's size and reset
  vectors, and no Sega header, make it the 2600's.
- **Atari: games inside a `.7z`.** plumemu reads .7z archives itself (its own reader of
  the 7z container and of LZMA and LZMA2, no library), so the Atari consoles' games in
  them show in the library and open. The other consoles still take `.zip` only.
- **The library's background.** The Master System grid behind the covers is gone: a
  plain colour or an image of your choice instead.
- **The library leaves out the BIOS that have a game's extension**: the PC Engine CD's
  System Cards (found by what is in them, whatever their name) and files named like a
  BIOS ("syscard3.pce", "Super CD-ROM2 System V3.00 (J).pce", "[BIOS] ...").
- **Cheats from libretro's lists on the PC Engine (HuCards and CD) and the WonderSwan.**
  Their codes write the PC Engine's RAM as 1F0000-1F1FFF and the WonderSwan's with six
  digits (001E24); both are read now, so their cheats switch on. (libretro's Atari lists
  have names but no codes.)

## 0.0.4-alpha

- **PC Engine: the games that check the console's region start.** The pad port's region
  bit was the wrong way round: a Japanese card saw a TurboGrafx-16 (and a TurboGrafx-16
  card a Japanese console), and the games that check it stopped before their first
  screen. The pad also reads its four lines low while CLR is held, as the real one does.

## 0.0.3-alpha

Six new consoles (sixteen in all), and fixes:

- **The PC Engine / TurboGrafx-16.** HuCards (`.pce`, or inside a `.zip`) open like any other
  game: in the library with their own tab, with savestates, rewind, netplay, RAM cheat codes
  (`F80123:09`) and `plumemu-headless`. The console is new code in `pcengine/`: the HuC6280
  processor, the VDC and VCE video chips, the six-channel PSG and the pads with the
  multitap.
- **The PC Engine on the 3D shelf**: a TurboGrafx-16 (tudor13mai's model, CC BY 4.0) with
  the HuCard in its bay at the front, the HuCards and their jewel cases (a tall box for a
  TurboGrafx-16 cover). Without the model, a white PC Engine of simple shapes. Its pseudo-3D
  view works like the others': the background in front of the backdrop, the sprites in
  front of it.
- **The PC Engine CD / TurboGrafx-CD.** Discs (`.cue` with their `.bin`, or `.chd`) of the
  CD-ROM², the Super CD-ROM² and the Arcade Card, with their own library tab: the CD drive,
  CD audio, the ADPCM voice chip, the fader, the backup RAM (saved next to the game) and the
  Arcade Card's 2 MB. They boot from a System Card the user supplies (the 3.0 works for all),
  chosen in Console > BIOS (now one window for the Mega CD's BIOS and the System Card); in
  `plumemu-headless`, with `--system-card`. On the 3D shelf the disc lies on the
  TurboGrafx-16.
- **The WonderSwan and the WonderSwan Color.** Cartridges (`.ws`, `.wsc`, or inside a
  `.zip`) open with their own library tabs, battery saves (SRAM or EEPROM), savestates,
  rewind, netplay, RAM cheat codes (`1A2B:09`), RetroAchievements and `plumemu-headless`
  (`--mono`, `--color`). A game made for the Color runs on one; the others run on it too.
  Vertical games show turned upright, with the keys turned with them. The console is new code
  in `wonderswan/`: the NEC V30MZ processor, the display chip in its grey and colour modes,
  the four-channel sound with its voice and sweep, the EEPROMs and the cartridge's banks.
- **The WonderSwans on the 3D shelf**: the white WonderSwan and the pearl blue Color, held
  horizontally, their cartridge going into the back from above, and the games' boxes.
- **The Atari 2600.** Cartridges (`.a26`, or inside a `.zip`) open with their own library
  tab, savestates, rewind, netplay, RAM cheat codes (`85:09`), RetroAchievements and
  `plumemu-headless`. The console is new code in `atari/`: the 6507 processor (passing all of
  SingleStepTests' 6502 tests), the TIA drawing colour clock by colour clock with its sound,
  the RIOT and the cartridges' bank schemes (F8, F6, F4, FA, E0, E7, FE, 3F, 3E, UA, EF and
  their Superchip versions). NTSC or PAL is told from the game's frames. The L, R and X
  buttons flip the difficulty and colour switches.
- **The Atari 7800.** Cartridges (`.a78`, with or without their header, or inside a `.zip`)
  open with their own library tab, savestates, rewind, netplay, RAM cheat codes
  (`1805:09`), RetroAchievements and `plumemu-headless`. New code in `atari/`: MARIA with its
  display lists, character maps, the 160A/B and 320A/B/C/D modes, holey DMA, kangaroo mode
  and display list interrupts, the processor held while MARIA reads; the TIA's sound and
  the POKEY's (at 4000 or 450, as the header says); the SuperGame banks (with RAM or a bank
  at 4000, and the 144K ones), Absolute's and Activision's. It starts without the BIOS, as
  the BIOS leaves it. The right and left joystick buttons are A and B, Pause is X.
- **The Atari Lynx.** Cartridges (`.lnx`, headerless `.lyx`, or inside a `.zip`) and BLL
  programs open with their own library tab, savestates, rewind, netplay, RAM cheat codes
  (`0310:09`), RetroAchievements and `plumemu-headless` (`--bios`). New code in `atari/`: the
  65SC02 (passing all of SingleStepTests' 65C02 tests), Mikey with its timers, interrupts,
  display, palette and four sound channels, Suzy with its sprite engine (packed and literal
  sprites, scaling, stretch, tilt, the sprite types and collisions), its multiplier and
  divider, and the cartridge's two banks. Cartridges boot from the Lynx's boot ROM
  (lynxboot.img), which the user supplies in Console > BIOS; BLL programs run without it.
  Games held sideways show turned, with the cross turned with them. A and B are its
  buttons, L and R Option 1 and 2, Start is Pause.
- **The Atari Lynx on the 3D shelf**: a black Lynx II standing on its edge, the card going
  into the top of its right grip and the game's cover on its screen.
- **The Atari 7800 on the 3D shelf**: a ProSystem with its silver band and the cartridge in
  the slot on its top.
- **The Atari 2600 on the 3D shelf**: a woodgrain four-switch console with the cartridge in
  the slot on its deck, and the games' boxes.
- **Rounded parts of the built-in 3D consoles** no longer show small spikes at their corners.
- **Super Nintendo covers** scanned with a bit of spine (American and Japanese) no longer
  stand the box upright as if it were a whole European sleeve.
- **The song count in the game's details** no longer jumps between games each frame.
- **More songs found in Super Nintendo games** that ask for them by number: Yoshi's Island
  goes from 5 to 16, Super Mario World from 23 to 33.

## 0.0.2-alpha

Every feature for the nine consoles:

- **Nintendo's light guns.** The NES Zapper and the Super Nintendo's Super Scope, in the
  second port (Console menu or the game's own options), aimed with the mouse like Sega's
  guns. They work in netplay too (the guest holds them) and in `plumemu-headless`
  (`--zapper`, `--super-scope` and `aim X Y` in the script).
- **Light guns in netplay.** The aim travels with each player's pad, so the Menacer and the
  Justifier work over the network as well. The netplay protocol changes: both sides need
  this version.
- **The Partitura with Nintendo's music.** It writes the notes of Game Boy, NES and Super
  Nintendo games, and of the songs their instrument editor plays, with each console's
  channels.
- **Sacar la música de todos los juegos** goes through the Nintendo games of the library
  too.
- The **equalizer** also shapes the Nintendo synthesizer, in the games and in its instrument
  editor, which gets the Equalizer button.
- A Nintendo `.vgm`, `.vgz` or `.spc` opens in Nintendo's instrument editor, also from Sega's
  or with `--instruments --track`.
- The Windows installer builds again.

## 0.0.1-alpha

- **One emulator for Sega and Nintendo.** plumemu opens the games of the Mega Drive, 32X,
  Mega CD, Master System, Game Gear, Game Boy, Game Boy Color, NES and Super Nintendo in
  one window, with one library and one 3D shelf for the nine consoles. Each game gets its
  family's menus: the Roland sound, the Mega CD's BIOS, the light guns and the Partitura
  for Sega; the synthesizer, the Game Boy's palettes and the firmware for Nintendo; and
  each family's instrument editor.
- **Your plumsg and plumnin data comes along.** The first time it opens, plumemu copies
  the settings, controls, per-game profiles, savestates, cheats, covers and sounds of
  plumsg (`plumsg/plumsg`) and plumnin (`plumnin/plumnin`) into its own folder
  (`plumemu/plumemu`), without touching the originals.
- One installer for Windows (with "Open with" for the ROMs of both families) and one
  AppImage for Linux and the Steam Deck. plumsg and plumnin are no longer released on
  their own.
- `plumemu-headless` runs any of the nine consoles without a window, as
  `plumsg-headless` and `plumnin-headless` did.
