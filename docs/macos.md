# plumemu en macOS (Apple Silicon)

La versión de macOS es un `.dmg` con `plumemu.app`, solo para Macs con chip Apple Silicon (M1 o posterior) y macOS 11 o más reciente. No hay versión para Intel.

## Instalar

1. Abre `plumemu-<versión>-macos-arm64.dmg` y arrastra `plumemu.app` a Aplicaciones.
2. La app no está firmada con una cuenta de Apple Developer ni notarizada, así que la primera vez macOS la bloquea. Para abrirla: clic derecho sobre `plumemu.app` → **Abrir** → **Abrir**. En macOS 15 o posterior: intenta abrirla, ve a **Ajustes del Sistema → Privacidad y seguridad** y pulsa **Abrir igualmente**. También sirve `xattr -dr com.apple.quarantine /Applications/plumemu.app`.

## Datos

Los ajustes, estados y carátulas están en `~/Library/Application Support/plumemu/`. Los modelos 3D, la SoundFont y PDFium van dentro de la app (`Contents/Resources`).

## Compilar

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build --parallel --target plumemu
bash app/tools/macos/make-dmg.sh build/app 0.0.0-dev dist-macos
```

macOS ofrece OpenGL 4.1 core (obsoleto pero funcional); plumemu pide un contexto 3.3 core, que Apple sirve como 4.1.
