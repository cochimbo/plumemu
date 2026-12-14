# plumemu-mcp: el emulador como servidor MCP

`plumemu-mcp` expone plumemu por el [Model Context Protocol](https://modelcontextprotocol.io)
(JSON-RPC por stdin/stdout, un mensaje por línea) para que un cliente de IA, como Claude Code
o Claude Desktop, cargue un juego de cualquiera de las consolas, avance fotogramas, pulse
botones de los dos jugadores, vea la pantalla y lea la RAM. Sale en `build/app/plumemu-mcp`
(también con `PLUM_BUILD_FRONTEND=OFF`: no necesita ventana, SDL2 ni OpenGL).

```sh
claude mcp add plumemu -- /ruta/a/plumemu-mcp
```

El emulador **solo corre mientras se llama a `step` o `press`**: entre llamadas el juego está
congelado. Eso lo hace determinista (mismos botones, mismas imágenes) y cómodo para un
modelo, que tarda segundos en contestar.

## Seguridad: limitar las carpetas

Por defecto las herramientas con `path` (`load_game`, `screenshot`, `save_state`, `load_state`, `define_bot`) leen y escriben
cualquier ruta que el usuario pueda tocar. Si el modelo lee contenido no fiable (una web, un README), una inyección de
instrucciones podría aprovecharlo. Para confinarlo, pasa las carpetas permitidas (se resuelven `..` y enlaces):

```sh
claude mcp add plumemu -- /ruta/a/plumemu-mcp --root ~/roms --root ~/plumemu-trabajo
```

También vale la variable `PLUMEMU_MCP_ROOT` (una carpeta). Fuera de ellas, las herramientas devuelven un error.

## Para qué sirve (y la arquitectura)

Son tres usos sobre una misma base, `Session` (`app/src/mcp/session.h`): la consola, los
fotogramas, los mandos, la captura, la memoria y los estados. Nada de ella sabe de JSON;
`tools.cpp` la pone delante del cliente y `server.cpp` habla el protocolo.

1. **Depurar y probar** (hecho): cargar una ROM, correr fotogramas, ver la pantalla, leer RAM,
   buscar dónde guarda el juego un valor (vidas, energía, posición), escribir RAM, guardar y
   volver a un estado. Un modelo puede ver un fallo gráfico en lugar de deducirlo del hash.
2. **Modo lento** (preparado): un modelo como jugador 2 o consejero en juegos por turnos o
   lentos. `set_input` y `press` con `player: 2` mandan botones al segundo mando; `press`
   pulsa, suelta, espera y devuelve la captura en una llamada, que es una jugada.
3. **Bots rápidos** (hecho, véase abajo): un LLM no puede decidir en cada fotograma, así que un bot
   corre **dentro** del emulador, leyendo la RAM del juego (posiciones, vidas) y decidiendo en
   cada fotograma, sin pasar por el MCP. Quien manda en el mando de un jugador es un
   `PlayerController` (`controller.h`): hoy solo existe `ManualController` (lo que pide el
   cliente) y `BotController` (`bot.h`), que `set_bot` pone con `Session::setController`. El MCP sirve para *crearlos*: `ram_search_*` y `read_memory` permiten estudiar
   dónde guarda cada juego lo que importa.

## Herramientas

| Herramienta | Qué hace |
| --- | --- |
| `load_game` | Abre un juego (ROM, disco o set de MAME). Las BIOS que no estén junto al juego se pasan con `neogeo_bios`, `coleco_bios`, `vectrex_bios`, `atari5200_bios`, `lynx_boot`, `system_card`. |
| `get_info` | Consola, fotograma, tamaño de la imagen, CRC-32, qué sostiene cada jugador y quién lo controla. |
| `step` | Corre `frames` fotogramas con los botones que se sostienen. Devuelve fotograma, hash de la imagen y pico de audio; con `screenshot` también la imagen. |
| `set_input` | Fija los botones de un jugador (`player` 1 o 2) hasta cambiarlos, o `frames` fotogramas. No corre nada. Botones: `up down left right a b c x y z l r start select mode`; pistola: `aim_x`, `aim_y`, `mouse_left`. |
| `press` | Pulsa `hold_frames`, suelta, espera `wait_frames` y devuelve la captura. Una jugada del modo lento. |
| `screenshot` | La imagen en PNG (`scale` 1-8), y opcionalmente a un archivo. |
| `read_memory` | Vuelca bytes con las direcciones de RetroAchievements de esa consola (la RAM empieza en 0 en casi todas). |
| `poke_memory` | Escribe bytes en RAM durante `frames` fotogramas, con las direcciones de la CPU de la consola, las de los trucos (no siempre las de `read_memory`: en Mega Drive, `0xFF0000` y siguientes). |
| `ram_search_start` / `ram_search_filter` | Búsqueda de valores como en un buscador de trucos: empieza con todos los bytes y se filtra por `changed`, `unchanged`, `increased`, `decreased` o `equals`. |
| `save_state` / `load_state` | Estados en memoria (`slot`) o en archivo (`path`). |
| `define_bot` | Define un bot: variables (bytes de la RAM) y reglas que pulsan botones según condiciones sobre ellas. Puede leerse de un archivo (`path`) o guardarse en uno (`save_to`). |
| `set_bot` | Da un jugador (por defecto el 2) a un bot, que juega en cada fotograma de `step`, sin modelo; `manual` lo devuelve al cliente. |
| `bot_status` | Quién manda en un jugador, qué pulsó en el último fotograma y el valor de las variables del bot. |
| `reset` | El botón de reset, o apagar y encender con `power_cycle`. |

## Bots

Un bot es un dato (`BotSpec`, JSON), no código: así lo puede escribir el propio modelo tras estudiar
la RAM del juego con `ram_search_*` y `read_memory`, probarlo con `set_bot`, ajustarlo mirando
`bot_status` y guardarlo en un archivo. Corre dentro del emulador, en cada fotograma, con las
direcciones de `read_memory`:

```json
{ "vars":  { "yo": {"address": "0x0300", "size": 2}, "rival": {"address": "0x0310", "size": 2} },
  "rules": [ { "when": [ {"var": "yo", "op": "<", "var2": "rival", "offset": -24} ], "press": ["right"] },
             { "when": [ {"var": "yo", "op": ">", "var2": "rival", "offset": 24} ],  "press": ["left"] },
             { "when": [], "press": ["b"], "every": 20, "for": 3, "chance": 70 } ] }
```

Cada regla cuyas condiciones se cumplen pulsa sus botones (el mando es la unión). Operadores:
`== != < <= > >= & !&` (`&`: algún bit activo). `every`/`for` pulsan los primeros `for`
fotogramas de cada `every`; `chance` es un porcentaje, con números aleatorios propios del bot
(`seed`), así que la misma partida sale igual. Para lógica que no quepa en reglas, el hueco es
otra implementación de `PlayerController` en C++.

### Bots en la ventana

Los mismos archivos sirven en la ventana normal, sin MCP. Menú **Juego > Jugador 2 con bot**:
**Cargar bot...** elige un `.bot.json` (si hay un `juego.bot.json` junto al juego, se carga solo
al abrirlo) y **Jugar con bot** hace que plumemu maneje el mando del jugador 2 con él. Mientras
el juego tiene un bot, un robot sale arriba a la derecha: gris si espera, verde (`BOT P2`) si
juega. No funciona en red ni con el modo hardcore de los logros.

## Pruebas

`plumemu_mcp_tests` (parte de `ctest`) habla con el servidor sin tubería, sobre un programa de
NES mínimo hecho en el propio test que cuenta fotogramas en RAM y copia lo que pulsa cada mando.
