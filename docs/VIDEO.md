# Vídeo: LSPC y capa fix en el RDP (fase 2)

Estado: el RDP dibuja en ares 39 fotogramas del attract de `kof98` (MAME 0.264,
BIOS `euro`) y los 39 son iguales a MAME píxel a píxel (320×224, 71 680 de
71 680 píxeles en cada uno; 2 795 520 en total). Cubren el logo, la intro, el
título, la selección de equipo, el orden, el «Battle in» y combates.
`make check` (host) da el mismo resultado.

Cobertura comprobada por mutación (el renderer del host, con una regla rota a
propósito, deja de coincidir con MAME): la tabla de zoom horizontal se
ejerce en 9 fotogramas, el zoom vertical con `000-lo` en 18, la
auto-animación en 11 (contador + 1), y hay escrituras de VRAM y paleta dentro de la
imagen en casi todos (hasta 1108 en un fotograma).

## Flujo

| Paso | Herramienta | Salida (fuera de git) |
|---|---|---|
| ROM | `tools/verify_rom.py` (lo llama el Makefile) | `build/rom/` |
| Sprites | `tools/build_sprites.c` (+ `tools/lz4opt.c`) | `romfs/sprites.pak` |
| Captura | `make capture` → `tools/capture_video.py` + `tools/mame/capture_video.lua` | `build/capture/{lut,attract}/` |
| Paquete | `tools/build_romfs.py` | `romfs/{fix.bin,zoomy.bin,palette_lut.bin,frames/}`, `build/expected/*.rgb` |
| Cartucho | `make` | `kof98-video.z64` |
| Prueba host | `make check` → `tools/test_lspc.c` | |
| Prueba ares | `tools/test_video_ares.py` (Xvfb :92) | `build/ares-video/result.json` |
| Caché de sprites | `make cache-sim` → `tools/cache_sim.c` | (por la salida estándar) |

## Captura (MAME 0.264, Lua)

MAME dibuja cada línea al empezar la siguiente con la VRAM y la paleta de ese
momento (`neogeo_spr.cpp`, `sprite_line_timer_callback`), y kof98 escribe las
dos mientras se dibuja la imagen (hasta 1108 escrituras dentro de la imagen
en un fotograma). Por eso, para cada fotograma F se guardan:

- el estado al final de la imagen anterior (el `frame_done` de F-1): VRAM del
  LSPC completa (`m_videoram` del `spritegen`, 0x8800 palabras: SCB1, fix,
  SCB2, SCB3, SCB4 y las listas), la RAM de paletas que ve el 68K (banco
  actual), las 0x4000 pens del dispositivo de paleta y los registros del LSPC
  (fuente de la fix, contador, velocidad, divisor y desactivación de la
  auto-animación);
- cada escritura de vídeo hasta el `frame_done` de F, con la línea y el
  píxel del haz (calculados con `time_until_pos(0)`, como la sonda de raster
  de Metal Slug X): palabras de VRAM (con la dirección que tenía
  `m_vram_offset`), palabras de paleta, el modo del LSPC (3C0006) y el latch
  del sistema (sombra, banco de paleta);
- el estado al final de F y la imagen de 320×224.

`tools/build_romfs.py` comprueba que el registro reproducido sobre el estado
inicial da el estado final (VRAM y paleta) y que las pens capturadas son las
de la paleta con la tabla de niveles; si la fuente de la fix, el banco o la
sombra cambian durante la imagen, se detiene (no se trata todavía: ningún
fotograma lo hace).

Hallazgo medido: en un `frame_done`, `screen:pixels()` devuelve todavía el
campo anterior. Tomada en el `frame_done` siguiente, la imagen coincide con
el registro en los 9 fotogramas que tienen escrituras dentro de la imagen; en
el mismo `frame_done`, no. La captura lee la imagen un `frame_done` después
(`KOF_CAPTURE_LAG=0` lo desactiva).

MAME vuelve a ejecutar el script de autoarranque en cada reinicio de la
máquina (también en el del watchdog del fotograma 291): el script se ejecuta
una sola vez por sesión (`KOF_VIDEO_LOADED`); antes una segunda copia contaba
los fotogramas desde el reinicio y reescribía los ficheros de la primera. El
juego de `attract` se recapturó con el arreglo (mismos números, ahora los
fotogramas reales).

Niveles de color: `capture_video.py lut` escribe en la RAM de paletas los 64
valores (nivel de 5 bits × bit oscuro) y lee las pens normales y de sombra
del dispositivo de paleta de MAME → `palette_lut.bin` (4×32 niveles de 8
bits). El color de una pen se calcula como `paletteram_w` de MAME.

## Renderer (src/lspc.c, src/rdp_lspc.c)

`lspc_build` sigue a MAME línea a línea (líneas 16..239): `parse_sprites`
(381 sprites, 96 por línea), `draw_sprites` (encadenado, zoom vertical con la
tabla `000-lo`, tabla de zoom horizontal, giros, auto-animación, vuelta por la
derecha, y la entrada 0 de después de la lista que MAME dibuja al final) y
`draw_fixed_layer`. Las escrituras se aplican cuando MAME las ve: la lista de
la línea L se analiza antes de las escrituras hechas durante L y se dibuja
después de ellas. Las líneas consecutivas que muestrean filas de la misma tesela
con el mismo paso, la misma posición, el mismo zoom y los mismos atributos se
convierten en un rectángulo, y cada tramo horizontal de píxeles dibujados, en un
rectángulo con `dsdx` ±1. Se dibujan en el orden de la lista (número de
sprite, después la entrada final), y la fix encima.

Hay dos caminos que dan los mismos rectángulos (`tools/test_lspc.c` lo
comprueba en cada fotograma, además de los píxeles): el de líneas, que es el de
arriba tal cual, y el de sprites, que se usa cuando ni SCB3 ni el modo de
auto-animación se escriben durante la imagen (todas las capturas). En este:

- Si ninguna línea tiene 96 sprites o más y el sprite 0 no está encadenado (36
  de los 39 fotogramas), la lista de cada línea son todos sus sprites en orden
  y después el sprite 0 (salvo que sea el único), y el anterior en la lista de
  un sprite encadenado es el sprite anterior (mismas filas y misma y). Así que
  la posición y los zooms de cada entrada son los de su cadena, y solo cambian
  con escrituras a SCB2/SCB4: se calculan una vez para toda la imagen y, en
  cada línea con una de esas escrituras, solo se recalculan las cadenas
  escritas (sus elementos se cortan ahí si cambian). Si no, la lista se recorre
  por tramos entre bordes (líneas donde un sprite empieza o deja de estar) y
  escrituras a SCB2/SCB4.
