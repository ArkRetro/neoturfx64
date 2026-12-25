# turfmast: la lógica nativa sin tiempo y su cartucho

El 68000 de `turfmast` como C nativo, sin ciclos y sin intérprete detrás (`docs/P1_SIN_MAQUINA.md` tiene el método).
Un paso del juego por VBlank del N64, y los pasos que en la recreativa tardan más, los mismos VBlanks ("Los pasos largos").

## Hacerlo

    sh tools/gen_turf.sh                     # build/p1/turfmast_native.c
    GAME=turfmast sh tools/p1host.sh         # build/p1/p1boot, el mismo código en el anfitrión (N=0: sin recompilarlo)
    make turfmast-p1.z64 P1_PLAY=1           # el cartucho
    make turfmast-p1.z64 P1_PLAY=1 KOF_REPLAY=registro KOF_FRAME_LOG=1 P1_HASH=1   # el de medir, con las entradas de un registro

## Los destinos de los saltos indirectos

`tools/code_pointers.py` los saca de la ROM: 41 `JMP`/`JSR (An)` en el cartucho. Sus reglas están en la cabecera del
programa. Las trazas de MAME (`build/cov`) sirven de comprobación. Con partidas de pulsaciones al azar en el
anfitrión salieron tres clases que faltaban: rutinas de los guiones de animación que empiezan tras datos (0x6F0C6,
0x6CF50), una tabla cuyo salto lleva un `MOVEM` en medio (0x836C) y un `LEA` cuyo `JSR` está tras una bifurcación
(0xB3BE, 0xB3DA). Un destino sin código nativo para el cartucho en la pantalla de error con su dirección
(`NAT_NOINTERP`, native_rt.h); no se salta ni se adivina.

## IRQ2

La rutina está en 0x102EA8. Dos pantallas la activan, y las dos solo escriben VRAM (la escala vertical y horizontal
0x8000, la posición Y 0x8200 y la X 0x8400 de una tira, por líneas); ninguna toca paletas.

* 0x63778, la vista desde la bola: 0x63B5E y las que se encadenan desde ella (0x63BAA a 0x63F1E), una cada dos líneas.
* 0x6E4FC: 0x6E81A, 64 disparos de una línea.

El temporizador es el de neogeo.cpp y solo dentro de esos manejadores se cuenta tiempo (`TIMED`, native68k.py), para
que cada escritura caiga en su línea: el disparo, el fin de la instrucción en curso (el juego está en su espera,
0xD59C), la excepción con la espera al reloj E, los ciclos del manejador y el lugar del acceso en la instrucción.
`tools/turf_raster.py` compara esas escrituras con las de las capturas: iguales y en la misma línea en los nueve cuadros
con IRQ2. Lo único que no se conoce es en qué instrucción de la espera cae el primer disparo de cada cuadro.

## Lecturas fuera del mapa

0x62400 recorre una lista sin mirar sus huecos (0xFFFFFFFF) y lee 0xFFFFFF. MAME da la palabra que hay en el bus, el
siguiente código de operación; p1hw.c `p1_open_bus` la lee de la ROM para esas tres instrucciones. Cualquier otra se avisa.

## Las comprobaciones

    tools/turf_cmp.py      # RAM por paso contra una captura
    tools/turf_vram.py     # VRAM y paletas contra sus cuadros de vídeo
    tools/turf_raster.py   # las escrituras de IRQ2, por línea
    tools/turf_vb.py       # VBlank a VBlank contra una captura, también dentro de los pasos largos
    tools/turf_steps.py   # las entradas de la captura en pasos; --pads: como registro para KOF_REPLAY

Lo que queda distinto en la RAM, sin ciclos: el CCR apilado bajo la pila (0x10F2F7), los temporizadores y la copia de
las entradas del BIOS (0x10FD95-0x10FDDB, 0x10FEDC-0x10FEF3), que dependen de en qué momento del cuadro llega cada
lectura, y un solo paso en que la IRQ2 se activa a mitad de un paso largo (0x102EAA, 0x10D61A-0x10D621).

