# Renderer a medida de Pulstar (carril A)

Objetivo: menos trabajo de CPU por imagen con los mismos píxeles que MAME 0.264
(`chain_boot_vid` 283/283, `chain_play_s1` 24 385/24 385 CRC de imagen). Lo que
el renderer a medida no cubra cae a la ruta exacta actual (`lspc_build_path`,
bandas de la VRAM viva, `band_colour`).

## 1. Qué se toma de Metal Slug X64 y qué no

MSX64 (`docs/ESQUEMA_PORT_N64.md`, `src/scene_strips.c`, `src/scene_renderer.c`):

- Escenario empaquetado fuera de línea en páginas CI4 de 64x64 y tiras
  verticales (`scene_strip_build`: celdas de la misma columna cuyas texturas se
  siguen en una página alta se dibujan como un rectángulo).
- Una cola de *draw items* (página, subrectángulo, paleta, posición, flip) que
  la CPU arma a partir del estado del juego, sin recorrer líneas.
- Color RGBA5551 en la TLUT y en el framebuffer. El documento lo dice: «igualdad
  RGB8 no reclamada».

En Pulstar, el criterio es el CRC de RGB de 8 bits por canal de MAME. Por eso:

| Idea de MSX64 | En Pulstar |
|---|---|
| Color en la TLUT (RGBA5551) | **No sirve**: no da el RGB8 de MAME. Se queda la ruta de pens + tabla en la RSP (`rsp_colour.S`), que ya es exacta. |
| Tiras verticales por columna (un rectángulo por tira de tiles) | **Sí**: una columna de sprite (SCB1) de tamaño completo es una tira de hasta 32 tiles. |
| Recalcular solo al cambiar | **Sí**, pero con una clave barata. En KOF98 se probó guardar los runs por sprite y reenviarlos (VIDEO.md): acertaba en el 95 % de los casos y no bajaba nada, porque leer la copia costaba lo mismo en fallos de caché de datos. La caché tiene que ahorrar memoria tocada, no solo cálculo. |
| Lista de dibujo desde el estado del juego | Desde los SCB (la lógica es la del 68000 traducida o reescrita por B): la VRAM es la interfaz común con la ruta exacta. |

## 2. Datos que mandan (banco de la fase 1, cuadros 6000-9000, modo producto)

ares-cprof (`lane-a`, d4e2aa9 más locales sin inicialización por patrón), por cuadro:

- `lspc_build_path` 2,1 ms, de los que `item_lines` es el 60 %: unos 850 runs por cuadro.
  Cada vuelta abre un run nuevo (la extensión de un run casi nunca entra) y cuesta unos
  143 ciclos: carga de SCB1 con fallo de caché de datos (`lhu` de la palabra del tile:
  dfill más dwb, el 6 % de la función), escritura del run, `open_run` y una multiplicación.
- `rdp_lspc_run` 0,83 ms (un registro por run para `rsp_rects`).
- `KOF_RECTS_JOBS=1` (`item_lines` en la RSP, ya escrito para KOF98): vídeo en CPU de
  5505 a 4785 µs de mediana, pero el cuadro empeora (p50 de 24 237 a 24 543 µs, p90 de
  36 272 a 37 437 µs) porque la CPU espera a la RSP. Descartado como está.

## 3. Diseño

### 3.1 Sprites simples por columnas («tiras»)

Un sprite n es *simple* en una imagen si:

- tiene zoom vertical 0xFF y horizontal 0xF (tamaño completo; en ese caso `zrun_make`
  ya comprueba que la fila de 000-lo es la identidad);
- tiene 1 a 0x20 filas, no es el sprite 0, no está encadenado a uno que no sea simple
  (las cadenas de SCB3 bit 6 se tratan como un bloque);
- ninguna escritura de la imagen (registro de la VRAM viva) toca sus SCB1-4;
- en ninguna de sus líneas visibles hay más de 96 entradas de lista (el límite de línea de
  `parse_list`: con más, MAME descarta sprites y entra la ruta exacta).