- Luego, sprite a sprite, se recorren sus líneas con sus escrituras a SCB1
  aplicadas al llegar a su línea. Una fila de la tabla `zrun` (sacada de
  `000-lo` al arrancar: cuántas líneas toma un rectángulo abierto en cada línea
  de zoom, hacia abajo o hacia arriba) evita recorrer las líneas una a una.
- La fix se dibuja al final fila a fila (8 líneas) leyendo la VRAM; solo las
  filas a las que llega una escritura del mapa fix guardan instantáneas de las
  líneas escritas.
- Las escrituras de VRAM de la imagen se clasifican una vez en listas
  compactas (SCB2/SCB4, mapa fix, SCB1, resto).

Si las tablas del camino de sprites pudieran quedarse cortas, se usa el de
líneas. Los rectángulos de un tramo (misma tesela, paleta, líneas y pasos)
salen juntos hacia el receptor (`lspc_piece_t`).

El RDP no escribe colores sino números de color: superficie RGBA16, teselas CI4
con un TLUT que guarda `(id << 1) | opaco` (el color 0 de cada paleta con
alfa 0, descartado por la comparación de alfa como el `if (gfx)` de MAME),
modo de 1 ciclo, muestreo puntual, sin dither ni mezcla: la palabra del TLUT
llega a la superficie bit a bit (bits 15..1). Fondo: pen 0xFFF (`m_bg_pen`).
Los comandos del RDP los escribe la CPU directamente en un búfer sin caché
(`rdp_lspc_run`: renumera la paleta, fija el bloque en la caché de sprites,
prepara TMEM y la tesela una vez por tramo y escribe un `TEXTURE_RECTANGLE` por
trozo) y se lanzan con `rdpq_exec`. TMEM: 4 grupos de 512 bytes con 4 teselas
consecutivas cada uno (una carga), el menos usado sale; sincronizaciones como
las de autosync de libdragon.

Color (`src/colour.c`, `src/rsp_colour.S`): cada palabra de paleta distinta
recibe un id (las entradas que se escriben durante la imagen, uno propio); la
imagen se corta en bandas en las líneas de esas escrituras, cada una con su
tabla id → color de 32 bits (niveles de MAME), y la RSP convierte la superficie
de ids a la salida de 32 bits por bandas, mientras la CPU queda libre. Si no
caben (853 ids, 8 bandas), lo hace la CPU como antes. Hasta lane-b c016b63
eran 640 ids (4 bytes por color), y el playtest con más colores en pantalla
llegó a necesitar 744 (PERFORMANCE, «Color en la CPU en el playtest»). Con 16 bits no se podrían
dar los niveles de 8 bits de MAME.

Coste de la RSP medido en ares (`kof98-video-bench.z64`, segunda pasada, por
fotograma): era de 10,9 ms con trozos de 64 píxeles y un bucle de 2 píxeles,
y 7,17 ms con trozos de 160 píxeles y 4 píxeles por vuelta en escalar. Ahora
son 3,24 ms (19,1 % del fotograma de 16 896 µs de la Neo Geo), iguales en
todos los fotogramas porque el trabajo es por píxel:

- El TLUT guarda (id << 2) | 1. Ocho pens se cargan con un `lqv`. Un `vmudl`
  por 0xC000 da 3·id, y un `vadd` le suma la base de la tabla: quedan las
  direcciones de sus colores (3 bytes por color). Esas direcciones se guardan con `sqv`, y se leen dos por
  palabra con `lw`: la primera sale con `srl` y la segunda vale tal cual,
  porque una dirección de DMEM solo usa los 12 bits bajos.
- Cada color se carga con un `llv` en un vector de cuatro colores. Su cuarto
  byte es el rojo del id siguiente, y un `vor` por vector pone el alfa 0xff
  en su lugar antes del `sqv`. Son 2,25 ciclos por píxel sin esperas: las
  instrucciones de la VU van emparejadas.
- Se trabaja en trozos de 80 píxeles: 10 vectores de pens, salida en dos
  búferes alternos y la DMA de entrada y de salida solapada con el cálculo.
  La DMEM está llena: 3520 de 3536 bytes libres, con la tabla de 853 colores
  (2560 bytes).
- El bucle lo escribe desenrollado `tools/gen_rsp_colour.py`, ordenado con
  las reglas del pipeline de ares (`n64/rsp/rsp.hpp`):
  - un registro cargado no se usa hasta tres huecos después, y un registro
    vectorial hasta cuatro;
  - un `sqv`, `mtc0`, `mfc0` o `mfc2` no lleva una carga dos huecos antes;
  - una VU se empareja con la SU que la precede (ares empareja cada
    instrucción con la siguiente).

  `mfc2` cuenta como carga y como almacenamiento, y con él el bucle iba a
  5,2 ms.
- Son 223 ciclos por trozo de 80 píxeles, más ≈ 24 µs fijos por fotograma
  (la tabla y el comando). Con la tabla de 3 bytes, unos 4 huecos más por
  trozo (el último `sqv` y el último `vor` pasan al final del trozo). En el
  bench sin entradas (12 300 fotogramas, mismo árbol), RSP+RDP pasa de 3,2
  a 3,3 ms de mediana. En el combate 2, la mediana por ventana pasa de 6732
  a 6819 µs. La CPU no cambia.
- Dos saltos que nunca se toman parten el trozo. ares solo avanza la DMA de
  la RSP entre bloques recompilados, y sin ellos la entrada del trozo
  siguiente esperaba al final del bloque (3,64 ms). En hardware, donde la
  DMA corre a la vez, solo cuestan dos huecos por trozo.
- En hardware la cifra la dará MiSTer (docs/MISTER_BENCH.md).

Iguales a MAME: 39/39, los 241 consecutivos 7060–7300 de la partida y
560/560 en el cartucho de tiempos. Con la tabla de 3 bytes: 39/39, y playv
4406/4406 con los ids desde 213 (`make KOF_COLOUR_ID_BASE=213`), que usan
el final de la tabla hasta el id 852.

## Teselas de sprites comprimidas

`build_sprites.c` reproduce la región `sprites` de MAME (c1/c2, c3/c4, c5/c6,
c7/c8 con `ROM_LOAD16_BYTE`), decodifica cada tesela como
`optimize_helper` de MAME y la guarda en CI4 de 16×16 (128 bytes). Bloques de
64 teselas (8 KiB) comprimidos con el LZ4 de análisis óptimo del port de
Metal Slug X; cada bloque se decodifica de vuelta antes de escribirlo. Desde
esta ronda los bloques son de 8 teselas (1 KiB, `KOF_SPR_BLOCK_TILES`).