## Velocidad

Medido en ares (no en consola), sin sonido, dos partidas completas desde el encendido (8420 y 5530 VBlanks). Lógica más vídeo de cada
paso, en ms; un cuadro son 16,9:

| Escena (pasos) | Antes: media / p95 / peor | Ahora | Pasos tarde, antes y ahora |
|---|---|---|---|
| Título y cómo se juega (1342-1527) | 38,5 / - / - | 10,3 / 11,8 / 12,1 | 179 de 179; 0 de 180 |
| Salida del hoyo 2 (6993-7313) | 35,8 / 37,2 / 38,9 | 10,0 / 10,8 / 11,5 | 311 de 311; 0 de 310 |
| Putt, apuntar (4311-4500) | 22,5 / 39,9 / 41,4 | 10,1 / 10,8 / 11,2 | 186 de 186; 0 de 183 |
| Putt, el golpe (4500-4590) | 39,6 / 40,1 / 40,5 | 10,3 / 10,7 / 11,0 | 87 de 87; 0 de 87 |
| Vista desde la bola, hoyo 1 | 15,4 / 16,2 / 16,6 | 10,0 / 10,2 / 11,3 | 0; 0 de 280 |

De dónde salió:

* **Una sola construcción** (nhw.c `LIVE_BANDS_LOG` 0): las escrituras de IRQ2 van todas al registro; antes el vídeo se
  rehacía por bandas a cada escritura.
* **Tramos en vez de líneas** (lspc.c `rst_scan`, `rst_chain`): si el registro solo mueve la X o la Y de cadenas de
  sprites, cada sprite se manda al RSP por tramos de líneas con el mismo estado. Lo demás sigue por el camino general.
* **Sprites a tamaño completo con más de 0x20 filas** (lspc.c `draw_rows`): con zoom vertical 0xFF la repetición es de
  0x200 líneas, así que son las mismas que con 0x20 filas, y van al RSP.
* **Orden de `.text` propio** (`tools/turf_layout.sh`, `build/native/turfmast_p1_layout.ld`, fuera de git): la lógica del
  título pasa de 10,6 a 6,3 ms. Sin ese fichero el cartucho se hace igual y `make` avisa.

## Los pasos largos

MAME 0.264: un VBlank por paso en casi todo el juego. Tardan más los fundidos de la selección (de 2 a 3 VBlanks por paso),
las cargas (de 5 a 15) y algunos pasos sueltos con muchos sprites (2). En esos pasos la recreativa atiende la IRQ1 por medio:
sube 0x102E55, del que sale el azar, y lee los mandos. El cartucho hace lo mismo:

* Las funciones de `tools/turfmast_long.txt` (1441 de 2928) restan sus ciclos de lo que falta hasta el VBlank siguiente (`g_cyc`,
  el registro s5). Las demás no llevan ningún código de tiempo.
* Cada 160 ciclos como mucho hay un punto de control. En el cartucho es una instrucción, `tlti $s5,n`, que solo salta si el
  plazo ha vencido (native_rt.h `NAT_LCK`; la excepción la recoge kof_crash.c y sigue en `nat_long_tramp`). Son 4432. La función
  sigue después con sus registros de C, porque el manejador devuelve los que toca.
* Al vencer, `nat_p1_long` acaba el cuadro, espera al VI con el sonido alimentado (`play_vblank`, `p3_sound_update`) y entra en la IRQ1.
* La IRQ2 que cae dentro de un paso largo se atiende a su hora y sus ciclos se descuentan (p1hw.c `p1_long_irq2`).