Para un sprite simple, la salida de `item_lines` está determinada de antemano. Cada tile
visible es un run de las líneas que cubre (16, o menos en los bordes), con su fila de inicio
y paso 1 (o -1 con vflip). Se pueden emitir directamente desde SCB1, sin la vuelta por
línea, escribiendo los mismos runs. La caché de tiras guarda, por sprite, la secuencia de
pares (código, atributo) de SCB1 que se leyó la última vez y los códigos resueltos (con la
autoanimación aplicada). Si las 64 palabras son las mismas y la autoanimación no cambió,
se reutilizan los registros ya calculados para `rdp_lspc_run`, desplazados en x e y.
Es un registro por run, más barato que reconstruirlo.

La comprobación de igualdad (`memcmp` de 128 bytes) es justo lo que en KOF98 no ganó. Por
eso la clave es otra: la marca de cambio de SCB1 por sprite, que la VRAM viva ya conoce en
cada escritura (`nhw_vram_data_w`: una máscara de 512 bits de «SCB1 de n escrito desde la
última imagen»). Un sprite sin marca no se lee: sus registros salen de la caché.

### 3.2 Tiras altas en la RDP

Igual que `scene_strips`: si los tiles consecutivos de una columna tienen la misma paleta
y el mismo flip, y sus bloques están contiguos en la caché de sprites, se dibujan como un
solo rectángulo de 16 x 16k. Requiere que `spr_cache` coloque los tiles de una tira juntos,
por ejemplo con un bloque por tira, y medir en la RSP y la RDP que no traslada el coste.
Va después de 3.1.

### 3.3 Color

- Bandas con más de 53 paletas: pase de color en la RSP en varias pasadas de tabla
  (`ColourCmd_Range`, colour.c `colour_rows`). Está en `lane-a`; se comprueba contra la ruta
  de la CPU con `KOF_COLOUR_VERIFY=1` en la partida de carga máxima (fase 4).
- El resto ya está en la RSP.

### 3.4 Lo que sigue en la ruta exacta

Sprites con zoom, cadenas mixtas, el sprite 0, las líneas por encima del límite de 96, las
escrituras de SCB a mitad de imagen (bandas) y la capa fix (`fix_emit_rows`, que ya tiene
su caché por filas).

## 4. Comprobación

1. Una build de comprobación (`KOF_STRIP_CHECK`) construye cada imagen por las dos rutas y
   compara los runs uno a uno (mismo orden, mismos campos) en `chain_play_s1` y
   `chain_boot_vid`. Así una diferencia se ve en el run y en el cuadro exactos, no solo en el CRC.
2. Después, `boot_vid` 283/283 y `play_s1` con los 24 385 CRC de imagen.
3. Banco de la fase 1 en modo producto (por cuadro, `KOF_SLOW_US=16670`: p50, p90 y peor
   cuadro) y la ventana 82690-82989 de la fase 4 para los hitos.

## 5. Orden de trabajo

1. Estadística: qué fracción de los runs de la fase 1 y de la fase 4 sale de sprites simples.
   Si es pequeña, la tira no compensa y se replantea.
2. 3.1 sin caché: runs emitidos directamente para los sprites simples.
3. 3.1 con caché marcada por escritura de SCB1.
4. 3.2.

## 6. Resultados

1. Estadística (`KOF_LIVE_STAT=1`, `KOF SIMPLE` cada 600 cuadros, fase 1 hasta el cuadro 9000):
   en juego, del 99 al 100 % de los sprites del camino de sprites son simples (unos 100 sprites
   y 800-900 runs por cuadro). Solo la intro (cuadros 0-600) usa otros.