- 64 MiB (524 288 teselas, 65 536 bloques de 8) → 35 936 094 bytes de datos
  (53,5 %); `sprites.pak` = 36 198 258 bytes (con bloques de 64 teselas eran
  31,7 MB: el LZ4 comprime peor bloques pequeños, pero el cartucho de 64 MB
  sigue sobrado).
- En la N64 (`src/spr_cache.c`): 3072 huecos de 1 KiB en RDRAM (3 MiB). Un
  fotograma fija sus bloques; el hueco nuevo es el primero, desde la manecilla,
  que no usa el fotograma actual. Durante la construcción solo se asigna el
  hueco; la lectura y la decodificación de los bloques nuevos van todas juntas
  después (`spr_cache_flush`), antes del dibujo.
- `spr_cache_flush`: DMA del PI asíncrono a dos búferes intermedios (el PI lee
  el bloque i+1 mientras la CPU decodifica el i; dirección del PI alineada a
  8 bytes y desplazamiento en el búfer); el hueco destino se marca con
  `cache 0x0D` (Create Dirty Exclusive: válido y sucio sin leer la RDRAM) y
  se escribe de vuelta al final. `dfs_rom_addr` da una dirección KSEG1 que
  `dma_read_async` no enmascara: se pasa `& 0x1FFFFFFF`.

### Coste de los fallos (ares)

Reparto medido antes del cambio (bloques de 64 teselas, 8 KiB): un bloque
(7223) 2371 µs, de ellos 782 µs de DMA del PI (4032 bytes, ≈ 0,19 µs por
byte) y el resto la decodificación LZ4 con el relleno de líneas de la caché de
datos del destino; 25 bloques (7110) 44,6 ms, 15,1 de DMA. La subida a TMEM
no cambia con los fallos (va con el dibujo). Lo que se hizo, por medida:
(a) granularidad de 8 teselas: un fallo trae 1 KiB, no 8; (b) DMA asíncrono
solapado con la decodificación; (c) sin relleno de líneas del destino
(`cache 0x0D`). Con todo, iguales a MAME 39/39 y 241/241 (7060–7300):

| fotograma | bloques nuevos (8 teselas) | `cache_us` | espera de DMA |
|---|---|---|---|
| 7176 | 1 | 0,24 ms | — |
| 7253 | 2 | 0,53 ms | — |
| 7223 | 4 | 0,81 ms | — |
| 7119 | 6 | 1,15 ms | — |
| 7060 | 47 | 8,7 ms | — |
| 7110 | 137 | 18,4 ms | 1,5 ms |

≈ 0,2 ms por bloque de 1 KiB (antes 2,1–2,4 ms por bloque de 8 KiB). En el
attract, `cache_us` medio 3,2 ms y máximo 16,0 ms (antes 8,6 y 34,9).

Fallos no precargables de la partida capturada (5300–13300, solo objetos:
bloques que se usan en el primer fotograma de su animación; el resto se
conoce 1–60 fotogramas antes, `anim` de `sprite_sets.txt`): 381 de 1091
primeros usos, en 111 fotogramas:

| bloques en el fotograma | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 12 | 24 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| fotogramas | 19 | 28 | 28 | 14 | 7 | 5 | 1 | 5 | 2 | 1 | 1 |

En combate el peor es de 9 bloques (7311, 11706): ≈ 1,8 ms con la pendiente
medida, dentro de los 2 ms. Pasan de 2 ms solo 5382 (24 bloques, pantalla
de resultado de la selección) y 5479 (12, selección de orden), fuera del
combate. Los mapas de escenario (preparables exactos desde 5341) y las
pantallas de 0x027338 (sección siguiente, 176 bloques fijos) no entran en la
cuenta porque se conocen antes.

## Precarga: teselas de cada personaje y escenario (programa 68K)

`tools/sprite_sets.py` → `build/prog/sprite_sets.txt` (en la compilación,
fuera de git) traduce la rutina de sprites de objetos del programa
(imagen de `tools/kof98_program.py`; direcciones en la cabecera del script):

- Cada objeto tiene un juego S (palabra +112). `0x005da2`: su tabla de piezas
  es el largo de 0x240000 + 4·S (banco 1 del p2, el que `0x005f24` pone para
  dibujar). Juegos 0–40: 0–37 personajes, 38–40 del sistema (efectos,
  marcadores, pantallas). Disposición: piezas de S, tabla de S, largo con la
  dirección de la tabla de S+1.
- Una pieza: paleta, formato (11, tabla `0x0063a8`), columnas, filas y los
  datos; el conjunto de S son todas las teselas de todas sus piezas.
- Escenarios: id = nibble bajo de 0x10a7ea (`0x0910d4`), rutina de inicio en
  0x0910ea + 4·id (9 escenarios); mapas de fondo (`0x007b20`/`0x007bba`:
  filas, columnas, x, y y una celda larga por tesela) que su código carga,
  sea cual sea la variante (byte 0x10a7f1).

Validación con MAME (`tools/mame/trace_scb1.lua`, cada escritura de SCB1 con
su PC y el objeto; partida de `make capture-play`, fotogramas 5300–8460):
las 559 600 teselas que escribe la rutina de objetos están en el conjunto de
la tabla del objeto (juegos 0, 1, 2, 38, 39, 40), y las de los mapas del
escenario 0 (Japón: 0x0087ba, 0x008882, 0x007dc4), en sus mapas. De los 220
bloques de la partida, todos salvo 19 (480–529: retratos de «1st battle» y
selección de orden, rutina 0x02d930) están en los juegos y el escenario activos.

RAM del 68K (a5 = 0x108000; `tools/mame/dump_ram.lua` y escrituras vigiladas):

| | dirección | fijado (partida capturada) |
|---|---|---|
| equipo 1P (juegos de los 3) | 0x10a84e–0x10a850 | fotograma 5341 (fin de la selección) |
| equipo 2P | 0x10a85f–0x10a861 | 5341 |
| escenario | 0x10a7ea (nibble bajo) | 5341 |
| orden 1P / 2P | 0x10a854–56 / 0x10a865–67 | 6947 / 5701 (selección de orden) |
| luchador actual | +3 de cada equipo (0x10a84d / 0x10a85e) | `0x016a0a` pone +112 del luchador: miembro[orden[actual]] |
| variante del escenario | 0x10a7f1 | 7088 |

