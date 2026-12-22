# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<p align="center"><img src="docs/images/hero.es.webp" alt="Dos jugadores a la vez en los niveles 3 y 4, a 60 fps, en 16:9 con los enemigos enteros al cruzar el antiguo borde de la pantalla, y el escenario siguiendo por detrás del marcador"></p>

Versión nativa para Windows del juego de Amiga **Xenon 2 Megablast** (The Bitmap Brothers, 1989), hecha por
recompilación estática, con **dos jugadores reales a la vez**, muy poco retardo de control, un menú nuevo y la banda
sonora *Megablast* de Bomb the Bass si la tienes, [reconocida y sincronizada con el juego
automáticamente](#megablast-reconocida-y-sincronizada). Necesita **tu propia copia de los discos de Amiga** y una tarjeta
gráfica con Vulkan 1.1. Este repositorio no contiene datos del juego.

<p align="center"><img src="docs/images/menu.es.png" alt="El menú de opciones"></p>

## Megablast, reconocida y sincronizada

Dale al programa tu MP3 de *Megablast*, el tema de Bomb the Bass, y se encarga de todo:

- **Reconoce la canción**, se llame como se llame el archivo, comparando su audio con una referencia (que no es la
  música). Un archivo que no sea esa grabación se rechaza.
- **La alinea.** Si tu copia empieza un poco antes o un poco después, mide la diferencia y recorta o rellena el
  principio, para que todos los puntos de abajo caigan en su sitio.
- **Ajusta la intro a la canción.** La canción empieza con la intro, y la primera parte de la intro va un poco más rápida
  para que el logo de Xenon 2 y los dos logos laterales salgan con la música.
- **Hace el bucle donde toca.** En los niveles la música entra en el 0:22 y, al llegar al 3:35, vuelve al 0:22 sin cortes,
  todo lo que dure el nivel.

No hay nada que editar ni que configurar. En RecompLauncher, añade el MP3 como **Extra** en la página del juego; sin el
launcher, arrástralo a la ventana con el menú abierto. El MP3 no se incluye. Nombres de archivo y cómo cambiar los puntos
de bucle: [Música](#música).

## El original y esta versión

Cada clip es la misma escena, capturada con este programa: como la dibuja el Amiga y con las mejoras puestas. Son WebP
animados a 60 fps, en tiempo real (el del fundido de textos, a media velocidad).

### Movimiento fluido

El juego dibuja unas 17 imágenes por segundo, así que en el Amiga el scroll, los enemigos y los disparos avanzan a
saltos. Con la interpolación, todo se mueve en cada refresco de una pantalla de 60 Hz.

<p align="center"><img src="docs/images/compare-motion.webp" alt="Nivel 2 lado a lado: a la izquierda el scroll y los enemigos se mueven a saltos, a la derecha a 60 fps"></p>

### 16:9, sin nada cortado

En una pantalla 16:9 el original deja una barra negra a cada lado. Aquí el escenario las rellena, y los enemigos las
cruzan enteros: fíjate en los bordes.

<p align="center"><img src="docs/images/compare-widescreen.webp" alt="Nivel 3, arriba con barras negras a los lados y abajo en 16:9, con escenario y enemigos sobre los nuevos laterales"></p>

### Dos jugadores a la vez

En el Amiga, dos jugadores se turnan. Aquí vuelan juntos.

<p align="center"><img src="docs/images/compare-two-players.webp" alt="Nivel 1 lado a lado: a la izquierda una nave mientras el segundo jugador espera, a la derecha las dos naves volando y disparando"></p>

### Créditos y estrellas

El logo y los textos hacen el zoom de forma continua en vez de en dieciséis pasos, y los menús tienen un campo de
estrellas propio y más denso.

<p align="center"><img src="docs/images/compare-title.webp" alt="Los créditos lado a lado: a la izquierda los zooms avanzan a pasos sobre unos pocos puntos, a la derecha son suaves sobre un campo de estrellas con profundidad y estelas"></p>

### Letras con más colores

La fuente del juego degrada sus letras de arriba abajo con unos pocos colores, en bandas que se ven. Aquí el mismo
degradado tiene un color para cada línea.

<p align="center"><img src="docs/images/compare-letters.png" alt="Las mismas letras ampliadas: en el Amiga el color cambia a bandas, aquí cambia de forma continua"></p>

### Textos con fundido

En los menús y en los créditos, el Amiga hace aparecer y desaparecer las líneas de texto de una imagen a la siguiente.
Con **Fundido en los textos** tardan un tercio de segundo.

<p align="center"><img src="docs/images/compare-fade.webp" alt="El menú principal lado a lado, a media velocidad: a la izquierda el texto aparece y desaparece de golpe, a la derecha entra y sale con un fundido"></p>

### Niveles con fundido

El Amiga pasa de un nivel a la tienda o a la pantalla de carga de golpe, y hace entrar el nivel con un fundido muy
corto. Con **Fundido al entrar y salir de los niveles** el nivel aparece desde negro en medio segundo y se oscurece en
algo menos de medio segundo al salir.

### El scroll sigue por detrás del marcador

Abajo, el Amiga reserva ocho líneas negras para el marcador. Con **Scroll bajo el marcador** el nivel y los sprites
siguen moviéndose por detrás de sus partes vacías, un poco más oscuros para que las cifras se lean bien, o con todo su
brillo si desmarcas **Marcador semitransparente**.

<p align="center"><img src="docs/images/compare-panel.png" alt="La parte de abajo de un nivel, arriba con el marcador sobre negro y abajo con el nivel siguiendo por detrás"></p>

## Fallos del juego original, corregidos

Encontrados en el código de 1989 mientras se hacía esta versión. Causas y direcciones (en inglés):
[`docs/bugs-found.md`](docs/bugs-found.md).

- **Vender o sustituir un arma estropea el propio código del juego.** La limpieza de armas escribe un cero encima de la
  rutina de «no dibujar nada» del juego (`$3130`), donde el registro del arma vendida tenía antes un enlace. Podía
  romper el juego al cargar el nivel siguiente. Corregido: esas dos escrituras se saltan.
- **Una línea de los créditos se ve dos veces** durante tres fotogramas cuando empieza a encogerse: su primer paso más
  pequeño se dibuja encima de la línea a tamaño completo sin borrarla. Corregido con el zoom suave.
- **La parte trasera de un enemigo asoma sobre la roca junto a su agujero.** En el nivel 4, los enemigos que salen de
  los agujeros de las paredes son más largos que el trozo de pared que el juego dibuja delante de ellos, así que su
  cola aparece sobre la roca, al otro lado del agujero. Aquí el enemigo no se dibuja más allá del agujero, y parece que
  sale de él. En el clip (a media velocidad), fíjate en los píxeles naranjas a la derecha de las alas rojas en el Amiga.

<p align="center"><img src="docs/images/compare-hole.webp" alt="Un enemigo saliendo de un agujero en la pared del nivel 4, ampliado y a media velocidad: en el Amiga su cola asoma sobre la roca junto al agujero, aquí no"></p>

No es un fallo: arriba del todo en la escena del último guardián, el fondo y las estrellas siguen avanzando aunque el
primer plano se ha parado. Lo hace a propósito el propio código del guardián, así que se deja como en el original.

## Comparado con xenon2-recomp 0.3.0

[xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) es el port del que parte este proyecto (véase
[Créditos](#créditos-de-dónde-viene)). Los dos se midieron en el mismo PC (RTX 4060, 3840 x 2160 a 60 Hz), con la
interpolación y el 16:9 activados y capturando la pantalla en cada refresco.

**Suavidad.** En el nivel 1, sin tocar nada, el scroll debería moverse lo mismo en cada refresco. En la 0.3.0, el 8 %
de las imágenes repite la anterior y el 17 % se mueve una cantidad equivocada: un tirón varias veces por segundo.
Aquí ninguna, en 1800 refrescos:

<p align="center"><img src="docs/images/pacing.es.png" alt="Gráfica de cuánto avanza el scroll en cada refresco durante seis segundos: xenon2-recomp 0.3.0 salta entre 0 y 0,37 píxeles, Enhanced Recomp se mantiene en 0,32"></p>

**Retardo.** Desde que se pulsa la tecla hasta la primera imagen con la nave movida, medido en pantalla: **de 127 a
138 ms** en la 0.3.0 y **de 37 a 40 ms** aquí (medianas; véase [Retardo](#retardo)).

**Rayos anchos.** En la 0.3.0 el cuerpo de un rayo ancho no se interpola: salta 32 píxeles de golpe y se separa de sus
dos extremos. Nivel 5, a media velocidad, la 0.3.0 arriba:

<p align="center"><img src="docs/images/compare-upstream-beams.webp" alt="Nivel 5 a media velocidad con los rayos anchos: arriba, en xenon2-recomp 0.3.0, el cuerpo del rayo salta y se separa de sus extremos; abajo se mueve con ellos"></p>

| | xenon2-recomp 0.3.0 | Esta versión |
|---|---|---|
| Imágenes repetidas o movidas una cantidad equivocada (nivel 1) | 8 % y 17 % | ninguna |
| De la tecla a la nave en pantalla | 127-138 ms | 37-40 ms |
| Cuerpo de los rayos anchos | salta 32 px de golpe | se mueve con sus extremos |
| Estrellas del fondo\* | retroceden un poco en cada paso del juego | solo avanzan |
| Cañones de pared del nivel 4\* | sus tiles salen con el sprite y vuelven atrás de un salto | se quedan en la pared |
| Enemigos que se dan la vuelta en un saliente | saltan al girar | giran en su sitio |
| Sprites en la zona 16:9 | cortados en el borde de la antigua pantalla de 320 píxeles | enteros al cruzarlo |
| Tienda | como la dibuja el Amiga, unas 17 imágenes por segundo | puertas y persianas interpoladas |
| Dos jugadores | por turnos | a la vez |
| Marcador | sobre negro | opcionalmente con el nivel por detrás |
| MP3 de *Megablast* | con un paquete de recursos hecho a mano | reconocido, alineado y en bucle él solo |
| Código del juego | intérprete Musashi (traducido solo en una compilación con `X2_RECOMP`) | traducido y compilado en tu PC, sin intérprete |

\* Encontrado en el commit `187f799` del proyecto original, del que partió este, y no vuelto a comprobar en la 0.3.0.
Lo demás se vio en la 0.3.0.

La 0.3.0 tiene también cosas que esta versión no: juega la versión CDTV, admite paquetes de recursos (gráficos, sonido,
música), ensancha la imagen hasta 32:9 y tiene un marcador en HD.

## Créditos: de dónde viene

Este proyecto **parte de [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)**, de RetroRejuvenation y
sus colaboradores (GPL-3.0-or-later): el modelo de máquina de un Amiga 500 PAL (copper, blitter, Paula, CIA), el
importador de formatos de disco, la forma de localizar y parchear el código del juego, las notas de ingeniería inversa
de `docs/re-notes` y el conjunto de repeticiones de prueba son suyos, y se usan aquí con la misma licencia. Todo lo que
el juego hace es gracias a ese trabajo. `docs/PROVENANCE.md` recoge, archivo por archivo, qué de ese código viene de
otros proyectos.

Qué cambia esta versión y para qué:

- **Sin tirones ni judder.** El scroll y las naves avanzan lo mismo en cada refresco del monitor, con el reloj de
  presentación de un port nativo de *Gods* (véase [Sin tirones ni judder](#sin-tirones-ni-judder)).
- **La tienda, fluida.** El port original solo interpola la partida y enseña la tienda como la dibuja el Amiga, a unas
  17 imágenes por segundo, con las puertas saltando de 4 en 4 píxeles. Aquí las puertas del tendero y las persianas de
  las casillas se interpolan a lo largo de su recorrido, como las naves en la partida. Lo que no tiene recorrido (la
  cara, las animaciones de los artículos, el texto) cambia cuando lo cambia el juego.
- **16:9 sin nada cortado.** Cuando la imagen se amplía para llenar una pantalla 16:9, los enemigos y los disparos se
  dibujan también sobre los nuevos bordes: entran y salen por ellos en vez de cortarse en el borde de la pantalla
  original de 320 píxeles, como pasa en el port original.
- **Los círculos son círculos.** Se fuerza una relación de aspecto de píxel 1:1 (píxeles cuadrados), la única que
  conserva los círculos del juego como círculos y no como óvalos. La imagen nunca se estira para llenar la pantalla.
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
hace a partir de tus discos, se queda en la carpeta `recompdata` y nunca se comparte ni se publica.

### Dos jugadores reales a la vez

Elige «2 PLAYER GAME» y las dos naves vuelan juntas en el mismo nivel (opción **Dos jugadores a la vez**, activada en el
perfil *Amiga Enhanced*). La segunda nave se dibuja con el cuerpo más oscuro y acentos cian, y lo mismo sus
acompañantes, accesorios y misiles; sus balas y sus explosiones conservan los colores del juego.

- Cada jugador tiene su energía, naves, puntuación, dinero, armas y tienda (primero la del jugador 1 y luego la del 2;
  lo que compra cada uno va a su jugador, y cada uno solo puede vender sus armas).
- Una nave perdida vuelve al momento, parpadeando e inmune dos segundos, sin mundo nuevo ni cartel, así que el otro
  jugador nunca se detiene. La partida empieza con «READY PLAYER 1 AND 2».
- **Con dos jugadores los ítems salen duplicados. Es a propósito.** El juego reparte sus potenciadores para una sola
  nave, así que cada contenedor (la cápsula que suelta un potenciador) tiene un gemelo 2 segundos después, 20 píxeles
  más abajo, que pertenece al otro jugador. Verás cada cápsula y su ítem dos veces: uno es para cada uno.
- Controles: primer jugador, flechas y Z / X / Ctrl, o el primer mando; segundo jugador, W A S D y Shift izquierdo, o
  el segundo mando. Las dos series de teclas se cambian en la pestaña de controles.

Cómo está hecho: [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md).

### Sin tirones ni judder

Con la interpolación activada, el juego se mueve de forma continua: ni un fotograma repetido de vez en cuando, ni
acelerones y frenazos, ni saltitos. El reloj de presentación viene de las rutinas de un port
nativo de **Gods** (también de los Bitmap Brothers). Cómo se consigue:

1. **El problema.** El Amiga dibuja al ritmo PAL de 50 Hz y tu monitor refresca a 60, 120 o 144 Hz. Si en cada refresco
   enseñas el último fotograma terminado, unos se quedan en pantalla más que otros: eso es el judder. Y si marcas el
   paso con la tarjeta de sonido tienes la otra mitad del problema, porque el audio pide muestras a ráfagas: el scroll
   acelera y frena.
2. **Cada imagen espera al monitor.** El programa espera al blanco vertical real de la pantalla antes de preparar la
   siguiente imagen (con la baja latencia activada, que es como viene), así que cada refresco recibe una imagen nueva:
   ninguna repetida, ninguna saltada. Para esto no basta un temporizador, por bueno que sea: se descuelga de la pantalla
   (una «de 60 Hz» rara vez va a 60,000) y cada vez que lo hace, una imagen sale dos veces.
3. **Un solo reloj virtual, enganchado a esos blancos.** Avanza con el periodo de refresco medido en ellos y solo se
   acerca poco a poco (un 5 % del error) a cada uno nuevo. Si Windows despierta al programa 2 ms tarde, la imagen no se mueve 2 ms.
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
- **Un solo fotograma en vuelo** en la GPU y un búfer de audio pequeño (ajustable).
- **Movimiento interpolado** a la frecuencia del monitor (la lógica del juego conserva su velocidad PAL), así que se ve
  suave a 60, 120 o 144 Hz.
- **Mantener la gráfica a ritmo**: trabajo extra para la GPU tras cada imagen, para que su ahorro de energía no baje
  el reloj hasta que una imagen pierda su refresco (las NVIDIA lo bajan hasta estar ocupadas más o menos la mitad del
  tiempo). Gasta algo más de energía y se reduce sola en una GPU que no tenga tiempo de sobra.

Medido en pantalla con un monitor 4K a 60 Hz, a pantalla completa: teclas enviadas al juego y captura de cada
refresco, desde que baja la tecla hasta la primera imagen con la nave movida. Cada línea cambia un ajuste de una
configuración con baja latencia de entrada activada, retardo de fotograma automático, lectura tardía del joystick
desactivada y búfer de audio de 45 ms (medianas de unas 70 pulsaciones):

| Ajuste | De la tecla a la nave | Notas |
|---|---|---|
| **Esa configuración** | **37-40 ms** | ningún refresco perdido, ningún corte de sonido |
| Lectura tardía del joystick activada | 39 ms | no gana nada con baja latencia activada |
| Retardo de fotograma desactivado | 39 ms | más casos lentos (media de 49 ms) |
| Retardo de fotograma fijo de 4 ms | 36 ms | pierde algunos refrescos |
| Retardo de fotograma fijo de 10 ms | 38 ms | la imagen baja a 30 por segundo |
| Búfer de audio de 20 ms | 35-56 ms | cortes de sonido en todas las pruebas |
| Baja latencia de entrada desactivada | 160 ms | 96 ms con la lectura tardía activada |
| Interpolación desactivada | 168 ms | las imágenes del propio juego, unas 17 por segundo |

El retardo de fotograma automático es la mejor opción que nunca pierde un refresco ni una muestra; el resto de ajustes
cambia el resultado menos de lo que varía la propia medida.

### Música

Los archivos de música van en la **carpeta `music`**, junto a `Xenon2.exe` (o en `recompdata/music`).
El programa los reconoce por su nombre:

| Archivo | Dónde suena |
|---|---|
| `01-Megablast.mp3` | La intro y los niveles: la grabación *Megablast* de Bomb the Bass, si la tienes (no se incluye) |
| `02-Remix.mp3` | El título y el menú (incluido, hecho para este proyecto) |
| `03-Level1.mp3` | El nivel 1, en lugar de *Megablast* |
| `04-Level2.mp3` | El nivel 2 |
| `05-Level3.mp3` | El nivel 3 |
| `06-Level4.mp3` | El nivel 4 |
| `07-Level5.mp3` | El nivel 5 |

Todos son opcionales. Cada nivel pone su propio archivo si está, *Megablast* si no está, y la música del Amiga si no hay
ninguno de los dos. Con **Música de los niveles** en *Megablast siempre* (pestaña Sonido), todos los niveles ponen
*Megablast* aunque tengan archivo propio. Los nombres que se usaban hasta la 0.4.0 (`ost.mp3`, `ost2.mp3`) siguen valiendo.

**Puntos de bucle y volumen** están en `music/ost.txt`, un archivo de texto con una línea por pantalla:

    # pantalla, archivo,     comienzo, bucle en, vuelve a, volumen
    level1,   03-Level1.mp3, 0,        0,        0,        100%

`comienzo`, `bucle en` y `vuelve a` son posiciones en muestras a 44100 Hz (segundos x 44100): la música empieza en
`comienzo` y, al llegar a `bucle en`, sigue desde `vuelve a`; un `bucle en` de 0 es el final del archivo. El `volumen`
es solo el de esa línea: `100%` es el archivo tal cual, `60%` más bajo, `150%` más alto (de 0% a 400%). El archivo se lee
al arrancar el juego.

**Cómo añadir Megablast.** Puedes copiar el MP3 a la carpeta `music` con el nombre `01-Megablast.mp3`, o dejar que lo
haga el programa: en RecompLauncher es el **Extra** de la página del juego; si no, arrastra el MP3 a la ventana con el
menú abierto, o usa `--prepare --soundtrack=ARCHIVO`. Añadido así, el programa **reconoce la grabación solo**, se llame
como se llame el archivo: la compara con una referencia de dos envolventes de energía (`music/ost.ref`, que no es la
música), averigua cuánto está desplazada y la copia tal cual o la recorta para que case con los puntos de bucle. Lo que
no sea esa grabación se rechaza con un mensaje.

La opción **Banda sonora** es *Automático* por defecto: los MP3 que haya, y la música del Amiga para el resto. Con
*Megablast*, la primera parte de la intro va un poco más rápida (`music/introspeed.txt`) para que sus logos coincidan
con la música. Elegir *Amiga* a mano mantiene la música del Amiga para siempre.

### Y además

- **Perfiles**: *Amiga Enhanced* (dos jugadores, interpolación, 16:9, degradado de letra, zoom suave en baja resolución,
  banda sonora, efectos más ricos), *Amiga Original* (como lo hacía el Amiga) y *Personalizado*. El perfil con el que
  sales es el que se abre la vez siguiente.
- **Vídeo**: extensión a 16:9 del escenario (repetir o reflejar los bordes), **selector de resolución** a pantalla
  completa (modos 16:9 a 60 Hz), ocho shaders de salida (scanlines, variantes CRT), degradado de letra suave con más
  colores, zoom de los logotipos (original, suave o suave en baja resolución), un **campo de estrellas mejorado** para
  menús y carteles (también en baja resolución) y las puertas y persianas de la tienda interpoladas en su recorrido.
- **Naves por encima**: la nave y todo lo que lleva montado se dibujan por encima de los jefes y de las explosiones.
  El Amiga dibuja antes los accesorios, así que se meten por debajo de un jefe; desmárcalo para tenerlo así.
- **Menú de cristal esmerilado**: el juego se ve desenfocado por detrás del menú de opciones (pestaña Sistema).
- **Sonido**: 16 voces de efectos, sonido posicional, reverberación de sala, «proteger la música» (la melodía conserva
  sus voces), filtros de salida del Amiga y volúmenes separados.
- **Opciones de juego**: disparo automático, inercia original de la nave, créditos extra, modo dios, **dinero
  infinito** y elección del **nivel de comienzo** (trampas, desactivadas por defecto).
- **Mandos** con asignación de botones y una imagen del mando; las teclas se pueden cambiar.
- **Formatos de disco** que lee el importador: ADF, IPF, DMS, ZIP, LHA e imágenes de flujo magnético (SCP, KryoFlux,
  HFE). El formato no es la versión: véase [Qué versiones de Xenon 2 valen](#qué-versiones-de-xenon-2-valen).

## Bugs encontrados por el camino

Además de los fallos del juego original [de arriba](#fallos-del-juego-original-corregidos),
[`docs/bugs-found.md`](docs/bugs-found.md) (en inglés) recoge los de xenon2-recomp (estrellas del fondo que retroceden,
el cuerpo de los rayos anchos, los cañones de pared del nivel 4) y los de las propias mejoras (16:9, zoom suave, scroll
bajo el marcador), con sus causas y arreglos.

## Cómo jugar

1. Consigue `Xenon2` en [RecompLauncher](https://recomplauncher.com) o en una release de este repositorio y descomprímelo.
2. Deja tus discos de Amiga de Xenon 2 en la **carpeta `originals`**, junto a `Xenon2.exe` (las dos imágenes de disco, o
   el LHA o ZIP que las contiene), y abre `Xenon2.exe`. Se importan solos. Con la carpeta vacía, el programa te los
   pide. Espera mientras se traduce y se compila el juego.
3. A jugar. Primero sale la intro; el disparo la salta. El primer arranque es a pantalla completa, con la mayor
   resolución 16:9 que tenga tu monitor a 60 Hz; en el menú puedes elegir otra.

Menú: F1, Escape o Start. En el juego: F7 / F8 volumen, F9 pausa, F10 salir, F11 pantalla completa, F12 reiniciar.
El programa es **portable**: todo lo que escribe (el juego importado, opciones, controles, partidas guardadas, récords,
registros) va en la carpeta `recompdata`, junto a `Xenon2.exe`, la misma que usa RecompLauncher. No guarda nada en tu
perfil de usuario. Para llevarte el juego, mueve su carpeta.

## Qué versiones de Xenon 2 valen

Este programa recompila el juego, así que lo que importa es de qué edición son tus discos. Comprobado con copias reales:

| Versión | Resultado |
|---|---|
| **Amiga PAL, original de dos discos**, primera tirada (SPS 0297), por ejemplo el `Xenon 2.lha` habitual de WHDLoad (`Disk.1` + `Disk.2`) | **Funciona.** Se importa y compila en unos 15 segundos; las partidas de prueba recorren los niveles 1 a 5, la tienda, el final y el modo de dos jugadores |
| `Xenon 2.lha` NTSC de WHDLoad | **No vale.** Su disco 1 es el de la recopilación *Bombuzal + Xenon 2* y su disco 2, de una compilación que no se reconoce; la importación se rechaza |
| Amiga CDTV (circula también como la instalación WHDLoad de «CD32») | **No vale.** Es otro ejecutable; la importación se rechaza |
| «Xenon 2 Audio» de WHDLoad | No es el juego |
| Atari ST, DOS, Mega Drive y otras máquinas | No valen: esto es el código del juego de Amiga |

El importador, heredado de xenon2-recomp, reconoce además otras ediciones de Amiga (la segunda tirada SPS 2874, la
recopilación «4 Others», The Power Pack y varias copias crackeadas). **No están probadas con esta versión recompilada**,
así que no se prometen. Ante la duda, la original PAL.

## RecompLauncher

`recomplauncher.json` describe las entradas (dos discos y la banda sonora opcional), el paso de preparación
(`Xenon2.exe --prepare`), los ajustes que aparecen en la página del juego, las partidas guardadas y los códigos de
salida. La carpeta de datos es `recompdata` (o la que diga `RECOMPLAUNCHER_DATA`). Sin el launcher el programa funciona exactamente como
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
| [`docs/bugs-found.md`](docs/bugs-found.md) | Bugs del juego original, del port original y de las mejoras, con sus causas |
| [`CHANGELOG.md`](CHANGELOG.md) | Qué ha cambiado |
| [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) | Componentes y licencias |

## Aviso legal

No hay datos del juego en este repositorio, en el programa ni en sus releases: ni discos, ni código, gráficos o música
de Xenon 2 Megablast, ni código traducido de él. Solo funciona con imágenes de disco que posees y las traduce en tu
ordenador para tu propio uso; no compartas lo que genera. El icono es la nave del primer jugador, tomada de los gráficos
del propio juego. Xenon 2 Megablast pertenece a sus autores y editores; este proyecto no está afiliado a ellos.

Software libre bajo la **Licencia Pública General de GNU, versión 3 o posterior** ([`LICENSE`](LICENSE)). Los
componentes de terceros conservan sus licencias.