La lista sale de un programa del anfitrión en el que cuentan todas las funciones: `tools/turf_long.sh VBLANKS ENTRADAS:DSW...`.
La de ahora es la unión de las funciones que corren en algún paso de más de un cuadro en: las dos capturas, los guiones de
`build/cap/turf_inputs`, `round_18` entera (100500 VBlanks) y 88 partidas al azar de 60000. Una función fuera de ella que corra
en un paso largo no cuenta, y ese paso saldría corto. Si cambia el código 68000 traducido, hay que rehacerla.

### Comprobado contra MAME

`tools/turf_vb.py`, VBlank a VBlank (no paso a paso), con el código del cartucho en el anfitrión y las respuestas de sonido de la
captura. "Dentro": VBlanks que llegan en mitad de un paso.

| Partida | VBlanks | Dentro, allí y aquí |
|---|---|---|
| `chain_hole1` / `chain_boot` (memoria en todos) | 4742 / 2242 | 271 y 271 / 66 y 66 |
| `basic_1credit` | 19244 | 664 y 664 |
| `course_australia` / `germany` / `japan` / `usa` | 11244 cada una | 247, 251, 241, 246, iguales |
| `d_button_match` / `match_2p` / `match_join` | 11244 / 13244 / 17244 | 429, 263, 534, iguales |
| `putt_holein` / `stroke_2p` / `water_japan` | 9244 / 11244 / 13244 | 390, 315, 256, iguales |
| `round_18`, el principio | 23244 | 967 y 967 |
| al azar 16 | 59444 | 2146 y 2146 |

0x102E55 es igual en todos los VBlanks, y cada uno llega en el mismo sitio, en la espera o dentro del paso. La VRAM y la paleta
son iguales salvo en 0 a 3 VBlanks por partida, siempre dentro de un paso, en 1 a 3 palabras: la escritura que estaba a medias. En las
dos capturas se miran en todos los VBlanks; en las demás, en unos 250 a 800 repartidos.

La partida al azar 16 es la que llegaba al `TRAP #15` de 0x80B72. Con la cadencia de la recreativa no llega, ni aquí ni en MAME, ni
llega ninguna de las 88 en 60000 VBlanks: era el azar desviado por la cadencia.

En el cartucho (ares, con sonido): la RAM, la VRAM y la paleta iguales a las del anfitrión en los 232 puntos mirados (`P1_HASH`, cada 50
VBlanks) de dos partidas. En la de `chain_hole1`, los VBlanks 1024 a 8192 duran 7178 VI (7168 sería exacto), y el búfer de audio no baja de 58 ms.

**Sin comprobar contra MAME:** el resto de `round_18` (del VBlank 23244 en adelante, solo en el anfitrión), los finales, y lo que no
jueguen esas partidas. En consola, nada.

### Las respuestas de sonido

Las da `snd_proto.c` con las marcas de cada canción (`tools/turf_replies.py`). La orden y la lectura (0x803F6, una vez por paso)
llevan su hora dentro del cuadro (p1hw.c `snd_now`, native68k.py `STAMP`), que sale de la misma cuenta de ciclos y cae de 10 a 45 ciclos antes que en la
captura en casi todas. Con las dos en el VBlank, la segunda marca de la canción 30 llegaba un cuadro antes (VBlank 1105 de la demostración).
Con las respuestas propias (`--own-replies`) `chain_hole1` es igual en todos sus VBlanks, y `chain_boot` hasta el 1687.

Ahí queda un cuadro: la octava marca de la canción 30 llega en MAME al menos 1,6 ms después que en la tabla, porque suena a la vez el efecto 1023
y el driver pierde ticks (`docs/TURF_SONIDO.md`, §4). La tabla es de la canción sola; quitarlo pide la carga del Z80. No se ajusta a ojo.

### Coste en el juego normal

ares, sin sonido, media de lógica más vídeo por paso, en ms (ventanas de 120 VBlanks):