Así que desde el fotograma 5341 se saben los 6 juegos y el escenario, unos
1700 fotogramas antes del combate (selección de orden y «battle in …»).

Animaciones (`sprite_sets.py`, líneas `frames` y `anim`): el guion de la
animación a de un objeto es el número w[a] de la tabla de palabras del largo
0x0b9536 + 4·S, dentro de la tabla de guiones del largo de CPU 0x200002 + 4·S
con el banco 2 (512 por juego). Un guion son entradas de 6 bytes
(`0x005be8`): byte ≥ 0, fotograma (palabra +2) durante ese número de tics;
0xff vuelve a empezar y 0xfe se queda (fin); 0xfd caja de golpe, 0xfc sonido,
0xfb desplazamiento, 0xfa crea un objeto (tabla `0x005c28`). El fotograma k es
la entrada 6·k de la tabla del largo de CPU 0x200002 + 4·S con el banco 1
(`0x005c74`). Validado con `trace_scb1.lua` (`KOF_TRACE_OBJ=1`, una línea por
objeto dibujado) en los fotogramas 5300–13300 de la partida: los 60 903
dibujos de objetos usan fotogramas alcanzables desde los guiones de su juego;
55 748 están en el guion de la animación actual (+114) del objeto; 462 son de
objetos creados por otros (+114 = 0, los mueve su padre) y 4693 de
subobjetos con la tabla de piezas de otro juego (+112 distinto).

| juego | bloques (todas las piezas) | alcanzables por guiones | máx. en una animación |
|---|---|---|---|
| 0 | 223 | 210 | 24 |
| 1 | 145 | 144 | 11 |
| 2 | 152 | 152 | 17 |
| 38 / 39 / 40 | 82 / 95 / 336 | 82 / 95 / 334 | 21 / 12 / 13 |

(Esta parte es de la ronda con bloques de 64 teselas: 384 huecos de 8 KiB.)

¿Cabe un combate en 384 huecos precargando por animación? No, si se quiere
0 fallos en cualquier partida: lo que un combate puede pedir es la unión de
lo alcanzable de los dos luchadores, los juegos 38–40 y el escenario: 905
bloques en la ronda 1 capturada (0, 1, Japón), 1056 en toda la partida y
1114 en el peor caso (juegos 26 y 36, escenario 8): 8,7 MiB, más que toda la
RDRAM. Ese es el mínimo de huecos para 0 fallos garantizados.

En la partida capturada (220 bloques distintos; con LRU basta con 192 huecos
para no decodificar nada dos veces) y con 384 huecos:
- los mapas del escenario se pueden precargar exactos desde el fotograma
  5341 (43 bloques de Japón; quita 22 de los 25 de la ráfaga del 7110);
- al empezar una animación se conocen todos sus fotogramas: de los 209
  primeros usos de bloques de objetos, 112 llegan 1 fotograma o más después
  del inicio de su animación (precargables con presupuesto) y 97 en el
  primer fotograma de la animación, que la lógica del juego elige en ese
  momento (no precargables): como mucho 4 en un fotograma (≈ 9 ms en ares);
- las pantallas de `0x02d930` (retratos y rótulos de selección, orden, VS y
  resultado) salen de 27 composiciones fijas del programa (`layout` en
  `sprite_sets.txt`, arriba en el código de `tools/sprite_sets.py`): 1233
  teselas, 176 bloques de 8 (176 KiB). Las 352 teselas que escribe
  0x02d930 en 5300–8460 están todas ahí; caben precargadas fijas en 3 MiB;
- las tiras animadas de escenario de `0x008906` salen de los guiones que
  recorre `0x091f52` (`strips` en `sprite_sets.txt`): escenario 0 (Japón),
  1 guion, 37 teselas, 6 bloques de 8; 2: 25 bloques; 3: 13 guiones, 65
  bloques; 5: 10 guiones, 106 bloques. Las 37 teselas que escribe 0x00892e
  en 5300–8460 son las del escenario 0. Sin encontrar: el guion del paso de
  0x092c88 (escenario 8; nada en el programa apunta a su rutina 0x092c7a).
Ninguna política exacta da 0 fallos con 384 huecos: sin saber la animación
siguiente, el mínimo es el de arriba.

Tamaño: un personaje son 102–286 bloques (0,8–2,2 MiB) y el juego 40, 336.
Lo activo en un combate (2 luchadores, juegos 38–40, escenario) suma unos
900 bloques, más que los 384 huecos (3 MiB); la partida capturada usa 220.
La precarga útil va por animación, no por personaje entero (pendiente).

## Decisiones propias del port (no traducidas)

- Salida de 320×240: las 224 líneas del Neo Geo van en las líneas 8..231 y
  las 8 de arriba y las 8 de abajo, en negro. La comparación es sobre esas 224.
- Ids de color en el RDP y el color en la RSP (en la CPU si no cabe), con las paletas renumeradas según aparecen (arriba); Expansion Pak obligatorio.
- VI a 59,183 Hz NTSC: `src/neo_vi.c`, igual que `msx_vi` de Metal Slug X.

## Tiempos medidos en ares (39 fotogramas del attract)

CPU del vídeo por fotograma (sin la decodificación de bloques nuevos, que va
aparte); el color corre en la RSP en paralelo:

Con el juego de fotogramas recapturado (ver Captura):

| | mín | máx | media |
|---|---|---|---|
| construcción y comandos del RDP | 1,8 ms | 13,3 ms | 7,7 ms |
| preparar y lanzar el color (CPU) | 0,3 ms | 1,8 ms | 0,9 ms |
| total de CPU | 2,1 ms | 14,1 ms | 8,7 ms |
| decodificación de bloques (`cache_us`) | 0 | 34,9 ms | 8,6 ms |

Modelo de tiempos de ares 146 (`ares/n64/cpu`): cada instrucción cuenta 1 tick
de COUNT (46,875 MHz) y cada carga o escritura con caché, 1 más; un fallo de
la caché de datos (8 KiB, línea de 16 bytes, correspondencia directa) cuesta
40 ticks más otros 40 si hay que escribir la línea sucia; un fallo de la de
instrucciones (16 KiB, línea de 32 bytes), 48. Las escrituras sin caché a la
RDRAM no cuestan nada extra en ares (en hardware sí). Por eso el código que
corre por cada rectángulo va junto en `.text.0hot` (`LSPC_HOT`; el enlazado
ordena las secciones por nombre), y la disposición de los datos estáticos
importa: añadir un array estático de 12 KB en `colour.c` subió la construcción
2 ms por conflictos en la caché de datos (se reservó en el heap).

