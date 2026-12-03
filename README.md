# SHINY VIDEO ENGINE (Geode Mod)

Motor avanzado de conversión multimedia (vídeo, GIF animado, imagen y secuencias) a pantallas animadas nativas de Geometry Dash mediante Geode.

## Compilación a `.geode` (Android ARM64 y Windows)

### Opción 1: Geode CLI local (Android ARM64)
```bash
export ANDROID_NDK_ROOT=/ruta/al/android-ndk
geode sdk install-binaries -p android64
geode build -p android64
```
El paquete `.geode` resultante se genera en `build-android64/shiny.video-engine.geode` y se instala en:
`/storage/emulated/0/Android/media/com.geode.launcher/game/geode/mods/`

### Opción 2: GitHub Actions automático
El repositorio incluye `.github/workflows/build.yml` con `geode-sdk/build-geode-mod@main` para compilar `.geode` para `Android64` y `Win64` automáticamente.

## Pruebas unitarias e integración (C++20)
```bash
g++ -std=c++20 -O2 -Isrc tests/test_shiny_engine.cpp \
  src/core/color_quantizer.cpp src/core/frame_processor.cpp \
  src/core/media_decoder.cpp src/core/gd_level.cpp src/core/engine.cpp \
  -lz -o test_shiny_engine && ./test_shiny_engine
```
