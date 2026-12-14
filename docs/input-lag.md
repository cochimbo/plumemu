# Input lag: cómo se mide y qué lo reduce

El retardo entre pulsar un botón y verlo en pantalla tiene dos partes:

1. **El del juego** (el *lag interno*): los fotogramas que el propio juego tarda en enseñar una
   pulsación. Es el mismo que en la consola de verdad: Super Mario Bros. lee el mando en el
   vblank y dibuja el resultado en el fotograma siguiente (1 fotograma); Super Mario World tarda 2.
   Es lo único que el **run-ahead** puede quitar.
2. **El del programa**: lo que va desde que se lee el mando hasta que la imagen sale por el
   monitor (el bucle, la tarjeta gráfica, el compositor del sistema, el monitor) y, para el
   sonido, la cola de audio.

## Medir el lag del juego

`plumemu-lag` (en `build/app/`, también con `PLUM_BUILD_FRONTEND=OFF`) hace con el emulador lo
que la [guía de run-ahead de RetroArch](https://docs.libretro.com/guides/runahead/) manda hacer a
mano con el avance de fotograma: desde el mismo momento corre el juego una vez sin tocar nada y
otra con un botón pulsado, y el primer fotograma cuya imagen cambia es el lag (0: el primer
fotograma con el botón ya lo enseña). Prueba la cruceta y los botones, se queda con el que antes
responde y lo repite desde varios fotogramas seguidos (*fases*), porque un juego lee el mando en
un momento de su fotograma. Como cada núcleo es determinista, sale lo mismo cada vez.

```sh
plumemu-lag "Super Mario World (USA).sfc" --state "Super Mario World (USA).s0" --cost
#   phase 0: 2 frames (a)
#   ...
#   lag: 2 to 2 frames (average 2.00); run-ahead that takes it away: 2
#   run-ahead 0: ... ms a frame (..% of the 16.6 ms there are)
```

- `--state` arranca de un estado guardado de plumemu (los `.sN` de la carpeta `states`); si no,
  `--frames N` corre N fotogramas antes, y `--press F:start` pulsa botones en ellos (para pasar el
  título).
- Hay que medir **jugando**: en una pausa, un menú que no se mueve o una escena no responde nada
  (sale `nothing reacted`) o sale el retardo del menú.
- `--cost` dice lo que cuesta cada fotograma con run-ahead 0 a 4 en ese ordenador.
- `--csv` da una línea por juego, para medir muchos.

La misma medida la hace la ventana sola mientras juegas: tras unos 10 segundos de partida con
el mando en uso, mide un poco en cada fotograma (dos fotogramas de la medida por vuelta, unos
3 segundos en total, sin parar el juego) y guarda el lag de ese juego en `plumemu.ini`
(`[input_lag]`). Si el juego no respondía (una pausa, una escena), lo vuelve a intentar más tarde.
Con lo medido:

- **Velocidad > Run-ahead medido** (`speed.auto_run_ahead`, apagado al principio) solo se puede
  activar en un juego medido que tenga lag que quitar. Activado, cada juego medido corre por
  delante tantos fotogramas como su lag (hasta 4), en vez del run-ahead general. Pasarse no
  adelanta nada y hace que la imagen salte cuando cambia el mando.
- Debajo pone lo de este juego (midiendo, sin medir, sin lag que quitar o N fotogramas) y
  **Medir de nuevo** lo mide otra vez desde ese momento.

### Lo medido

Con los estados guardados de una biblioteca (en partida; se quitan los que estaban en una pausa
o escena). El valor de 0 de la Game Boy y la Virtual Boy viene de dónde corta su fotograma el
núcleo (al empezar el vblank): el juego lee el mando y dibuja en el mismo fotograma de plumemu.

| Consola | Juego | Lag (fotogramas) | Run-ahead |
|---|---|---|---|
| Game Boy | Super Mario Land (World) | 0 | 0 |
| Game Boy Advance | Castlevania - Aria of Sorrow (U) [!] | 2 | 2 |
| Game Boy Advance | Metroid - Zero Mission (U) [!] | 2 | 2 |
| Game Boy Color | Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible) | 1 | 1 |
| Game Boy Color | Legend of Zelda, The - Oracle of Seasons (USA, Australia) | 1 | 1 |
| Master System | Alex Kidd in Miracle World (USA, Europe) (Rev 1) | 0–1 | 0 |
| Master System | Alex Kidd in Shinobi World (USA, Europe) | 1–2 | 1 |
| Master System | Double Dragon (World) | 1–3 | 1 |
| Master System | Ninja Gaiden (Europe) | 1 | 1 |
| Master System | Shinobi (USA, Europe) | 2 | 2 |
| Mega Drive | Aladdin (USA) | 2 | 2 |
| Mega Drive | Altered Beast (USA, Europe) (Rev 2) | 2 | 2 |
| Mega Drive | Castle of Illusion Starring Mickey Mouse (USA, Europe) | 2 | 2 |
| Mega Drive | Castlevania - Bloodlines (USA) (Castlevania Anniversary Collection) | 1–2 | 1 |
| Mega Drive | Comix Zone (USA) (Sega Smash Pack) | 2 | 2 |
| Mega Drive | Contra - Hard Corps (USA, Korea) | 3 | 3 |
| Mega Drive | Dynamite Headdy (USA, Europe) | 2 | 2 |
| Mega Drive | Golden Axe II (World) | 2 | 2 |
| Mega Drive | Golden Axe III | 1 | 1 |
| Mega Drive | James Pond II - Codename - Robocod (USA, Europe) | 2 | 2 |
| Mega Drive | QuackShot Starring Donald Duck (World) (En,Ja) (Rev A) | 1 | 1 |
| Mega Drive | Rocket Knight Adventures (USA) | 4 | 4 |
| Mega Drive | Shinobi III - Return of the Ninja Master (USA) | 3 | 3 |
| Mega Drive | Sonic The Hedgehog (USA, Europe) | 3 | 3 |
| Mega Drive | Sonic The Hedgehog 2 (World) (Rev B) | 4–9 | 4 |
| Mega Drive | Sonic The Hedgehog 3 (USA) | 2 | 2 |
| Mega Drive | Sonic The Hedgehog Spinball (USA) | 2–3 | 2 |
| Mega Drive | Streets of Rage 2 (USA) | 2 | 2 |
| Mega Drive | Teenage Mutant Ninja Turtles - The Hyperstone Heist (USA) | 2 | 2 |
| Mega Drive | Thunder Force IV (Europe) | 2 | 2 |
| NES | Adventure Island II (USA) | 10–11 | 4 |
| NES | Castlevania (USA) (Rev 1) | 1 | 1 |
| NES | Legend of Zelda, The (USA) (Rev 1) | 1 | 1 |
| NES | Mike Tyson's Punch-Out!! (Japan, USA) (En) (Rev 1) | 2 | 2 |
| NES | Super Mario Bros. (World) | 1 | 1 |
| NES | Super Mario Bros. 2 (USA) (Rev 1) | 1 | 1 |
| NES | Super Mario Bros. 3 (USA) (Rev 1) | 1 | 1 |
| Super Nintendo | Castlevania - Dracula X (USA) | 2–3 | 2 |
| Super Nintendo | Donkey Kong Country (USA) (Rev 2) | 2 | 2 |
| Super Nintendo | Illusion of Gaia (USA) | 2 | 2 |
| Super Nintendo | Mega Man X (USA) (Rev 1) | 2 | 2 |
| Super Nintendo | Star Fox (USA) (Rev 2) | 8–11 | 4 |
| Super Nintendo | Super Mario World (USA) | 2 | 2 |
| Virtual Boy | Virtual Boy Wario Land (Japan, USA) | 0 | 0 |
Los conocidos coinciden con la consola: Super Mario Bros. 1, Super Mario World 2. Los que salen
altos (Adventure Island II, Star Fox, Sonic 2 en ese punto) son juegos o momentos que van a
menos de 60 imágenes por segundo, o un estado guardado en una transición.