Con paraLLEl-RDP el RDP no consume tiempo emulado: los comandos se pasan a la
GPU al llegar y solo `SYNC_FULL` espera. El tiempo de dibujo real del RDP y el
de la RSP hay que medirlos en hardware.

Fallos de la caché de sprites: 149 bloques en total (de 0 a 15 por fotograma, con
la caché vacía al principio). En la prueba los fotogramas están muy separados;
la partida real va en la sección siguiente.
Máximo de rectángulos en un fotograma: 5849 (zoom).

## Caché de sprites en partida real (fotogramas consecutivos)

Captura en MAME 0.264 de 3904 fotogramas consecutivos de una partida con
monedas y START (entradas en `capture_video.py --inputs`, sin elegir
personajes: el temporizador elige; `make capture-play`, entradas en
`tools/mame/play_inputs.txt`):

- 5300–5720: fin de la selección → «1st battle» → selección de orden;
- 6900–8460: fin de la selección de orden → VS → «battle in Japan» → ronda 1
  → 20 s de combate;
- 9440–10340: KO de la ronda 1 → ronda 2 (personaje nuevo);
- 12240–13260: KO de la ronda 2 → ronda 3 (personaje nuevo).

Los 3904 son iguales a MAME en el host (`test_lspc` sobre cada tramo), y los
241 consecutivos 7060–7300 (el corte a la ronda 1 incluido), también en ares.
`tools/cache_sim.c` reproduce la elección de huecos de `spr_cache.c` sobre los
rectángulos de `lspc.c`, con la caché pasando de un fotograma al siguiente:

| | |
|---|---|
| bloques distintos en los 3904 fotogramas | 220 (1,7 MiB) |
| bloques usados por fotograma | 4–35 |
| fotogramas sin bloques nuevos | 3765 de 3903 |
| con 1 / 2 / 3 / 4 / 5 nuevos | 104 / 24 / 5 / 2 / 2 |
| ráfaga mayor | 25 bloques en 7110 (corte de «battle in Japan» a la ronda 1: escenario y equipos) |
| cambio de ronda (personaje nuevo) | 3 bloques (9883) y 5 + 1 (12713–12714) con la caché de los tramos anteriores; 7 y 9 con la caché vacía |
| huecos para no decodificar dos veces | 192 (1,5 MiB); con 128, 6 redecodificaciones; con 64, 98 |

Coste en ares (7060–7300): 25 bloques, 44,5 ms en 7110; un bloque suelto, de
2,2 a 2,4 ms; dos, de 4,1 a 4,9 ms. En combate la construcción sube a 7,5–8,1 ms
y el color a 2,4 ms por fotograma.

Lo que dice la VRAM: de los 220 fallos, 205 usan bloques que no aparecen en
los rectángulos del estado de VRAM del final de la imagen anterior (sin las
escrituras del fotograma). kof98 escribe el SCB1 en el vblank justo antes de
la imagen que lo usa, así que la VRAM no da un fotograma de adelanto. El
adelanto exacto de un fotograma solo existe si el 68K corre un fotograma por
delante del vídeo (las escrituras de F+1 se conocen al dibujar F).

Presupuesto: en combate la decodificación necesaria cabe en 0–3 bloques por
fotograma (≤ 4,9 ms medidos); las ráfagas (25 bloques al empezar el combate,
5–9 al entrar un personaje) no caben en un fotograma y caen siempre justo
después de una pantalla del propio juego que dura muchos fotogramas
(«battle in Japan», «Round N»). Un presupuesto exacto se mide, no se estima:
decodificar con un límite de ticks de COUNT por fotograma (`TICKS_READ`) y
dejar el resto para el siguiente; sin adelanto, solo se puede aplicar a
bloques precargados, nunca a los que pide el fotograma (cambiaría la imagen).


## CPU del vídeo por fotograma: reparto y cadena (ares)

Medido con las líneas `KOF PROF` y `KOF FRAME` del cartucho (mediana / máximo
por fotograma, µs de COUNT; sin las lecturas de los ficheros de la prueba ni
el CRC). Combate = los 241 fotogramas consecutivos 7060–7300; attract = los 39.

| etapa | combate antes | combate ahora | attract antes | attract ahora |
|---|---|---|---|---|
| preparación (escrituras antes de la línea 16, tablas por ranura) | 302 / 986 | 341 / 941 | 290 / 454 | 296 / 420 |
| SCB3 y reparto de escrituras | 726 / 7584 | 721 / 7561 | 681 / 1637 | 657 / 1609 |
| items (tramos por sprite) | 757 / 3820 | 720 / 3852 | 795 / 2403 | 762 / 2281 |
| sprites (líneas, runs y comandos del RDP) | 4319 / 6217 | 3807 / 5656 | 4962 / 9750 | 4311 / 9318 |
| capa fix | 715 / 3260 | 595 / 2742 | 724 / 1529 | 603 / 1110 |
| paleta: tablas de color (`colour_prepare`) | 2312 / 2665 | 669 / 2268 | 658 / 1742 | 356 / 1282 |
| lanzar RDP y color | 197 / 264 | 93 / 123 | 184 / 233 | 92 / 108 |
| espera a la RSP y al RDP | 7201 / 7217 | 5 / 6 | 7197 / 7201 | 5 / 5 |
| **CPU sin fallos de caché de sprites** | **9619 / 19758** | **7892 / 18947** | **8903 / 13361** | **7793 / 12177** |
| CPU ocupada contando la espera | 16,8 ms | 7,9 ms | 16,1 ms | 7,8 ms |
| decodificación de bloques (aparte) | 0 / 18426 | 0 / 17771 | 1661 / 16006 | 1649 / 15703 |

En combate: 539 rectángulos de sprite y 73 de fix (medianas). Antes de pasar
los comandos a la RSP, la etapa de sprites se repartía en unos 2,0 ms de
escritura de comandos del RDP (`rdp_lspc_run`, ≈ 160 ticks por llamada),
1,4 ms de `item_lines` y el resto en runs y recorridos por sprite; ahora la
CPU solo deja un registro de 32 bytes por rectángulo. En ares
cada instrucción cuenta 1 tick de COUNT (la mitad del reloj de la CPU), así
que estas cifras son un modelo del emulador: hay que medirlas en hardware.