| | Título | Apuntar, hoyo 1 | Salida, hoyo 2 | Putt |
|---|---|---|---|---|
| Sin contar, orden de `.text` anterior | 11,07 | 10,25 | 10,20 | 10,32 |
| Contando, ese mismo orden | 11,18 | 10,36 | 10,34 | 10,40 |
| Contando, orden rehecho (lo que se entrega) | 11,07 | 10,22 | 10,19 | 10,33 |

Contar cuesta de 0,08 a 0,14 ms por paso y 70 KB de código; el orden rehecho lo compensa, y deja la caché de sprites en 747 KB (antes 534).
El orden depende del código: al cambiar la lista hay que volver a pasar `tools/turf_layout.sh`.
Esos 747 KB eran de entonces. En el cartucho jugable de hoy la caché es de 496 KB, 422 ranuras.

**Contar en todas las funciones, como Pulstar: medido y no adoptado.** `all` en `tools/turfmast_long.txt` hace que cuenten las 2928: 8408 puntos de
control en vez de 4432 y 65 KB más de código. Con su propio orden de `.text` (el de ahora, reajustado, deja 279 KB de huecos y la caché no cabe):

| | Título | Apuntar, hoyo 1 | Salida, hoyo 2 | Putt | Caché del jugable |
|---|---|---|---|---|---|
| La lista (lo que se entrega) | 11,07 | 10,24 | 10,23 | 10,30 | 422 ranuras |
| Todas | 11,10 | 10,23 | 10,19 | 10,29 | 359 ranuras |

* El tiempo no cambia. La partida de `chain_hole1` en el jugable (4826 pasos emparejados) sale 0,10 ms por paso más corta, con otro orden de `.text`; los 107 hash
  de vídeo y RAM son iguales.
* Contra MAME, `chain_hole1` y `chain_boot` dan lo mismo con las dos.
* La caché pierde un 15 %. En la partida solo se nota en el primer cuadro del encendido (75 fallos en vez de 5, en el jugable), pero es el margen de las
  escenas que no se han medido. Sin una partida que mejore, no se cambia.

**Un defecto de regla, sin arreglar aquí.** Un bloque descuenta sus ciclos al empezar, y `nat_p1_long` toma la cuenta sin devolverle los que vienen
después de su instrucción (`q` de `NAT_LCK`): la interrupción se cuenta hasta un bloque tarde. En Pulstar era visible y está arreglado (pulstar64,
`a387ab9`). Aquí, probado en el anfitrión, los VBlanks de dentro de un paso siguen siendo 271 y 66; en `chain_hole1` los que caen a 16 bytes o menos
del sitio de MAME pasan de 199 a 196. No se ha adoptado: sin los puntos exactos de Pulstar no mejora nada medido.
También como allí, el arranque del juego no cuenta tiempo y los contadores de la BIOS (0x10FE8B, 0x10FEE4) van 4 VBlanks por detrás toda la partida. 4 es par:
no cambia el turno de la BIOS.

### Lo que se podría llevar a Pulstar y KOF98

Sus repositorios son otros y no se ha tocado ni ejecutado nada en ellos.

* La pasada única con IRQ2 (`rst_scan`, `rst_chain`) solo sirve cuando la IRQ2 mueve sprites. Pulstar la usa para copiar paletas
  (`docs/ARQ_NATIVA.md`) y KOF98 no la usa (`docs/PORTING_NEW_GAME.md`), así que no les aporta.
* Los sprites a tamaño completo de más de 0x20 filas: Pulstar tiene la misma condición de 1 a 0x20 filas (`docs/RENDER_PULSTAR.md`). Ganarían las
  escenas que los tengan; sin contarlos en sus capturas no se sabe cuáles.
* El orden de `.text` por trazas: los dos ya tienen el suyo.
* La cuenta con `tlti` vale para cualquier paso de más de un VBlank de los dos.

## Pendiente

* Lo que falta por comprobar de los pasos largos (arriba, "Sin comprobar contra MAME").
* Las marcas de una canción con efectos a la vez: hasta un cuadro antes que en la recreativa ("Las respuestas de sonido").
