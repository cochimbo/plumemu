# Seguridad: sanitizadores, fuzzing y endurecimiento

## Sanitizadores

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPLUM_BUILD_FRONTEND=OFF -DPLUM_SANITIZE=ON
cmake --build build-asan --parallel && ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build-asan --output-on-failure
```

Ya no hay flujo de CI para esto (se quitó el nocturno); se ejecuta a mano con los comandos de arriba.

## Fuzzers (libFuzzer, necesita Clang)

```sh
CC=clang CXX=clang++ cmake -S . -B build-fuzz -DCMAKE_BUILD_TYPE=Release -DPLUM_BUILD_FRONTEND=OFF -DPLUM_BUILD_TESTS=OFF -DPLUM_BUILD_FUZZERS=ON
cmake --build build-fuzz --target fuzz_json fuzz_zip fuzz_game fuzz_state
mkdir corpus && build-fuzz/app/fuzz_game -max_len=65536 corpus
```

| Fuzzer | Qué prueba |
| --- | --- |
| `fuzz_json` | El analizador JSON del servidor MCP |
| `fuzz_zip` | Lectura de ZIP con miniz y el tope de `extractZipEntry` |
| `fuzz_game` | Un fichero de juego de cualquier consola (el primer byte elige la extensión), unos fotogramas y un estado guardado y vuelto a cargar |
| `fuzz_state` | Un fichero de estado guardado cargado en una consola en marcha |

Un fallo deja un fichero `crash-*`: reprodúcelo con `build-fuzz/app/fuzz_x crash-...` y añade el caso a las pruebas.

## Endurecimiento

Las builds Release en Linux (GCC/Clang) llevan `-fstack-protector-strong`, `-D_FORTIFY_SOURCE=2`, PIE y `-z relro -z now`
(`-DPLUM_HARDEN=OFF` los quita). En MSVC no se cambia nada: `/GS`, ASLR y DEP ya son los valores por defecto.