Qué se hizo:
- Cadena de dos fotogramas (`src/main.c`): el fotograma N se construye y se
  encola mientras el RDP y la RSP dibujan y colorean el N-1; solo después se
  espera al punto de sincronía del N-1 (≤ 21 µs). Alternan los búferes de
  comandos del RDP, las TLUT, las tablas de color y las superficies de pens;
  un bloque nuevo de sprites nunca toma un hueco que usó el fotograma anterior
  (`spr_cache.c`, `cache_sim.c`). Tras encolar el color hay que vaciar la
  cola (`rspq_flush`); si no, la RSP no empieza hasta el siguiente vaciado.
- `colour_prepare` reutiliza la TLUT y la tabla del fotograma anterior si se
  dibujan las mismas paletas, en el mismo orden, con las mismas palabras y sin
  escrituras durante la imagen (en combate, la mayoría de los fotogramas).
- Los estáticos de `lspc.c` van en secciones propias ordenadas
  (`.bss.0lspcNN`): con `-fdata-sections` y `--sort-section=name` los
  estáticos de todos los ficheros se intercalaban por nombre, y cambiar uno de
  `colour.c` movía los de `lspc.c` múltiplos de 4 KB entre sí en la caché de
  datos de 8 KB: la etapa de sprites variaba de 4,3 a 7,7 ms con el mismo
  código. Ahora la disposición es fija.
- Los comandos del RDP de los rectángulos los escribe la RSP
  (`src/rsp_rects.S`, overlay de rspq con `RDPQ_Send`): la CPU deja por
  run (`lspc_run_t`: líneas, x, zoom horizontal, fila y paso, flip) un
  registro de 32 bytes con la dirección de su grupo de teselas y la paleta
  renumerada, y el microcódigo hace la máquina de estados del escritor de la
  CPU (TLUT por grupo, carga del bloque en TMEM, descriptor) y un
  TEXTURE_RECTANGLE por pieza del run (`lspc_run_pieces`: tabla de piezas
  del zoom, vuelta en 0x200 y recorte en 320; la tabla volteada se deriva con
  s0 = 15 - s0, comprobado en `rdp_lspc_init`). `tools/test_lspc.c` compara
  `lspc_run_pieces` con el bucle de píxeles de `draw_sprites` para cada x,
  zoom y flip (0 de 16384 distintos). El escritor de la CPU sigue con
  `KOF_RECTS_RSP=0`. Como el RDP lee el bloque después de que la CPU deje el
  registro, un bloque usado por el fotograma se fija en la caché
  (`spr_cache_pin`, filtro por bloque y fotograma) para que uno nuevo no lo
  reemplace antes de dibujarse.
- `item_lines` en la RSP (`KOF_RECTS_JOBS=1`, apagado por defecto): la CPU
  da cada tramo de un sprite como trabajo (`lspc_job_t`: sus teselas en el
  orden en que las dibujan sus líneas, paleta renumerada y bloque fijado) y
  la RSP saca los runs con la regla de `put()`, la fila de 000-lo y la fila
  de `zrun` del zoom por DMA (`lspc_jobs_run` es el modelo en C; en el host
  las tres rutas dan los mismos rectángulos en 740 fotogramas). Medido y
  dejado apagado: ver PERFORMANCE.md.
- Datos calientes de `main.c` y `spr_cache.c` en las secciones fijas
  (`LSPC_HOT_DATA`).
- `colour_prepare` recibe solo las escrituras de paleta, separadas al leer
  las escrituras del fotograma (antes recorría todas).

## Pendiente

- Carga de RSP del vídeo (ares, `kof98-video-bench.z64`, docs/MISTER_BENCH.md),
  sobre 16 896 µs:
  - combate: 4965 µs de mediana (29,4 %) y 5398 de máximo (31,9 %);
  - attract: 4970 µs (29,4 %) y 8559 (50,7 %).

  El color son 3,24 ms fijos. Los rectángulos son 1,73 ms de mediana y hasta
  5,33 ms en attract (con un registro por run, N4: 2,49 ms y 6,71). Falta
  medirlo en MiSTer.

- CPU del vídeo: el objetivo de ≤ 4 ms por fotograma en combate (sin fallos)
  no se alcanza: 7,9 ms de mediana en ares (máx. 18,9, de fotogramas con
  muchas escrituras de SCB). Lo que falta, por lo medido: (1) procesar solo
  los sprites cuyas palabras SCB1–4 y escrituras cambian respecto al
  fotograma anterior (en combate ≈ 60 % de los ≈ 58 sprites activos no
  cambian; sprites, items y SCB3 suman ≈ 5,2 ms); (2) en el port, la
  preparación y el reparto de escrituras por tipo (≈ 0,5 ms) se pueden hacer
  al escribir la VRAM; (3) la capa fix (0,6 ms) solo cambia en pocas
  celdas por fotograma.
  Medido después (combate, mediana): de los 3,8 ms de la etapa de sprites,
  ≈ 1,1 ms son el sumidero de registros (`rdp_lspc_run`, ≈ 95 ticks por
  rectángulo), ≈ 0,9 ms `emit_run` sin el sumidero y ≈ 1,8 ms los items, las
  líneas y los runs. En los fotogramas de combate caen ≈ 450 escrituras de
  VRAM dentro de la imagen (≈ 400 de SCB1, 36 de SCB2/SCB4, 20 del mapa fix).
  Probado y descartado: guardar los runs de cada sprite y reenviarlos cuando
  sus items, sus 64 palabras de SCB1, la autoanimación y la máscara son las
  del fotograma anterior. Acierta en ≈ 95 % de los sprites (241/241 iguales),
  pero la etapa no baja (3,9 ms): leer la copia de SCB1, los items y los runs
  guardados cuesta en fallos de la caché de datos lo mismo que `item_lines`.
  Para bajar de verdad hace falta que la CPU toque menos memoria por sprite
  (p. ej. los runs y sus piezas en la RSP), no saltarse cálculo.
  Medir en hardware antes de decidir: ares cuenta 1 tick por instrucción.