2. Caché de tiras (`lspc.c` `item_lines`, probada y descartada): la clave eran las entradas que
   `item_lines` lee (campos del ítem menos x, líneas, máscara de C-ROM, palabras de SCB1 de los
   tiles leídos y, si alguno la usa, el contador de autoanimación). Es exacta sin marcas de
   escritura (`boot_vid` 283/283). Tenía 160 entradas de reloj (~50 KB) y acertaba del 75 al 80 %
   (`KOF STRIPC`). Aun así, la mediana de `build` sube de 4882 a 5172 µs: las entradas no caben
   en la caché de datos de 8 KB, y copiar un run cuesta casi lo mismo que hacerlo en el camino
   de identidad de `item_lines`, que ya da un run por tile. Los runs se escriben igual, así que
   no hay nada que ahorrar por aquí. Lo que queda es no hacer runs de los sprites simples: que la
   RSP o la RDP dibujen la tira desde SCB1 (3.2).
3. Sin la disposición de código (`GAME_LAYOUT`), el banco cambia hasta ±0,6 ms de p50 con la
   colocación del código y los datos (main 24 443, main + nhw.h 25 006, main + caché 24 788, las
   dos 23 839 µs). Para comparar componentes, usar las medianas de `video`/`build` o cprof, no el p50.
4. Presupuesto de la RSP (banco de la fase 1, `KOF_RSP_MEASURE=1 KOF_SND_RSP_MEASURE=1`):
   el sonido ocupa 3,7 ms de FM y 2,9 ms de mezcla por cuadro, más unos 37 µs por carga del
   overlay. La imagen (registros, RDP y color, medida de envío a fin) ocupa unos 3,3 ms. Quedan
   unos 6 ms libres de 16,7. El 3.2 cabe.
5. 3.2 con lo que ya había: `KOF_RECTS_JOBS` (`rsp_rects.S`; en la CPU solo quedan la fijación
   de bloques y la renumeración de paletas, `rdp_lspc_job`). Antes perdía porque `rdp_lspc_begin`
   esperaba a la RSP de la imagen anterior: 403 µs por cuadro con trabajos, 22 sin ellos
   (`KOF_WAITSTAT`). Ahora usa dos medios búferes de registros, cada uno con su syncpoint, y la
   caché de sprites guarda los bloques de dos construcciones (`spr_cache_keep`). La espera baja
   a 8 µs. Banco: p50 de 26 667 a 22 692 µs, p90 de 39 562 a 35 729 µs y peor cuadro de 68 467
   a 58 399 µs; mediana de `build` de 5016 a 4199 µs. Es el modo por defecto de Pulstar
   (`make KOF_RECTS_JOBS=0` para volver a los runs en la CPU).
6. Estado guardado de la ventana 82690-82989 (herramienta de desarrollo; ares de B con
   `tools/ares/state-save-load.patch`, en `/home/user/pul-b/build/ares-rsp/emu`). Un estado vale
   solo para la ROM que lo guardó, porque incluye la RDRAM con su código. Sirve para perfilar o
   repetir medidas de una ROM, no para comparar versiones.
   - Crearlo (una vez por ROM, ~1,3 h): `KOF_EMULATOR=... ARES_STATE_SAVE=build/states/mlW
     ARES_STATE_SAVE_RUNS=90000,93000,... tools/test_pulstar_ares.py replay --rom R --until 84000`
     con la ROM de carga máxima (`KOF_REPLAY=build/cap/maxload/inputs.txt KOF_DSW=bf`). Para
     bf493a4, `mlW.108000` empieza en el cuadro 80633.
   - Medir: `ARES_STATE_LOAD=build/states/mlW.108000`, el mismo `replay` hasta el 83000
     (~25 min con la máquina cargada). Las líneas KOF SLOW de 80700 a 82523 son idénticas a las
     de la partida sin cortar.
   - La ventana con bf493a4: 166 de 300 cuadros pasan de 16,67 ms; de esos, p50 17 325, p90
     19 636 y máximo 21 984 µs (cuadro 82920). El cuadro de la Neo Geo dura 16 896 µs, así que
     varios de esos cuadros ya van a tiempo. La espera (mediana 4,5 ms en los lentos) es la del
     búfer de pantalla con dos búferes, cuando el cuadro dura casi una VI.
