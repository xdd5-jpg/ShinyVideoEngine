# Pruebas

Todo esto corre en Linux con g++ y sin Geode. Nada de aqui prueba el mod dentro de Geometry Dash.

## Comandos

Desde la carpeta del proyecto:

```sh
g++ -std=c++17 -O2 -pthread -I src -o selftest tests/selftest.cpp
g++ -std=c++20 -O2 -pthread -I src -o prueba_main tests/prueba_main.cpp
g++ -std=c++20 -O2 -pthread -I src -I tests/fake_ndk -o prueba_mp4 tests/prueba_mp4.cpp
g++ -std=c++17 -O2 -pthread -I src -o bench tests/bench.cpp

(cd tests && ../selftest)            # motor, GIF, checkpoints, MAX (varios minutos)
(cd tests && ../selftest gif)        # solo el decodificador de GIF
(cd tests && ../selftest estimacion) # MAX: lo estimado contra lo real
./prueba_main
./prueba_mp4
g++ -std=c++23 -fsyntax-only -pthread -I tests/geode_falso -I src src/main.cpp
./bench --archivo ruta.gif 80000 uxpd
./bench todas 100000 0 0 uxpd
```

Para que `selftest` use GIF reales, pon GIF animados en `tests/medios/` (o apunta `SC_MEDIOS` a otra carpeta). Si no hay ninguno, esa
prueba se imprime como OMITIDA y no cuenta como pasada. El workflow baja dos de `cytoscape-fcose@2.2.0` (MIT) y falla si se omite.

## Que cubre cada una

| Programa | Cubre |
|---|---|
| `selftest` | Decodificador GIF (multicuadro, cortado en varios puntos, danado, descriptor enorme, uno de 576 cuadros y 47 MB, reales), motor en los cuatro perfiles y MAX, validador, fps variables, checkpoints y reanudacion, estimacion de MAX |
| `prueba_main` | La logica de `main.cpp` sin Geode: lectura de archivos, errores, que un GIF cortado no genere nivel, y la insercion por tandas con conteo, reversion y avisos |
| `prueba_mp4` | El lector MP4 con un NDK imitado: formatos de color, recorte, fps variable, MP4 cortado |
| `geode_falso` | Solo revisa tipos y sintaxis de la parte Geode contra cabeceras imitadas. No es compilar con el SDK real |
| `bench` | Compara Ultra, MAX y un modelo de las reglas de Paimbnails contra el video original. Resultados en `tests/RESULTADOS.txt` |

## Lo que no esta probado

- Que `createObjectsFromString` devuelva dentro del juego un `CCArray*` con un elemento por objeto creado. El codigo lo cuenta y revierte la tanda
  si faltan, pero esa suposicion solo se confirma abriendo el editor.
- La colocacion del boton, los IDs de objetos y triggers, y los fps reales del nivel en Geometry Dash.
- La compilacion del `.geode` con el SDK real (el workflow `android64` es quien la hace) y la lectura de MP4 en un telefono.
- Video natural: los GIF reales usados son animaciones de grafos y el MP4 real disponible es casi estatico.