- N4, runs a la RSP (`kof98-video-bench.z64`, ares, mediana de combate / máximo de attract, µs; 560/560 iguales a MAME en cada paso):

  | | CPU | sprites | RSP rect | RSP total | RSP máx. attract |
  |---|---|---|---|---|---|
  | antes (un registro por rectángulo) | 8186 | 3931 | 1730 | 4967 | 9344 |
  | paso 1 solo (un registro por run) | 7153 | 2761 | 2300 | 5539 | 9344 |
  | paso 1 + código del paso 2 apagado (lo que queda) | 7346 | 2954 | 2491 | 5725 | 9937 |
  | paso 2 encendido (`KOF_RECTS_JOBS=1`) | 6774 | 2365 | 4245 | 7482 | 14352 |
  | paso 3 (sobre el paso 1, sin el 2): zoom completo sin tablas, una pasada menos | 7032 | 2699 | 2490 | 5723 | 9937 |
  | color por paleta (caché de TLUT por paleta de origen) | 6187 | 2728 | 2482 | 5715 | 9939 |

  Paso 3 (sobre el paso 1, 560/560 iguales a MAME en ares; host: 280 imágenes iguales y 3904 fotogramas con las dos rutas iguales):
  - Zoom vertical 0xFF (el 94 % de los tramos del combate): su fila de 000-lo es la identidad (línea de zoom = tesela << 4 | fila), comprobada al arrancar junto con sus `zrun`, así que `item_lines` no lee ninguna de las dos tablas. Si la ROM no la diera, se usarían las tablas.
  - La última fila de un run sale de su paso (`zrun` garantiza un paso constante), sin otra lectura de 000-lo.
  - La comprobación de SCB3 y del modo en la imagen se hace en la misma pasada que cuenta las escrituras (antes era una pasada propia).
  - Efecto: sprites 2954 → 2699 µs, SCB3 839 → 729, CPU 7346 → 7032 (mediana de combate).
  - Probado y descartado: leer el mapa fix por columnas a una copia (fix +180 µs: las 40 líneas de caché de una fila ya se reutilizan en las 8 filas siguientes) y escribir los registros con 4 stores de 64 bits en vez de 7 de 32 (sin cambio).
  - Perfil del combate antes del paso 3 (mediana, µs): `item_lines` 1630 para ≈ 55 tramos y ≈ 514 vueltas por fotograma, el sumidero de registros 864 para ≈ 503 runs, la ordenación de los tramos 157. Por vuelta son ≈ 280 ciclos, muchos más que sus instrucciones: el resto se atribuye a fallos de la caché de datos (SCB1, 000-lo, `zrun`, runs), sin medirlo por separado.
  - El color era bimodal (≈ 0,2 ms o ≈ 1,85 ms en 114 de 241 fotogramas del combate). Causa (simulada en el host con los mismos fotogramas): `colour_prepare` solo reutilizaba las tablas del fotograma anterior si las paletas dibujadas salían en el mismo orden y con las mismas palabras; el orden (el de su primera aparición en la construcción) cambiaba en 101 fotogramas y el número de paletas en 17. Sin escrituras durante la imagen en ninguno.
  - Ahora `colour.c` guarda, por paleta de origen (0-255 del banco), sus 16 palabras y sus palabras de TLUT (ids de la tabla actual). Sin escrituras durante la imagen y con la misma sombra, un fotograma solo rehace las paletas cuyas palabras cambiaron, sea cual sea su orden. Una palabra nueva añade un id al final de la tabla, en el otro juego de tablas si la RSP puede estar leyendo este. Si no caben (640 ids; hoy 853) o hay escrituras durante la imagen, se hace la pasada completa, que empieza de nuevo los ids y la caché.
  - Mismo resultado que la pasada completa: cada entrada da el mismo color (`colour_rgba` de su palabra con la sombra del fotograma). 560/560 iguales a MAME en ares. Color del combate: fotogramas de más de 1 ms 114 → 3; mediana 667 → 614 µs; CPU 7032 → 6187 µs. El máximo sube de 2,29 a 3,0 ms: es un fotograma que intenta reutilizar y acaba haciendo la pasada completa.

  El paso 2 ahorra 0,4 ms de CPU y cuesta 1,9 ms de RSP (14,4 ms de máximo en attract, por encima del presupuesto de ≈ 10 ms): la CPU sigue gastando ≈ 1,0 ms en recorrer las teselas de los trabajos y ≈ 0,76 ms en renumerarlas y fijarlas. No compensa; queda apagado. Con el código del paso 2 presente y apagado la etapa de sprites es ≈ 0,2 ms más lenta que el paso 1 solo (disposición de código y datos, ver arriba).

- N4, caché de la capa fix por filas (`lspc.c` `fix_emit_rows`, `kof98-video-bench.z64`, 560/560 iguales a MAME; host: `test_lspc` 280/280 y `playAll` 421 imágenes con la ruta de continuidad comprobada):
  - Por cada fila dibujada sin escrituras del mapa fix después de su primera línea se guardan sus 40 palabras y sus runs tal como fueron al sumidero. Una fila con las mismas palabras y la misma tabla de teselas vacías da los mismos runs (`fix_emit_rows` no lee nada más), así que salen otra vez tal cual, en las mismas llamadas, sin construirlos celda a celda. Las filas con escrituras dentro de sus 8 líneas se construyen siempre.
  - Comparar una fila son 40 lecturas. Si el estado sigue a la última construcción (`lspc_state_t.follows`: `kof_main.c` lo sabe por el número de fotograma y la ausencia de escrituras perdidas, `main.c` por nombres de captura consecutivos), esa construcción no cambió el mapa durante su imagen y ninguna escritura temprana lo cambia, ni siquiera se compara. Con `-DLSPC_CHECK_FOLLOWS` (la regla de `test_lspc` lo pone) se compara igualmente y para si difiere.
  - Primera versión (por imagen entera: se reutilizaba solo si el mapa entero era igual): combate 695 → 337 µs, attract 694 → 861 µs (las 39 imágenes del attract son sueltas y fallaban casi todas). En el combate de demostración nativo (4860-5400, ver abajo) casi la mitad de las imágenes fallaban: la barra de poder anima teselas fix.
  - Por filas: bench combate 371 µs, attract 722 µs (máx. 2712 y 1729, antes 4878 y 2072 sin caché). Nativo 4860-5400: 26,5 de 28 filas por imagen salen de la caché, fix 1100 → 950 µs. Lo que queda es el sumidero: un registro por celda no vacía.
