# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

![Dos jugadores a la vez: la primera nave con sus colores y la segunda con el cuerpo más oscuro y acentos cian](docs/images/two-ships.png)

Versión nativa para Windows del juego de Amiga **Xenon 2 Megablast** (The Bitmap Brothers, 1989), hecha por
recompilación estática, con **dos jugadores reales a la vez**, el menor retardo de control que hemos podido
conseguir, un menú nuevo y la banda sonora *Megablast* de Bomb the Bass si la tienes. Necesita **tu propia copia de los
discos de Amiga** y una tarjeta gráfica con Vulkan 1.1. Este repositorio no contiene datos del juego.

| | |
|:---:|:---:|
| ![Nivel 1, ampliado a 16:9](docs/images/gameplay.png) | ![El jefe del nivel 1](docs/images/boss.png) |
| Nivel 1, con el escenario ampliado a 16:9 | El jefe del nivel 1 |
| ![La tienda](docs/images/shop.png) | ![La secuencia de título](docs/images/title.png) |
| La tienda | La secuencia de título, con el campo de estrellas propio |

![El menú de opciones](docs/images/menu.es.png)

## Créditos: de dónde viene

Este proyecto **parte de [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)**, de RetroRejuvenation y
sus colaboradores (GPL-3.0-or-later): el modelo de máquina de un Amiga 500 PAL (copper, blitter, Paula, CIA), el
importador de formatos de disco, la forma de localizar y parchear el código del juego, las notas de ingeniería inversa
de `docs/re-notes` y el conjunto de repeticiones de prueba son suyos, y se usan aquí con la misma licencia. Todo lo que
el juego hace es gracias a ese trabajo. `docs/PROVENANCE.md` recoge, archivo por archivo, qué de ese código viene de
otros proyectos.

Qué cambia esta versión y para qué:

