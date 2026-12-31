# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<p align="center"><img src="docs/images/hero.es.webp" alt="Dos jugadores a la vez en los niveles 3 y 4, a 60 fps, en 16:9 con los enemigos enteros al cruzar el antiguo borde de la pantalla, y el escenario siguiendo por detrás del marcador"></p>

<p align="center"><a href="https://youtu.be/zcTQJYgDbc4"><img src="docs/images/trailer.webp" width="640" alt="Ver el tráiler en YouTube"></a><br><a href="https://youtu.be/zcTQJYgDbc4">Ver el tráiler en YouTube (2:37)</a></p>

Versión nativa para Windows del juego de Amiga **Xenon 2 Megablast** (The Bitmap Brothers, 1989), hecha por
recompilación estática, con **dos jugadores reales a la vez**, muy poco retardo de control, un menú nuevo y la banda
sonora *Megablast* de Bomb the Bass si la tienes, [reconocida y sincronizada con el juego
automáticamente](#megablast-reconocida-y-sincronizada). Necesita **tu propia copia de los discos de Amiga** y una tarjeta
gráfica con Vulkan 1.1. Este repositorio no contiene datos del juego. También hay [versiones para Linux y
macOS](#linux-y-macos-sin-probar-todavía), sin probar todavía.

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
launcher, el primer arranque te lo pide, y más tarde puedes arrastrarlo a la ventana con el menú abierto. El MP3 no se incluye. Nombres de archivo y cómo cambiar los puntos
de bucle: [Música](#música).

## El original y esta versión

### Movimiento fluido

El juego dibuja unas 17 imágenes por segundo, así que en el Amiga el scroll, los enemigos y los disparos avanzan a
saltos. Con la interpolación, todo se mueve en cada refresco de una pantalla de 60 Hz. También las puertas y persianas
de la tienda.

<p align="center"><img src="docs/images/compare-motion.webp" alt="Nivel 2 lado a lado: a la izquierda el scroll y los enemigos se mueven a saltos, a la derecha a 60 fps"></p>

### Enemigos que giran con suavidad

Los enemigos que giran tienen un dibujo cada 45 grados, así que en el Amiga saltan de uno al siguiente. Con **Giro suave
de los enemigos** tienen dibujos para todos los ángulos intermedios, con los píxeles del propio juego: cabezas, enemigos
largos, lenguas, pinzas, cañones, torretas y los ojos de un guardián. Los que disparan hacia donde miran ya han terminado
de girar cuando lo hacen. En el clip, las serpientes del nivel 3.

<p align="center"><img src="docs/images/compare-turning.webp" alt="Serpientes del nivel 3, ampliadas: a la izquierda sus anillos, cabezas y colas cambian de posición de 45 en 45 grados, a la derecha giran poco a poco siguiendo la curva"></p>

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
siguen moviéndose por detrás de sus partes vacías, con todo su brillo, o un poco más oscuros para que las cifras
destaquen si marcas **Marcador semitransparente**.

<p align="center"><img src="docs/images/compare-panel.png" alt="La parte de abajo de un nivel, arriba con el marcador sobre negro y abajo con el nivel siguiendo por detrás"></p>

## Fallos del juego original, corregidos

Encontrados en el código de 1989 mientras se hacía esta versión. Causas y direcciones (en inglés):
[`docs/bugs-found.md`](docs/bugs-found.md).

- **Vender o sustituir un arma estropea el propio código del juego.** La limpieza de armas escribe un cero encima de la
  rutina de «no dibujar nada» del juego (`$3130`), donde el registro del arma vendida tenía antes un enlace. Podía
  romper el juego al cargar el nivel siguiente. Corregido: esas dos escrituras se saltan.
- **Una línea de los créditos se ve dos veces** durante tres fotogramas cuando empieza a encogerse: su primer paso más
  pequeño se dibuja encima de la línea a tamaño completo sin borrarla. Corregido con el zoom suave.
- **Los agujeros del nivel 4 tapan de menos y de más.** El juego oculta al enemigo que sale de un agujero de la pared
  tras unos tiles de pared que dibuja delante de él. Esos tiles son más cortos que el enemigo, así que su cola asoma
  sobre la roca al otro lado del agujero; y tapan todo lo dibujado antes, así que un enemigo que pasa cerca pierde parte
  del cuerpo bajo la pared. Aquí el enemigo del agujero se corta en el agujero, y su pared solo lo tapa a él. En el clip
  (a media velocidad), en el Amiga: los píxeles naranjas a la derecha de las alas rojas, y el enemigo de abajo cortado
  por la pared al cruzarla.

<p align="center"><img src="docs/images/compare-hole.webp" alt="Enemigos junto a un agujero en la pared del nivel 4, ampliado y a media velocidad: en el Amiga la cola del enemigo del agujero asoma sobre la roca y el enemigo que pasa queda cortado por la pared; aquí no pasa ninguna de las dos cosas"></p>

## Comparado con xenon2-recomp 0.3.0

[xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) es el port del que parte este proyecto (véase
[Créditos](#créditos-de-dónde-viene)). Los dos se midieron en el mismo PC (RTX 4060, 3840 x 2160 a 60 Hz), con la
interpolación y el 16:9 activados y capturando la pantalla en cada refresco.

| | xenon2-recomp 0.3.0 | Esta versión |
|---|---|---|
| Imágenes repetidas o movidas una cantidad equivocada (nivel 1, sin tocar nada, 1800 refrescos) | 8 % y 17 % | ninguna |
| De la tecla a la nave en pantalla ([cómo se midió](#retardo)) | 127-138 ms | 37-40 ms |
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

Cuánto avanza el scroll del nivel 1 en cada refresco, durante seis segundos; debería ser siempre lo mismo:

<p align="center"><img src="docs/images/pacing.es.png" alt="Gráfica de cuánto avanza el scroll en cada refresco durante seis segundos: xenon2-recomp 0.3.0 salta entre 0 y 0,37 píxeles, Enhanced Recomp se mantiene en 0,32"></p>

Los rayos anchos del nivel 5 a media velocidad, la 0.3.0 arriba:

<p align="center"><img src="docs/images/compare-upstream-beams.webp" alt="Nivel 5 a media velocidad con los rayos anchos: arriba, en xenon2-recomp 0.3.0, el cuerpo del rayo salta y se separa de sus extremos; abajo se mueve con ellos"></p>

## Créditos: de dónde viene

Este proyecto **parte de [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)**, de RetroRejuvenation y
sus colaboradores (GPL-3.0-or-later): el modelo de máquina de un Amiga 500 PAL (copper, blitter, Paula, CIA), el
importador de formatos de disco, la forma de localizar y parchear el código del juego, las notas de ingeniería inversa
de `docs/re-notes` y el conjunto de repeticiones de prueba son suyos, y se usan aquí con la misma licencia. Todo lo que
el juego hace es gracias a ese trabajo. `docs/PROVENANCE.md` recoge, archivo por archivo, qué de ese código viene de
otros proyectos.

## Qué hace

### Recompilado, no interpretado

El código 68000 del juego se traduce a C++ y se compila **en tu ordenador, la primera vez que arrancas, en pocos
segundos** (unos 15 en el PC donde se probó, con los discos incluidos). El programa que se ejecuta después es código
nativo: **no hay intérprete de CPU**. El traductor, un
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
- Controles: primer jugador, flechas y Z / Ctrl (X para el disparo turbo), o el primer mando; segundo jugador, W A S D y Shift izquierdo, o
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
   siguiente imagen, así que cada refresco recibe una imagen nueva:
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

### Retardo

Desde que baja la tecla hasta la primera imagen con la nave movida: **de 37 a 40 ms** (mediana de unas 70 pulsaciones,
con teclas enviadas al juego y captura de cada refresco de un monitor 4K a 60 Hz, a pantalla completa). No hay que
ajustar nada:

- Con la interpolación activada, la pantalla marca el paso del juego: para cada refresco se ejecuta el juego hasta el
  momento en que esa imagen se va a ver, el mando se lee justo antes y la imagen sale en el refresco siguiente.
- La espera antes de leer el mando se adapta sola a lo que tarda en dibujarse una imagen, y en la GPU solo hay una
  imagen en cola. Sin interpolación, el juego espera primero y lee el mando al final.

Antes eran opciones. Medidas una a una, cualquier otro valor no cambiaba nada o perdía refrescos, así que en la 1.0.0
quedaron fijas. Quedan dos ajustes:

- **Mantener la gráfica a ritmo** (pestaña Sistema): trabajo extra para la GPU tras cada imagen, para que su ahorro de
  energía no baje el reloj hasta que una imagen pierda su refresco (las NVIDIA lo bajan hasta estar ocupadas más o menos
  la mitad del tiempo). Gasta algo más de energía y se reduce sola en una GPU que no tenga tiempo de sobra. En
  un equipo lento puede no bastar: la primera vez, el juego vigila la intro con la opción activada y **la desactiva él
  solo** si la gráfica no puede. Lo decide una sola vez; después, o si la cambias tú, se queda como esté.
- **Búfer de audio** (pestaña Sonido, 45 ms): con 20 ms la nave responde en 35 a 56 ms, pero el sonido se corta.

### Música

Los archivos de música van en la **carpeta `music`**, junto a `Xenon2.exe` (o en `recompdata/music`).
El programa los reconoce por su nombre:

| Archivo | Dónde suena |
|---|---|
| `01-Megablast.mp3` | La intro y los niveles: la grabación *Megablast* de Bomb the Bass, si la tienes (no se incluye) |
| `02-Remix.mp3` | El título y el menú (incluido: [remix de Giulius](https://www.youtube.com/watch?v=YUMVBkzYhQM), hecho con Suno) |
| `03-Level1.mp3` | El nivel 1, en lugar de *Megablast* |
| `04-Level2.mp3` | El nivel 2 (incluido, hecho con Suno) |
| `05-Level3.mp3` | El nivel 3 (incluido, hecho con Suno) |
| `06-Level4.mp3` | El nivel 4 (incluido, hecho con Suno) |
| `07-Level5.mp3` | El nivel 5 (incluido, hecho con Suno) |

Todos son opcionales, y solo *Megablast* tiene que ponerlo tú. Cada nivel pone su propio archivo si está, *Megablast* si no está, y la música del Amiga si no hay
ninguno de los dos. Con **Música de los niveles** en *Megablast siempre* (pestaña Sonido), todos los niveles ponen
*Megablast* aunque tengan archivo propio. Los nombres que se usaban hasta la 0.4.0 (`ost.mp3`, `ost2.mp3`) siguen valiendo.

**Puntos de bucle y volumen** están en `music/ost.txt`, un archivo de texto con una línea por pantalla:

    # pantalla, archivo,     comienzo, bucle en, vuelve a, volumen
    level1,   03-Level1.mp3, 0,        0,        0,        100%

`comienzo`, `bucle en` y `vuelve a` son posiciones en muestras a 44100 Hz (segundos x 44100): la música empieza en
`comienzo` y, al llegar a `bucle en`, sigue desde `vuelve a`; un `bucle en` de 0 es el final del archivo. El `volumen`
es solo el de esa línea: `100%` es el archivo tal cual, `60%` más bajo, `150%` más alto (de 0% a 400%). El archivo se lee
al arrancar el juego.

**Cómo añadir Megablast.** Copia el MP3 a la carpeta `music` con el nombre `01-Megablast.mp3`, o añádelo [como se
explica arriba](#megablast-reconocida-y-sincronizada) (también `--prepare --soundtrack=ARCHIVO`) para que se reconozca y
se alinee. La referencia con la que se compara, `music/ost.ref`, guarda dos envolventes de energía, no la música. La
velocidad de la intro con *Megablast* está en `music/introspeed.txt`.

La opción **Banda sonora** es *Automático* por defecto: los MP3 que haya, y la música del Amiga para el resto. Elegir
*Amiga* mantiene la música del Amiga para siempre.

### Y además

- **Perfiles**: *Amiga Enhanced* (dos jugadores, interpolación, giro suave, 16:9, degradado de letra, zoom suave en baja
  resolución, banda sonora, efectos más ricos), *Amiga Original* (como lo hacía el Amiga) y *Personalizado*. Los dos
  primeros llevan activado el shader CRT. El perfil con el que sales es el que se abre la vez siguiente.
- **Vídeo**: siempre píxeles cuadrados, la única forma que conserva redondos los círculos del juego (la imagen nunca se
  estira para llenar la pantalla); **selector de resolución** a pantalla completa (modos 16:9 a 60 Hz); ocho shaders de
  salida (scanlines, variantes CRT); los laterales 16:9 reflejando los bordes; el zoom de los logotipos
  original, suave o suave en baja resolución.
- **Naves por encima**: la nave y todo lo que lleva montado se dibujan por encima de los jefes y de las explosiones.
  El Amiga dibuja antes los accesorios, así que se meten por debajo de un jefe; desmárcalo para tenerlo así.
- **Menú de cristal esmerilado**: el juego se ve desenfocado por detrás del menú de opciones (pestaña Sistema).
- **Sonido**: 16 voces de efectos, sonido posicional, reverberación de sala, «proteger la música» (la melodía conserva
  sus voces) y filtros de salida del Amiga; la música MP3 puede seguir sonando con el menú abierto.
- **Volumen separado para música y efectos**: *Volumen de música* y *Volumen de efectos*, cada uno de 0 a 100 %, además
  de un *Volumen general* para todo (pestaña Sonido, en *Mezcla*).
- **Disparo turbo** en su propio botón: A dispara como en el Amiga y B dispara a la cadencia elegida en la pestaña de
  juego (X en el teclado).
- **Dive** en su propio botón: X en el mando gasta uno de los DIVE comprados en la tienda, como la barra espaciadora
  en el teclado.
- **Opciones de juego**: inercia original de la nave, modo dios, **dinero infinito** y elección del **nivel de
  comienzo** (trampas, desactivadas por defecto).
- **Mandos** con asignación de botones y una imagen del mando; las teclas se pueden cambiar. El nombre de los récords
  se puede escribir con el teclado (Retroceso vuelve atrás, Intro acepta la letra que se ve).

## Cómo jugar

1. Consigue `Xenon2` en [RecompLauncher](https://recomplauncher.com) o en una release de este repositorio y descomprímelo.
2. Deja tus discos de Amiga de Xenon 2 en la **carpeta `originals`**, junto a `Xenon2.exe` (las dos imágenes de disco, o
   el LHA o ZIP que las contiene), y abre `Xenon2.exe`. Se importan solos. Con la carpeta vacía, el programa te los
   pide. Espera mientras se traduce y se compila el juego; después te pide tu MP3 de *Megablast* (**Pasar** si no lo
   tienes).
3. A jugar. Primero sale la intro; el disparo la salta. El primer arranque es a pantalla completa, con la mayor
   resolución 16:9 que tenga tu monitor a 60 Hz; en el menú puedes elegir otra.

> ***Mantener la gráfica a ritmo*** (Esc, pestaña Sistema) viene activada: da trabajo extra a la gráfica después de cada
> imagen, para que su ahorro de energía no la frene. Si en la intro tu equipo no puede con ello, el juego la desactiva
> él solo. Si aun así pierde fotogramas, desactívala tú.

Menú: F1, Escape o Start. En el juego: F7 / F8 volumen, F9 pausa, F10 salir, F11 pantalla completa, F12 reiniciar.
El programa es **portable**: todo lo que escribe (el juego importado, opciones, controles, partidas guardadas, récords,
registros) va en la carpeta `recompdata`, junto a `Xenon2.exe`, la misma que usa RecompLauncher. No guarda nada en tu
perfil de usuario. Para llevarte el juego, mueve su carpeta.

Si el juego se cierra solo, `recompdata/logs/crash.log` dice dónde falló y qué pasó antes (las opciones cambiadas, los
modos de pantalla, la GPU y su driver). Envíalo junto con `session.log` y `errors.log` de la misma carpeta;
RecompLauncher adjunta el registro más reciente a su informe de fallo.

## Linux y macOS (sin probar todavía)

Cada release trae también una versión para Linux (`linux-x86_64.AppImage` y `.tar.xz`, glibc 2.35 o posterior, Vulkan
1.1) y otra para macOS con chip de Apple (`macos-arm64.zip`, macOS 13 o posterior, con Metal). Se compilan del mismo
código en GitHub Actions, que comprueba que arrancan y pueden compilar el juego, pero **ninguna se ha jugado todavía en
un PC o un Mac de verdad**: se agradecen los avisos.

- **Linux**: abre el AppImage, o `AppRun` en la carpeta del tarball, y arrastra tus discos a la ventana (o déjalos en
  `originals`). Los datos van en `recompdata`, a su lado, o en `~/.local/share/Xenon2-Enhanced-Recomp` cuando esa
  carpeta no se puede escribir (un AppImage abierto por sí solo).
- **macOS**: la app no está firmada con una cuenta de desarrollador de Apple; ejecuta `xattr -cr Xenon2.app` una vez (o
  clic derecho > Abrir) y arrastra tus discos a la ventana. Los datos van en
  `~/Library/Application Support/Xenon2-Enhanced-Recomp`.
- En Linux la imagen espera al refresco del monitor donde el sistema lo permite, y en macOS mediante el aviso de
  refresco del sistema; si no, la marca un reloj, que puede repetir una imagen de vez en cuando.

## Qué versión de Xenon 2 vale

La **original PAL de Amiga de dos discos**, primera tirada (SPS 0297), por ejemplo el `Xenon 2.lha` habitual de WHDLoad
con `Disk.1` y `Disk.2`. Las partidas de prueba recorren con ella los niveles 1 a 5, la tienda, el final y el modo de
dos jugadores. Los discos pueden ser ADF, IPF, DMS, ZIP, LHA o imágenes de flujo magnético (SCP, KryoFlux, HFE): lo que
importa es la edición, no el formato.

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

En Linux o macOS la misma orden compila la versión de ese sistema, después de `bash tools/fetch-deps.sh` (Zig, un
Python autónomo y SDL3, comprobados por SHA-256); `tools/package-linux.sh` y `tools/package-mac.sh` hacen los ficheros
de la release, como `.github/workflows`.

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
