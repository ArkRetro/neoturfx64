# turfmast: la lógica nativa sin tiempo y su cartucho

El 68000 de `turfmast` como C nativo, sin ciclos y sin intérprete detrás (`docs/P1_SIN_MAQUINA.md` tiene el método).
Un paso del juego por VBlank del N64. Mudo por ahora: las órdenes a 0x320000 se anotan ("KOF SNDCMD vblank orden").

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

### La cadencia de la recreativa

MAME 0.264 con las mismas entradas por paso: un VBlank por paso en todas las escenas de la tabla. Tarda más en los
fundidos de la selección (tres tandas de 11 a 14 pasos de 3 VBlanks, y una de 2) y en las cargas (de 5 a 15 VBlanks). En `chain_hole1`, el paso k + 1 del cartucho es el k de la recreativa: todos los pasos
de más de un cuadro del cartucho son de esos.

El cartucho hace esos pasos **más deprisa** que la recreativa (un fundido, unos 21 ms por paso en lugar de 50,7; una
carga de 15 VBlanks, 138 ms en lugar de 253). La lógica no cuenta ciclos y no sabe cuántos VBlanks dura un paso largo.
Tampoco avanza en ellos el contador de VBlanks 0x102E55, del que sale el azar.

## Pendiente

* La duración de los pasos largos (arriba). Vía exacta: sumar los ciclos de cada bloque como ya se hace en los
  manejadores de IRQ2 (`TIMED`, `p1_hcyc`) y entregar al final los VBlanks que han pasado, con su IRQ1. Sin hacer.
* 0x80B36 da nodos de una lista de 20 por cuadro para ordenar los árboles; el 21 cae en `TRAP #15` (0x80B72), que en la
  ROM es un bucle sin salida (0xE416). Una de 88 partidas al azar llega ahí; en el cartucho es la pantalla de error. En
  MAME, 60000 pasos de esa partida con las mismas entradas no llegaron a 0xE416, pero no lo descarta: el azar depende de
  0x102E55, que en la recreativa avanza en los pasos largos, y las dos partidas se separan.
* El sonido: `src/audio/snd_none.c` ocupa su sitio (`KOF_NO_SOUND` en el Makefile).
