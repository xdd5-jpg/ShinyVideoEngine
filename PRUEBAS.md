# Pruebas

Todo esto corre en Linux con g++ y sin Geode. Nada de aqui prueba el mod dentro de Geometry Dash.

## Comandos

Desde la carpeta del proyecto:

```sh
g++ -std=c++17 -O2 -pthread -I src -o selftest tests/selftest.cpp
g++ -std=c++20 -O2 -pthread -I src -o prueba_main tests/prueba_main.cpp
g++ -std=c++20 -O2 -pthread -I src -I tests/fake_ndk -o prueba_mp4 tests/prueba_mp4.cpp
g++ -std=c++17 -O2 -pthread -I src -o bench tests/bench.cpp
g++ -std=c++17 -O2 -pthread -I src -o etapas tests/etapas.cpp
g++ -std=c++20 -O2 -pthread -I src -o progreso_real tests/progreso_real.cpp

(cd tests && ../selftest)            # motor, GIF, checkpoints, MAX (varios minutos)
(cd tests && ../selftest gif)        # solo el decodificador de GIF
(cd tests && ../selftest estimacion) # MAX: lo estimado contra lo real
./prueba_main
./prueba_mp4
g++ -std=c++23 -fsyntax-only -pthread -I tests/geode_falso -I src src/main.cpp
./bench --archivo ruta.gif 80000 uxpd
./etapas ruta.gif 80000 max          # cuanto tarda cada etapa del motor (de ahi salen los pesos de la barra)
./progreso_real ruta.gif max 150000  # sigue la barra de progreso real: retrocesos y tramos sin cambio
./bench todas 100000 0 0 uxpd
```

Para que `selftest` use GIF reales, pon GIF animados en `tests/medios/` (o apunta `SC_MEDIOS` a otra carpeta). Si no hay ninguno, esa
prueba se imprime como OMITIDA y no cuenta como pasada. El workflow baja dos de `cytoscape-fcose@2.2.0` (MIT) y falla si se omite.

## Que cubre cada una

| Programa | Cubre |
|---|---|
| `selftest` | Decodificador GIF (multicuadro, cortado en varios puntos, danado, descriptor enorme, uno de 576 cuadros y 47 MB, reales), motor en los cuatro perfiles y MAX, validador, fps variables, checkpoints y reanudacion, estimacion de MAX |
| `prueba_main` | La logica de `main.cpp` sin Geode: lectura de archivos, errores, que un GIF cortado no genere nivel, la insercion por tandas con conteo, reversion y avisos, y desde v0.2.3: barra de progreso unica (no retrocede, no marca 100 % antes de acabar, etapas "x de 8", sin tramos mudos largos), cancelar de verdad (durante la lectura y durante el motor, normal y MAX), registro en disco con memoria, nivel guardado y su lectura (rechaza archivos cortados), ajustes fijados a mano (no se baja calidad, se pide el numero de objetos, el reintento reutiliza la lectura), tanda adaptativa, continuar desde un objeto y marca de insercion, y desde v0.2.4 el aviso por cantidad de objetos y que las aceleraciones del motor den exactamente lo mismo que el recorrido completo (paleta con cotas, vecino mas cercano ordenado por L, conversion a Oklab con memoria), y desde v0.2.5 el ritmo del guardado automatico y la reanudacion tras un cierre del juego (400 simulaciones con cierres al azar, tambien entre guardar y anotar la marca, sin que falte ni se repita un objeto) |
| `etapas` | Mide cuanto tarda cada etapa del motor con un GIF real; de ahi salen los pesos de la barra de progreso |
| `progreso_real` | Sigue la barra con un archivo real y dice si retrocede y cual fue el mayor tramo sin que cambie el porcentaje |
| `prueba_mp4` | El lector MP4 con un NDK imitado: formatos de color, recorte, fps variable, MP4 cortado |
| `geode_falso` | Solo revisa tipos y sintaxis de la parte Geode contra cabeceras imitadas. No es compilar con el SDK real |
| `bench` | Compara Ultra, MAX y un modelo de las reglas de Paimbnails contra el video original. Resultados en `tests/RESULTADOS.txt` |

## Aceleraciones de v0.2.4

Tres cambios en el motor para que tarde menos sin tocar el resultado: el k-means de la paleta usa cotas (Hamerly) en lugar de comparar cada punto con
todos los centros, la busqueda del color de paleta mas cercano por celda recorre los colores ordenados por L y se corta en cuanto la diferencia de L
ya no puede ganar, y la evaluacion convierte a Oklab con una memoria por color. Las tres devuelven los mismos valores que antes (en empates, el indice menor).

Como se comprobo: se calculo el hash del nivel generado con el motor de v0.2.3 y con el nuevo, y son iguales en los 70 casos probados
(60 escenas sinteticas x 4 perfiles + MAX, y 10 corridas con GIF reales en MAX y perfiles Baja a Ultra con distintos limites). Ademas `prueba_main`
compara cada aceleracion con el recorrido completo sobre datos aleatorios, incluidos colores repetidos que provocan empates.

Tiempos medidos aqui, en un solo nucleo de Linux (no en el telefono; en el S25 FE sera otro numero, pero la proporcion deberia parecerse):