- **Sin tirones ni judder.** El scroll y las naves avanzan lo mismo en cada refresco del monitor, con el reloj de
  presentación que traemos de nuestro port de *Gods* (véase [Sin tirones ni judder](#sin-tirones-ni-judder)).
- **La tienda, fluida.** El port original solo interpola la partida y enseña la tienda como la dibuja el Amiga, a unas
  17 imágenes por segundo. Aquí sus animaciones (los artículos, el tendero, el cursor, el texto) se funden a la
  frecuencia del monitor.
- **Menos retardo.** La entrada se lee lo más tarde posible y la imagen sale en el siguiente refresco del monitor
  (véase [Retardo](#retardo)).
- **Mejor interfaz.** Menú nuevo (teclado, ratón y mando), perfiles, selector de resolución, shaders, controles para
  dos jugadores, y un menú que se abre donde lo dejaste.
- **Más fácil para el jugador.** El primer arranque es: elegir los discos y esperar. Sin instalador ni herramientas que
  descargar; también funciona desde RecompLauncher. Un segundo jugador, el escenario 16:9, el movimiento suave y la
  banda sonora original están a un clic.

## Qué hace

### Recompilado, no interpretado

El código 68000 del juego se traduce a C++ y se compila **en tu ordenador, la primera vez que arrancas, en pocos
segundos** (unos 15 en el PC donde se probó, con los discos incluidos). El programa que se ejecuta después es código
nativo: **no hay intérprete de CPU** (el intérprete Musashi del proyecto original ya no está). El traductor, un
compilador Zig y un Python embebido vienen en la carpeta `compiler`; no hay que instalar nada. El código traducido se
hace a partir de tus discos, se queda en tu carpeta de datos y nunca se comparte ni se publica.

### Dos jugadores reales a la vez

Elige «2 PLAYER GAME» y las dos naves vuelan juntas en el mismo nivel (opción **Dos jugadores a la vez**, activada en el
perfil *Amiga Enhanced*). La segunda nave se dibuja con el cuerpo más oscuro y acentos cian, y lo mismo sus
acompañantes, accesorios y disparos; sus explosiones conservan los colores del juego.

- Cada jugador tiene su energía, naves, puntuación, dinero, armas y tienda (primero la del jugador 1 y luego la del 2;
  lo que compra cada uno va a su jugador).
- Una nave perdida vuelve al momento, parpadeando e inmune dos segundos, sin mundo nuevo ni cartel, así que el otro
  jugador nunca se detiene. La partida empieza con «READY PLAYER 1 AND 2».
- Cada contenedor (la cápsula que suelta un potenciador) tiene un gemelo 2 segundos después, 20 píxeles más abajo, que
  pertenece al otro jugador, para que los dos consigan uno.
- Controles: primer jugador, flechas y Z / X / Ctrl, o el primer mando; segundo jugador, W A S D y Shift izquierdo, o
  el segundo mando. Las dos series de teclas se cambian en la pestaña de controles.

Cómo está hecho: [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md).

### Sin tirones ni judder

Con la interpolación activada, el juego se mueve de forma continua: ni un fotograma repetido de vez en cuando, ni
acelerones y frenazos, ni saltitos. El reloj de presentación viene de las rutinas que escribimos para nuestro port
nativo de **Gods** (también de los Bitmap Brothers). Cómo se consigue:

1. **El problema.** El Amiga dibuja al ritmo PAL de 50 Hz y tu monitor refresca a 60, 120 o 144 Hz. Si en cada refresco
   enseñas el último fotograma terminado, unos se quedan en pantalla más que otros: eso es el judder. Y si marcas el
   paso con la tarjeta de sonido tienes la otra mitad del problema, porque el audio pide muestras a ráfagas: el scroll
   acelera y frena.
2. **Se mide el monitor.** El programa cronometra los sincronismos verticales reales y toma la mediana, así que conoce
   el periodo de refresco verdadero (una pantalla «de 60 Hz» rara vez va a 60,000) y cuándo se va a ver la siguiente
   imagen.
3. **Un solo reloj virtual, enganchado a ese periodo.** Avanza en múltiplos exactos del periodo medido y solo se acerca
   poco a poco (un 5 % del error) al reloj del sistema. Si Windows nos despierta 2 ms tarde, la imagen no se mueve 2 ms.
4. **Ese reloj manda en las dos cosas a la vez:** cuántos fotogramas del juego se emulan y qué instante del juego se
   dibuja. El tiempo mostrado es una línea recta, así que en cada refresco la imagen avanza lo mismo.
5. **La imagen se dibuja para ese instante exacto.** Scroll, sprites, estrellas, rayos y las piezas de los objetos
   grandes se colocan entre dos pasos del juego, con posiciones por debajo del píxel. La lógica del juego no se toca y
   va a su velocidad.
6. **El sonido sigue, no manda.** La cola de audio se mantiene en su punto variando la velocidad un 0,2 % como mucho,
   que ni se ve ni se oye, en vez de dejar que la tarjeta de sonido decida cuándo corre un fotograma.
7. **Un parón de verdad no se «recupera».** Si el sistema se para más de seis refrescos (arrastrar la ventana, un tirón
   del disco), el reloj vuelve a empezar desde ahí; no hay después una ráfaga a cámara rápida.

Con **Baja latencia de entrada** activada (viene así), es la propia pantalla la que marca el paso de la emulación sobre
la misma rejilla medida: para cada refresco se ejecuta el juego hasta el momento en que esa imagen se va a ver, leyendo
el mando justo antes.

### Retardo

Todo lo que añade retardo de control se puede ajustar, y el primer arranque empieza con las opciones que menos cuestan
(no forman parte de los perfiles, así que cambiar de perfil nunca las toca):

- **Baja latencia de entrada**: la entrada se sincroniza con la pantalla y la respuesta de la nave se ve en el
  siguiente refresco.
- **Retardo de fotograma** (automático): espera antes de leer el mando, adaptándose al tiempo que tarda en dibujarse
  cada refresco y a los refrescos perdidos.
- **Lectura tardía del joystick**: el juego espera primero y lee el mando al final, hasta 40 ms antes.
- **Un solo fotograma en vuelo** en la GPU y un búfer de audio pequeño (20 ms, ajustable).
- **Movimiento interpolado** a la frecuencia del monitor (la lógica del juego conserva su velocidad PAL), así que se ve
  suave a 60, 120 o 144 Hz.

### La banda sonora Megablast

Si tienes la grabación de *Megablast* de Bomb the Bass, añádela (en RecompLauncher es el **Extra** de la página del
juego; si no, arrastra el MP3 a la ventana con el menú abierto, o usa `--prepare --soundtrack=ARCHIVO`). El programa **la
reconoce solo**: compara el archivo con una referencia de dos envolventes de energía (`music/ost.ref`, que no es la
música), averigua cuánto está desplazada la grabación y la copia tal cual o la recorta para que case con los puntos de
bucle de `music/ost.txt`. Lo que no sea esa grabación se rechaza con un mensaje, y la preparación sigue sin ella.

La opción **Banda sonora** es *Automático* por defecto: la música del Amiga, con la intro a su velocidad, hasta que se
añade el MP3; desde entonces el MP3, y la primera parte de la intro va un poco más rápida (`music/introspeed.txt`) para
que sus logos coincidan con la música. Elegir *Amiga* a mano mantiene la música del Amiga para siempre.
`music/ost2.mp3` (la melodía de la tienda y del título, hecha para este proyecto) viene incluida.

### Y además

- **Perfiles**: *Amiga Enhanced* (dos jugadores, interpolación, 16:9, degradado de letra, zoom en la rejilla de píxeles,
  banda sonora, efectos más ricos), *Amiga Original* (como lo hacía el Amiga) y *Personalizado*. El perfil con el que
  sales es el que se abre la vez siguiente.
- **Vídeo**: extensión a 16:9 del escenario (repetir o reflejar los bordes), **selector de resolución** a pantalla
  completa (modos 16:9 a 60 Hz), ocho shaders de salida (scanlines, variantes CRT), degradado de letra suave con más
  colores, zoom de los logotipos exacto en la rejilla original de píxeles, un **campo de estrellas propio** para menús y
  carteles que sigue esa rejilla y las animaciones de la tienda fundidas a la frecuencia del monitor.
- **Sonido**: 16 voces de efectos, sonido posicional, reverberación de sala, «proteger la música» (la melodía conserva
  sus voces), filtros de salida del Amiga y volúmenes separados.
- **Opciones de juego**: disparo automático, inercia original de la nave, créditos extra, modo dios, **dinero
  infinito** y elección del **nivel de comienzo** (trampas, desactivadas por defecto).
- **Mandos** con asignación de botones y una imagen del mando; las teclas se pueden cambiar.
- **Formatos de disco**: ADF, IPF, DMS, ZIP, LHA, imágenes de flujo magnético (SCP, KryoFlux, HFE) y varias ediciones de
  un solo disco. El importador también lee la **edición CDTV**; este programa juega la versión de disco y el código del
  CDTV se conserva para más adelante.

## Bugs encontrados por el camino

- **En el propio Xenon 2 (1989):** al vender o sustituir un arma queda, donde había un enlace a otro registro, un
  puntero a la rutina de «no dibujar nada» del juego, y la limpieza de armas escribe después un cero encima de esa
  rutina. Podía romper el juego al cargar el nivel siguiente. Arreglado aquí.
- **En xenon2-recomp, el port del que partimos** (los tres en su interpolación): las estrellas del fondo retrocedían un
  poco en cada paso, el cuerpo de los rayos anchos no se interpolaba y saltaba 32 píxeles de golpe, y los tiles de los
  cañones de pared del nivel 4 se deslizaban y volvían atrás de un salto. Arreglados aquí.

Causas, direcciones y arreglos (en inglés): [`docs/bugs-found.md`](docs/bugs-found.md).

## Cómo jugar

1. Consigue `Xenon2` en [RecompLauncher](https://recomplauncher.com) o en una release de este repositorio y descomprímelo.
2. Abre `Xenon2.exe`, elige el disco 1 (o un archivo completo, y el disco 2 si es una imagen aparte) y, si lo tienes, el
   MP3 de *Megablast*. Espera mientras se traduce y compila el juego.
3. Juega. Primero va la intro; disparo la salta.

Menú: F1, Escape o Start. Juego: F7 / F8 volumen, F9 pausa, F10 salir, F11 pantalla completa, F12 reiniciar.
Las opciones se guardan en `options.json` en la carpeta de datos (`%APPDATA%\VooD\Xenon2-Astra`, o la que le dé
RecompLauncher).

## RecompLauncher

`recomplauncher.json` describe las entradas (dos discos y la banda sonora opcional), el paso de preparación
(`Xenon2.exe --prepare`), los ajustes que aparecen en la página del juego, las partidas guardadas y los códigos de
salida. La carpeta de datos es la que diga `RECOMPLAUNCHER_DATA`. Sin el launcher el programa funciona exactamente como
antes, con su propio selector.

## Compilar

Las dependencias (Zig, SDL3 y un Python embebible) van en `../deps`, o en la carpeta que indique la variable de entorno
`X2_DEPS`. Después:

    python tools/build.py

El programa y sus herramientas se escriben en `./build`. `--program-only` compila solo `Xenon2.exe`.

El estilo del código C y C++ está en `.clang-format`.

## Pruebas

`tests/replays` contiene guiones de entrada que recorren los caminos del código del juego; `tests/run_replays.py` los
ejecuta y compara los hashes de imagen y audio (`.hashes`) con los grabados. Necesitan tus propios discos, así que no
forman parte de ninguna comprobación automática. Véase `tests/replays/README.md`.

## Documentación

| | |
|---|---|
| [`docs/re-notes/`](docs/re-notes/README.md) | Notas del juego (disposición de los discos, código, sonido, tiempos) y de cómo lo reproduce este programa |
| [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md) | Cómo se hace el segundo jugador |
| [`docs/PROVENANCE.md`](docs/PROVENANCE.md) | De dónde viene el código, archivo por archivo |
| [`docs/bugs-found.md`](docs/bugs-found.md) | Bugs del juego original y del port original, con sus causas |
| [`CHANGELOG.md`](CHANGELOG.md) | Qué ha cambiado |
| [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) | Componentes y licencias |

## Aviso legal

No hay datos del juego en este repositorio, en el programa ni en sus releases: ni discos, ni código, gráficos o música
de Xenon 2 Megablast, ni código traducido de él. Solo funciona con imágenes de disco que posees y las traduce en tu
ordenador para tu propio uso; no compartas lo que genera. El icono es la nave del primer jugador, tomada de los gráficos
del propio juego. Xenon 2 Megablast pertenece a sus autores y editores; este proyecto no está afiliado a ellos.

Software libre bajo la **Licencia Pública General de GNU, versión 3 o posterior** ([`LICENSE`](LICENSE)). Los
componentes de terceros conservan sus licencias.