7. Perfil por funciones del banco (cprof, cuadros 6000-7020, 9047fd7): en la CPU, la imagen se
   lleva unos 3,3 ms por cuadro (`item_job` 1,1, `lspc_build_path` 1,0, `rdp_lspc_job` 0,7,
   `nhw_live_vram` 0,6, `band_colour_x` 0,4, `fix_emit_rows`, `chain_items`, `live_meets`,
   `spr_cache_pin` y `parse_scb3` de 0,1 a 0,4). `nh_vrun` (las copias del juego a la VRAM,
   2,4 ms) y el 68000 son del carril B. `spr_cache_prefetch`, `display_try_get` y
   `__rsp_check_assert` gastan tiempo de espera, no del cuadro.
   - `band_colour_x` copiaba la paleta entera (16 KB) en la primera pasada de cada imagen. Ahora
     se copia de 16 en 16 palabras en la primera escritura de cada paleta (`band_own`), y las
     demás se leen de `snap_pal`, que nada cambia entre las pasadas de una imagen. Pasa de
     319 a 23 ms en la ventana (unos 0,3 ms por cuadro).
   - `job` (el trabajo de `item_job`) estaba justo antes de `zrun`, en las líneas de caché de
     `zrun[0xff]`, la fila de la mayoría de los sprites. Ahora `job` va en el hueco 045 (0xa00)
     y `zrun` en su sección 001, alineada a 8 KB (`zrun[0xff]` en 0x1e00). `item_job` baja de
     1077 a 900 ms en la ventana.
   - El enlace de Pulstar no ordenaba las secciones por nombre, así que la colocación de
     `LSPC_DATA_AT` no se cumplía. `make GAME_SORT=1` la aplica (`item_job` baja a 0,9 ms por
     cuadro), pero también mueve `.text` y empeora los fallos de caché de instrucciones del 68000
     (`nf_00C560`, `nat_r32_bus_c`). Queda apagado hasta que la disposición de código de B se
     haga con él.
8. Líneas con 96 sprites o más en `sprite_items`: antes caían en el bucle por tramos (unos 8,7 ms
   en los cuadros 7330-7370 del banco). Ahora se tratan como MAME. `parse_sprites` deja en la
   lista los 96 primeros sprites de la línea, y los que siguen son el final de la lista, así que
   ninguno de los que quedan pierde a su predecesor de cadena. `draw_sprites` no añade la entrada
   final del sprite 0 si la lista está llena. Cada entrada pierde las líneas donde va después del
   96.º (`keep_a`, en el hueco `pad01` para no mover los demás datos), y sus ítems se parten en
   tramos (`new_item_e`; `ait` guarda el intervalo de sus ítems). En el banco, el cuadro 7348
   baja de 11 779 a 4 619 µs de `build` y el 7360 de 12 321 a 4 791.
   - El cambio de tamaño del código movió `.text`: sin disposición, la mediana de `build` subió
     de 3744 a 5053 µs por conflictos de caché de instrucciones entre `lspc_build_path`,
     `rdp_lspc_job` e `item_job` (cprof: `ifill` de 9 a 63 y de 2 a 54 millones). Con un orden
     mínimo que junta el código caliente de la imagen (`GAME_LAYOUT=` con un fichero que lista
     `*(.boot) *(.text) *rdp_lspc.o(.text.0hot) *lspc.o(.text.0hot) *spr_cache.o(.text.0hot)`
     dentro de `.text : { }`), la mediana de `build` vuelve a 3793 µs. Pero el p50 sube a
     25 536 µs porque se mueve el código del 68000. El p50 del banco depende sobre todo de dónde
     cae el código del 68000; hace falta la disposición de B, con estos tres `.text.0hot` juntos.