| Caso | v0.2.3 | v0.2.4 |
|---|---|---|
| `demo.gif` MAX, 150000 objetos | 42 s | 12 s |
| `demo.gif` MAX, 40000 objetos | 61 s | 19 s |
| `incrementalConstraints.gif` MAX, 120000 objetos | 75 s | 22 s |
| `demo.gif` Ultra, 150000 objetos | 7.4 s | 2.7 s |

No cambia la cantidad de objetos: antes se midio que el motor ya esta cerca del minimo para ese aspecto (unir rectangulos sin perdida no encuentra casos,
la compactacion de MAX ahorra entre 0 y 3 %, omitir claves por defecto ahorra 0.6 % de bytes), asi que no se toco nada que se note.

## Guardado cada segundo y Continuar (v0.2.5)

Mientras se inserta en el editor, cada segundo (ajuste `guardar-cada`, 0 lo apaga) el mod guarda el nivel abierto en el disco y solo despues anota en
`insercion.pendiente` cuantos objetos lleva. Si el juego se cierra, al volver a entrar el boton "Insertar guardado" pasa a llamarse "Continuar" y sigue desde los
objetos que de verdad trae el nivel (no desde lo que dice la marca, que puede ir un guardado por detras si el cierre cayo justo en medio). Si guardar tarda mucho
(niveles enormes), el intervalo sube solo a dos veces lo que tardo el ultimo guardado, para que guardar no se coma mas de un tercio del tiempo.

Lo que se comprobo aqui es la logica: el modelo de editor que pierde lo no guardado al cerrarse, la marca, la posicion de reanudacion y el intervalo. Con cierres
al azar (1009 en 400 simulaciones, incluidos los de entre guardar y anotar y los de justo antes de borrar la marca) el nivel termina siempre con todos los objetos,
cada uno una vez y en orden; si se reanuda desde lo que dice la marca en vez de lo que trae el nivel, la prueba falla (142 de 400), asi que la prueba si detecta el error.

## Ventanas que no caben en el telefono (v0.2.6)

La pregunta de "Insertar en el editor" y la de "Se necesitan N objetos mas" usaban `createQuickPopup`, que no se ajusta al alto de la pantalla: con la
advertencia extrema (mas de un millon de objetos) el texto pasaba del alto del S25 FE. Ahora esas dos preguntas, y la de memoria baja, usan una ventana propia
(`AvisoPopup`) que mide el texto y, si no cabe en el alto de la pantalla, lo achica hasta que quepa. Ademas los textos son bastante mas cortos (el titulo dice cuantos
faltan y el cuerpo va al grano: de unos 700 caracteres a unos 340-390). Cerrar con la X o con atras cuenta como "No".

Lo que se comprobo aqui: que los textos son cortos aun con la advertencia extrema, que dicen lo que tienen que decir y que la ventana compila con el SDK real.
Lo que no: como se ve en el telefono. El ajuste usa el alto que mide `CCLabelBMFont` tras fijar el ancho, y eso solo se puede ver en el juego.

## Lo que no esta probado

- La causa del cierre del juego con muchos objetos (el editor se pausa, no deja entrar a jugar). No se pudo reproducir fuera del telefono. v0.2.3 inserta
  por tandas que se adaptan a lo que tarda el editor, vigila la memoria libre y escribe cada tanda en `registro.log` antes de hacerla, para que si el juego se
  cierra quede escrito en cual y con cuanta memoria. Eso reduce el riesgo y deja evidencia, pero no esta demostrado que lo evite.
- Que el conteo `m_objects` del editor sirva para detectar una insercion a medias en `LevelEditorLayer` de 2.2091. Desde v0.2.5 de ese conteo depende "Continuar".
- Que `LevelEditorLayer::saveLevel()` seguido de `LocalLevelManager::save(false)` deje de verdad el nivel en el disco dentro del juego. Las dos funciones existen en los
  bindings de 2.2091 para Android y compilan, pero no se probo que escriban lo mismo que el boton Guardar del menu de pausa. Si falla, el mod avisa (una notificacion y una
  linea en `registro.log`) y deja de intentarlo tras 3 fallos; en ese caso un cierre del juego sigue perdiendo lo no guardado.
- Cuanto tarda guardar un nivel de cientos de miles de objetos en el telefono: si pasa de medio segundo, el intervalo sube y ya no sera cada segundo exacto.
- El tiempo restante de MAX en la etapa "Ajustando al limite de objetos": es la que mas varia segun el video (de 20 % a 88 % del tiempo total en los GIF probados antes de v0.2.4; con las aceleraciones de v0.2.4 salio entre 30 % y 52 % en los dos GIF medidos), asi que la cifra solo converge a medida que avanza.

- Que `createObjectsFromString` devuelva dentro del juego un `CCArray*` con un elemento por objeto creado. El codigo lo cuenta y revierte la tanda
  si faltan, pero esa suposicion solo se confirma abriendo el editor.
- La colocacion del boton, los IDs de objetos y triggers, y los fps reales del nivel en Geometry Dash.
- La compilacion del `.geode` con el SDK real (el workflow `android64` es quien la hace) y la lectura de MP4 en un telefono.
- Video natural: los GIF reales usados son animaciones de grafos y el MP4 real disponible es casi estatico.