## El programa

Lo que hace el bucle (`common/src/frontend/main.cpp`) en cada vuelta: lee los eventos (el mando),
prepara los menús, corre el fotograma con el mando de ese momento, dibuja y presenta. Sin
refresco alto no espera al monitor (`SDL_GL_SetSwapInterval(0)`): duerme hasta la vuelta
siguiente y lee el mando justo antes de correr el fotograma, que es lo más tarde posible.

- **Refresco alto (vsync)**: la presentación vuelve en el refresco del monitor y el mando se leía
  en seguida, un refresco antes de verse. **Velocidad > Retardo de fotograma** (`frame_delay`,
  0-12 ms) espera tras el refresco antes de leerlo; nunca más de lo que deja la vuelta más
  lenta de las últimas (con margen), para no perder el refresco.
- **Velocidad > Sincronizar la tarjeta gráfica** (`gpu_finish`, apagado al principio): con vsync,
  `glFinish` antes de presentar para que el controlador no guarde imágenes en cola. Con algunas
  tarjetas hace perder refrescos (el juego y la música van lentos): si el bucle da menos del 80 %
  de los refrescos del monitor, se apaga sola, y después el retardo de fotograma.
- **Sonido > Latencia del sonido** (`latency_ms`: 25, 35, 50 o 80 ms): lo que espera en cola. Antes
  eran siempre unos 50 ms (más el búfer del dispositivo); con 25 ms el sonido de un salto o un
  disparo llega antes, pero en un ordenador cargado puede chasquear.
- **Run-ahead** (ya estaba): cada fotograma corre N más por delante con el mismo mando, enseña el
  último y vuelve. Cuesta N fotogramas más por fotograma (`plumemu-lag --cost`).

En la ventana del sistema (Windows con el compositor, sin pantalla completa) la imagen puede
tardar un refresco más en salir; a pantalla completa no.
