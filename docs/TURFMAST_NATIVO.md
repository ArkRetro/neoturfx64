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
    tools/turf_inputs.py   # las entradas de la captura en pasos; --pads: como registro para KOF_REPLAY

Lo que queda distinto en la RAM, sin ciclos: el CCR apilado bajo la pila (0x10F2F7), los temporizadores y la copia de
las entradas del BIOS (0x10FD95-0x10FDDB, 0x10FEDC-0x10FEF3), que dependen de en qué momento del cuadro llega cada
lectura, y un solo paso en que la IRQ2 se activa a mitad de un paso largo (0x102EAA, 0x10D61A-0x10D621).

## Pendiente

* 0x80B36 da nodos de una lista de 20 por cuadro para ordenar los árboles; el 21 cae en `TRAP #15` (0x80B72), que en la
  ROM es un bucle sin salida (0xE416). Una de 88 partidas al azar llega ahí; en el cartucho es la pantalla de error.
  Falta comprobar en MAME que la máquina se cuelga en el mismo sitio.
* El sonido: `src/audio/snd_none.c` ocupa su sitio (`KOF_NO_SOUND` en el Makefile).