- N4, conciliación con el combate de demostración nativo (`kof98-native.z64`, `KOF_BENCH_AUTO=4860 KOF_BENCH_FRAMES=540`, mismas líneas `KOF VIDEO` que la ROM normal; medianas por ventana de 60, µs):

  | | bench (combate de captura) | nativo 4860-5400 |
  |---|---|---|
  | registros por imagen | ≈ 612 (539 sprite + 73 fix) | 1020-1050 |
  | prep / SCB3 / items | 302 / 727 / 749 | 370 / 930 / 960 |
  | sprites | 2686 | 4000-4250 |
  | fix | 337 (371 por filas) | 1100 (950 por filas) |
  | color | 714 | 450-500 |
  | copia (registro de escrituras, `vundo`) | — | 590-700 |
  | descompresión (fallos de sprites) | aparte | 200-1000 (0-4 fallos) |
  | VID (CPU de vídeo) | 5,8 ms | 9,0-9,1 ms |
  | RSP+RDP | 5,7 ms | 6,9 ms |

  - No es la misma escena: el combate de demostración tiene ≈ 1,7 veces los registros del combate de la captura (dos personajes grandes, escenario y barra con más celdas fix). Por registro, sprites y RSP cuestan lo mismo. El resto lo explican la copia (≈ 900 escrituras por fotograma: `vundo` lee `snap_vram` con fallos de caché) y los fallos de sprites.
  - RSP+RDP se medía en el fotograma con `frame_no & 7 == 0`. Con el frameskip a 3 (se construye una imagen de cada 4) esos fotogramas casi nunca se construían y la línea repetía un valor antiguo. Ahora se mide una de cada 8 imágenes construidas.
  - Probado y descartado: registros con caché en vez de 7 stores sin caché (líneas creadas sucias con CACHE 0x0D y escritura de vuelta de todos los registros antes de la RSP). En ares: sprites 2686 → 3357 µs y fix 337 → 404, 560/560 iguales. En hardware real podría ser al revés (ráfagas en vez de stores sueltos): queda para medir con los cartuchos de MiSTer.
  - Probado y descartado: registros compactos de 16 bytes (4 stores sin caché en vez de 7: `flip << 29 | fix << 28 | pal << 20 | code`, `line0/line1`, `x << 16 | r0 << 8 | step`, `zx << 24 | dirección`), que la RSP expandía a los 32 bytes tras cada DMA. 560/560 iguales a MAME, pero en ares sprites 2696 → 2783 µs, fix 371 → 395 y RSP de rectángulos 2487 → 2804. ares no cobra apenas los stores sin caché, así que en ares el sumidero no se abarata quitando stores. Habría que medirlo en hardware.
  - `vundo` quitado: cada escritura de VRAM del registro (`lspc_write_t.old`) lleva la palabra que había justo antes, guardada al escribir (`nhw_vram_data_w`, los `wlog` de `nhw.c` y `neo_hw.c`; la línea ya está en la caché). El reintento deshace el registro hacia atrás con esos valores. `kof98-check` comprueba en cada fotograma que la primera escritura a cada palabra trae el valor de la instantánea. Nativo 4860-5400: copia 630 → 465 µs, VID 9,0 → 8,8 ms. Lo que queda de la copia es recorrer las ≈ 900 entradas buscando paletas y latches.
  - Lo que más pesa en esa ventana: el sumidero (un registro de 32 bytes con 7 stores sin caché por run; ≈ 1000 por imagen) dentro de sprites y fix, y la copia. Siguiente paso posible: registros fix más cortos (cambia `rsp_rects.S`), y `vundo` tomado en `nhw` al escribir (el valor viejo ya está en la línea que se escribe; cambia `lspc_write_t`).
- N4, construcción incremental (pasada 42, ROM de producción con WAV64, 188 ventanas de 60 fotogramas en ares, frente a la ROM 5, pasada 41, en las mismas ventanas). Probado y descartado: caché por fila de la capa fix.
  - Mecanismo: se reutilizaban los rectángulos de cada fila mientras ninguna de sus palabras se escribiera. Los bits sucios salían del registro de escrituras del fotograma (el mismo en `neo_hw` y en `nhw`). Los fotogramas saltados por el frameskip también marcaban sus filas.
  - Equivalencia: idéntica a la ruta línea a línea en 943 fotogramas, consecutivos donde los había (bench_play 7060–7300, play 5300–5720). Se reutilizaba el 77 % de las filas.
  - Medianas en µs:

    | Etapa | Antes (pasada 41) | Después (pasada 42) |
    |---|---|---|
    | fix | 676 | 593 |
    | prep | 316 | 457 |
    | sprites | 4618 | 5208 |
    | build | 7509 | 8215 |

  - Por qué no compensa: marcar las filas recorre todas las escrituras del fotograma (≈ 560), y la etapa de sprites sube por el cambio de disposición de código y datos (ver «Los estáticos de `lspc.c`» arriba). Lo que queda de la capa fix es el sumidero, un registro por rectángulo, que hay que emitir cada fotograma porque la pantalla se redibuja entera.
  - Conclusión, la misma que la del intento con los runs por sprite: saltarse cálculo no baja la CPU en ares. Lo que pesa es emitir los registros de cada rectángulo y recorrer los items. Para bajar a ≤ 5 ms hay que sacar de la CPU la generación de runs y piezas (llevarla a la RSP) o reducir los rectángulos, no cachear su resultado.
  - Hay que medirlo en hardware: ares cuenta 1 tick por instrucción.
- Fallos: la precarga con adelanto (opción d: bloques de animaciones, mapas y
  pantallas en fotogramas libres) necesita el estado del 68K y no se puede
  hacer en el cartucho de prueba de vídeo, que solo ve SCB1; va con el 68K
  recompilado. Sin adelanto, 5382 (24 bloques, ≈ 4,8 ms con la pendiente medida) y 5479 (12) pasan de
  2 ms. No se ha probado otro compresor (opción c): el coste restante por
  bloque es la decodificación LZ4 de la CPU (≈ 2,5k ticks de escritura de
  vuelta del destino incluidos).

- Rendimiento: la CPU del vídeo tiene 7,9 ms de mediana en combate en ares
  (ver arriba). Lo que más pesa: los recorridos por sprite y las líneas de
  cada item. Las cifras son de ares; falta medirlas en
  hardware o MiSTer, junto con el tiempo del RDP y de la RSP.
- Precarga: los conjuntos por juego y escenario ya salen del programa (arriba),
  pero no caben enteros en 3 MiB. Falta: (1) traducir el intérprete de
  animaciones (tabla de animaciones de 0x200002 + 4·S en el banco 2,
  `0x005da2`) para tener los bloques de cada animación; (2) el guion de
  tiras del escenario 8 (arriba); (3) las variantes de personaje (+218 del objeto,
  byte +7 del equipo) no se han comprobado. Las cifras de partida real son de
  una sola partida (Japón, 3 rondas, sin elegir personajes).
- Cambios de fuente de la fix, banco de paleta o sombra en mitad de la imagen:
  detectados y rechazados por `build_romfs.py`; no aparecen en los fotogramas
  capturados.
- No probado todavía en MiSTer ni en hardware real.
