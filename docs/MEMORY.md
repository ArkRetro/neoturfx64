# Presupuesto de RDRAM (8 MiB, Expansion Pak)

Cifras medidas con `mips64-elf-size` / `mips64-elf-nm` en los ELF de cada
carril (6-12-2026) y, para el montón, con los tamaños que piden las fuentes.
Lo que no se ha medido queda marcado como pendiente. 8 MiB = 8 388 608 bytes.

## Lo que hay hoy

ELF integrado del carril B (`kof98.elf`, CPU + vídeo + reproductor de
audio, sin Z80): `__bss_end` = 0x8036afd0, es decir **3 583 952 bytes
estáticos** (3,42 MiB). De ellos, 1 299 272 son código y datos de solo
lectura y 2 368 292 son bss.

| Parte | Bytes | Dónde | Nota |
|---|---|---|---|
| **68000: código residente** | 1 228 120 | ELF (`.text` 690 768 + `.rodata` 537 352) | `kof98-cpu-bench.elf` en ed3cb2a |
| · tablas de la IRQ (`irqt_path`, `irqt_checks`, `irqt_access`, `irqt_decode`, `irqt_first`) | 402 000 | `.rodata` | muestreo de la IRQ por instrucción (CPU.md 5) |
| · `recomp_insn_pc` + `recomp_insn_len` | 163 795 | `.rodata` | longitud e inicio de cada instrucción |
| **68000: bss** | 983 744 | ELF | |
| · ventanas de superposición | 458 752 | bss | 16 × 28 KB |
| · `NEO` (RAM, RAM de respaldo, VRAM, paletas, fotos de VRAM y paletas, registro de escrituras) | 304 976 | bss | |
| · `handler_of` | 131 072 | bss | |
| · `acc_cache` + cachés de búsqueda de entrada | 77 824 | bss | |
| **68000: montón** | | | |
| · P ROM fija | 1 048 576 | `load_part("p.bin")` | |
| · caché de páginas del banco | 262 144 | `kof_main.c`: 64 × 4 KB | 1 MB en `cpu_main.c` (256 páginas); cualquier número es exacto |
| · BIOS | 131 072 | | |
| · cabecera de `ovl.bin` | ≤ 12 304 | | |
| **Vídeo: código** | 191 568 | `kof98-video.elf` | incluye libdragon |
| **Vídeo: bss** | 1 335 552 | | `runs` 320 K, `items` 192 K, `zrun` 128 K, `fixruns` 105 K, `vram` 68 K, `writes` 64 K, `palwrites` 64 K |
| framebuffers | 921 600 | `display_init` 320×240, 32 bpp, ×3 | |
| superficies de plumas | 307 200 | 2 × 320×240×2 | |
| tablas de color (`colour.c`) | ≥ 32 768 | | |
| **caché de sprites** | 3 182 592 | 3072 × (1 KiB + 12) | `kof_main.c` toma lo que queda, hasta 3072 huecos |
| reserva del montón | 585 216 | `HEAP_RESERVE` 192 K + 6 × 64 K | newlib, flujos de audio |
| **Audio: Z80 recompilado** | 416 245 | `z80_cost.o` (lane-c): `z80_exec` 291 KB, `z80_code` 32 KB, `z80_kind` 20 KB | antes 1 159 856; ver «Audio» abajo |
| **Audio: bss del Z80** | 11 921 | | caché de m1 8 KB + RAM 2 KB; antes 530 208 |
| audio: YM2610 (C + 2 microcódigos RSP) | 39 498 | `ym2610.o` 24 590 + `rsp_fmv` 7 312 + `rsp_fmeng` 7 584 | sin libdragon |
| audio: búferes del lado YM | 46 004 | `ym_rspe_cost.o` bss | registros 18 KB, caché V-ROM 16 KB, salida 5 KB |
| búferes de `audio_init` (24 kHz, 4) | pendiente | | pequeños |
| pila y estructuras de libdragon | pendiente | | |

## ¿Cabe?

No.

1. **CPU + vídeo (lo que ya está integrado).**
   * Estático: 3 583 952 bytes.
   * Montón fijo: 1 048 576 + 262 144 + 131 072 + 921 600 + 307 200 +
     ~45 000 = 2 715 592 bytes.
   * Quedan 8 388 608 − 6 299 544 = 2 089 064 bytes. Restando la reserva
     de 585 216, quedan unos 1 503 848 para la caché de sprites: unos
     1450 huecos de 1 KiB, en vez de 3072.
   * Es una cuenta sobre las fuentes. La cifra real es la línea
     `KOF LIVE memory=… cache_slots=` de `kof_main.c` en ares (pendiente).
2. **Con el Z80 y el YM2610.** Añaden unos 1 160 000 (código del Z80) +
   530 000 (bss) + 188 000 (YM) = 1,88 MB. Con la caché de sprites a 0
   seguiría faltando unos 0,38 MB.
3. **Lo que se pidió** (ELF residente, bss, ventanas, P ROM fija + caché
   de bancos de 1 MB, caché de sprites de 3 MiB, audio, 3 framebuffers):
   suma 12 264 184 bytes, 3,9 MB por encima de los 8 MiB (sin la
   reserva del montón, la pila ni libdragon).

## Qué recortar

Cada recorte mantiene la exactitud y se prueba con `check_chain` y los
bancos.

| Recorte | Ahorro | Carril | Estado |
|---|---|---|---|
| P ROM fija paginada por la misma caché del banco: el código está recompilado, así que la ROM solo se lee como datos | hasta 1 MB, menos las páginas | A | hecho en `cpu_main.c` y en `neo_hw.c` (`rom_at`): todo paginado con 128 páginas (512 KB), combate estable 12 lecturas de página en 1088 IRQ (máx. 2) frente a 5990 con 1 MB fijo + 32; falta en `kof_main.c` (carril B): `rom_resident = 0`, `PAGE_SLOTS 128` y no cargar `p.bin` (CPU.md 7) |
| Z80: camino exacto por tipo de instrucción en vez de una etiqueta por instrucción | 720 KB de código | C | **hecho** (PASS; 0,1121 → 0,1037 s/s) |
| Z80: tablas `SZHVC_add` / `SZHVC_sub` (256 K) calculadas al vuelo | 256 KB | C | **hecho** (PASS; 2 × 131 072 entradas iguales) |
| Z80: m1 (256 KB) leído del cartucho con una caché de 8 KB | 248 KB | C | **hecho** (PASS; 5 fallos en 2 s; +0,016 s/s) |
| Framebuffers a 16 bpp (o 2 en vez de 3) | 460 KB (o 307 KB) | B | decisión del carril B |
| Ventanas de superposición: 8 × 32 KB en vez de 16 | 256 KB | A | medido (CPU.md 7): con la división actual, el combate estable pasa de 3 a 189 cargas (máx. 14 por fotograma) y chain_live de 326 a 1611; no sirve sin reagrupar |
| Tablas de la IRQ y de instrucciones (566 KB): se leen solo al sondear o al despachar; se pueden comprimir (rangos) o pasar al cartucho con una caché | 300-400 KB | A | pendiente |
| `handler_of` (128 KB): tabla por PC; con búsqueda binaria en `chunks` | 128 KB | A | pendiente (ligado a la búsqueda de entrada de trozo, CPU.md 7) |
| Fotos de VRAM y paletas en `NEO` (84 KB), si el vídeo usa su propia copia | 84 KB | A/B | pendiente |
| Caché de sprites: la partida capturada usa 1,7 MiB de bloques distintos (VIDEO.md) | lo que quede | B | `kof_main.c` ya se ajusta al montón |

Con P ROM paginada, Z80 en superposiciones sin tablas y framebuffers a
16 bpp se recuperan unos 2,5 MB. Con eso, CPU + vídeo + audio dejarían
alrededor de 1 MB para la caché de sprites. Para volver a 3 MiB hacen falta
también los recortes de las tablas y las ventanas.

## Audio (carril C, medido 6-12-2026)

Tamaños de `mips64-elf-size` sobre los objetos de lane-c, sin libdragon.
Todo con el Z80 en PASS: ventanas de traza tr1/tr2 (1 331 914
instrucciones), reproducción, bucle Z80 + YM y `kof-z80-test` en ares.

| Parte | Bytes | Antes | Coste |
|---|---|---|---|
| Z80: código (`z80_exec` 291 KB, ROM fija constante 32 KB, `z80_kind` 20 KB, resto de la prueba) | 416 245 | 1 159 856 | 0,1193 s/s (0,1037 sin la caché de m1) |
| Z80: bss (caché de m1 32 × 256 B, RAM 2 KB) | 11 921 | 530 208 | — |
| YM2610 en C (`ym2610.o`) | 24 590 | 24 590 | |
| microcódigos RSP (`rsp_fmv`, `rsp_fmeng`) | 14 896 | 14 896 | FM máx. 0,582 (canción 32), 0,605 (mezcla) |
| búferes: registros del motor (256 × 72) | 18 432 | | |
| búferes: caché de la V-ROM (64 × 256 B) | 16 384 | | |
| búferes: salida, eventos, tablas, estado | 11 188 | | |
| **Total** | **≈ 513 000** | ≈ 1 880 000 | |

Objetivo ≤ 0,6 MB: se cumple, con los búferes de `audio_init` y el
reproductor integrado por medir.

**Caché de la V-ROM.** Simulación exacta en el host de la secuencia de
lecturas ADPCM-A/B del modelo, con la misma caché (4 vías, LRU, líneas de
256 bytes):

| líneas (bytes) | canción 32, fallos máx. por segundo | mezcla 203 s, máx. por segundo |
|---|---|---|
| 8 (2 KB) | 10 135 | 17 210 |
| 16 (4 KB) | 177 | 1 424 |
| 24 (6 KB) | 471 | 486 |
| 32 (8 KB) | 164 | 212 |
| 48 (12 KB) | 158 | 203 |
| 64 (16 KB) | 157 | 193 |

La que mantiene los fallos medidos es la de 64 líneas. 32 líneas
ahorrarían 8 KB con un 10 % más de fallos en el peor segundo.

**Búferes de registros.** Bloques de 256 muestras: el mando del motor sin
trabajo ya cuesta 0,012 s/s por bloque de 256. Con bloques de 64
(4,6 KB) serían cuatro mandos por cada uno de ahora: unos 0,036 s/s más (estimado a partir de esa sonda, no medido), así que se quedan en 256.

**`snd_cpu` con sm1 (medido 6-12-2026).** `mips64-elf-size` de
`src/audio/snd_cpu.c` compilado como en el N64 (`-O2`, mismas opciones de
inlining que `kof-z80-test`; sin `Z80_CODE_CONST`, que no valía con sm1 recompilado):

| Objeto | texto | bss | Notas |
|---|---|---|---|
| `snd_cpu.o`, solo m1 | 1 131 658 | 54 779 | `z80_exec` 389 KB, `z80_run_ram` **610 KB**, `z80_kind` 20 KB |
| `snd_cpu.o`, m1 + sm1 (`Z80_GEN_BIOS`) | 1 573 870 | 54 779 | sm1 añade **442 212**: `z80b_exec` 389 KB, `z80b_kind` 21,5 KB |
| `snd_cpu.o`, solo m1, `Z80_OP_ATTR=inline` (sin forzar) | 448 538 | 54 787 | `z80_exec` 284 KB, `z80_run_ram` 10,6 KB |
| `snd_cpu.o`, m1 + sm1, `Z80_OP_ATTR=inline` | 767 998 | 54 787 | sm1 añade **319 460**: `z80b_exec` 267 KB, `z80b_kind` 21,5 KB |

Coste en ares (`kof-z80-test`, ventana tr1, PASS en todos):

| Variante | `z80_cost.o` texto | CPU s/s |
|---|---|---|
| `always_inline`, sin intérprete (la de la tabla de arriba) | 416 245 | 0,122 |
| `inline` + intérprete (`Z80_RAM_FETCH`) | 467 663 | 0,141 |
| todo por el intérprete (`Z80_INTERP_ALL`, `inline`) | 128 733 | 0,604 |

Se descartó un envoltorio sin inline por opcode en el intérprete: los
prefijos (`opn_fd` 461 KB, `opn_dd` 148 KB) seguían inlinados enteros
dentro de cada envoltorio y el objeto llegaba a 1 184 402.

- sm1 residente: 319 KB de código recompilado con `inline` (442 KB con
  `always_inline`) y los 32 KB de su ventana 0x0000-0x7fff, que el Z80
  lee por puntero (RDRAM).
- `z80_run_ram` es el intérprete del núcleo de MAME (`EXEC(op, rop())`):
  el bucle en RAM del cambio de ROM y, desde abdba23, las instrucciones
  de la ROM que el mapa no tiene. Con los opcodes en `always_inline`
  ocupa 610 KB. La cifra de 416 245 de arriba es `z80_cost.o`, que no lo
  lleva.
- **Decisión:** `snd_cpu` se compila con `Z80_OP_ATTR=inline`, sin
  forzar. Cuesta 0,019 s/s más que la variante forzada sin intérprete
  (0,141 frente a 0,122). A cambio, el intérprete baja de 610 KB a
  10,6 KB.
- El bss de `snd_cpu` lo ocupa casi todo el anillo de muestras
  (`SND_SAMPLE_RING` 4096 × 12 B = 48 KB). Su tamaño mínimo con el
  reproductor integrado está por medir.

**Decisión del jefe (6-12-2026): sm1 por el intérprete.**
- `snd_cpu.c` corre sm1 con `z80b_exec`, que es `execute_run` sobre
  `z80_run_ram`, sin código recompilado.
- `Z80_GEN_BIOS` queda solo para comparar.
- Medido con el mismo `kof98_z80.c` y las mismas opciones (`inline`):

  | Objeto | Tamaño (`size -A`) |
  |---|---|
  | `snd_cpu.o` solo m1 | 677 596 |
  | `snd_cpu.o` con sm1 interpretado | 678 748 |

  sm1 añade **1 152 bytes** (`z80b_exec` 1 KB) en lugar de 319 460.
  Sigue la ventana de 32 KB de sm1, leída por puntero.
- Coste: 0,60 s/s mientras corre sm1, es decir, en el arranque y tras un
  reset (medido con m1 todo interpretado).
- Bucle cerrado desde el encendido (pasos 0, 997 y 13): PASS, también
  con `Z80_CODE_CONST`. Con esa opción, `Z80_FETCH` lee `z80_code` solo
  en direcciones constantes (`__builtin_constant_p`), que son las del
  código recompilado de m1; el intérprete lee la ROM mapeada.
- Las cifras de la tabla de arriba son anteriores a regenerar
  `kof98_z80.c` con más trazas; la diferencia de esta medida es con el
  mismo generado.

**Pendiente:**
- superposiciones del Z80 (innecesarias para 0,6 MB con las cifras de
  `z80_cost.o`);
- búferes de `audio_init`.

## Vídeo e integración (carril B): el montón de `kof98.z64`, medido

Las líneas `KOF MEM` de `src/kof_main.c` dan el montón que toma cada paso del
arranque en ares. Las cifras son de la pasada `build/kof98_run8.z64`, exacta
frente a MAME: 39/39 imágenes, 5590/5590 ciclos de IRQ, 94/94 RAM y 173/173
bytes del latch.

| Paso | Antes | Ahora | Qué es |
|---|---|---|---|
| `display_init` | 614 464 | 614 464 | 2 búferes de pantalla de 320×240 a 32 bpp (ver abajo) |
| `rdpq_init` | 136 288 | 136 288 | búferes de rspq/rdpq de libdragon |
| audio (`audio_init`, `kof_audio_init`) | 45 896 | 45 896 | carril C |
| `zoomy.bin` | 131 096 | 65 560 | ROM de zoom vertical (000-lo.lo): **solo los primeros 64 KB**. `lspc` lee `zoomy[zoom_y << 8 \| línea]`, con ambos ≤ 0xff, como `neogeo_spr.cpp` |
| `fix.bin` | 262 168 | 131 080 | **solo el banco de fix en uso**; el otro se lee del cartucho al cambiar de fuente, cuando la RDP ha terminado con él |
| `rdp_lspc_init` | 524 408 | 262 256 | **un búfer de registros de rectángulos** (8192 × 32 B), no dos: el siguiente fotograma escribe cuando un punto de sincronía dice que la RSP ya leyó el anterior. Espera medida: 5-10 µs por fotograma |
| `colour_init` | 86 040 | 65 560 | **un juego de tablas de color** (`colour_table_sets = 1`): se espera al color del fotograma anterior antes de `colour_prepare`. Espera medida: 0-2 µs |
| superficie de pens | 143 368 | 143 368 | 320×224×2: la salida de la RDP que lee la pasada de color |
| P ROM fija, páginas, BIOS, cabecera de `ovl.bin` | 1 323 104 | 1 323 104 | carril A |
| registros de la captura (`ext.bin`, `irq.bin`) | 195 432 | 416 | **se leen del cartucho de 4 KB en 4 KB**: solo existen en el cartucho de validación |
| **Montón antes de la caché de sprites** | **3 463 936** | **2 789 664** | −674 272 |

En los estáticos (carril B):

| Qué | Antes | Ahora |
|---|---|---|
| copia de la VRAM en `kof_main.c` | 69 632 | 0: `lspc` aplica las escrituras sobre la foto de `neo_hw`. Después de `frame_end`, la foto de `neo_hw` vuelve a copiar cada bloque que marcó una escritura, y toda escritura que aplica `lspc` es una de ellas. Para reconstruir (caché llena) hay un registro con el valor que sustituye cada escritura: `vundo`, 16 384 |
| listas de escrituras por tramos de `lspc.c` (`pw`, `fw`, `sw`, `ow`) | 4 × 49 152 | una reserva de 49 152 repartida con un recuento previo: juntas nunca pasan de las escrituras de la imagen |
| TLUT de `kof_main.c` | 2 × 8 192 | 8 192 |
| **Estático del ELF** | **3 665 152** | **3 464 600** (−200 552) |

En total se liberan **874 824 bytes** (pasada `build/kof98_run14.z64`). La
caché de sprites pasa de 641 a **1485 bloques**. Con la misma pasada,
los fallos por fotograma son 0-2.

**Cuidado con la disposición de los datos.** La caché de datos es de 8 KB y
de correspondencia directa. Desplazar estáticos una cantidad que no sea
múltiplo de 8 KB cambia el tiempo de `lspc_build` sin cambiar el código:

- reducir `stat_v` en 18 KB: +0,4 ms por fotograma en el attract y los combates;
- `zrun` como caché de 32 o 64 zooms (exacta, 112 o 96 KB menos y casi ninguna regeneración): +0,7 a +1,9 ms.

Los dos cambios se probaron y se deshicieron. Las tablas de `lspc.c` van en
secciones fijas (`docs/VIDEO.md`), pero el resto del bss se mueve con ellas.
Un recorte de estáticos cuesta 0 solo si mueve un múltiplo de 8 KB, o si va
acompañado de una medida en ares.

### ¿Búferes de pantalla a 16 bpp?

No sin perder información. El color del Neo Geo tiene 5 bits por
componente más un bit oscuro compartido. MAME lo pasa a 8 bits por una red
de resistencias (`palette_lut.bin`, sacada de MAME), así que los niveles
no son lineales.

- Sin sombra salen 58 niveles distintos por componente.
- RGBA5551 guarda 32. Quitando los 3 bits bajos, esos 58 niveles quedan en 28, y 48 de ellos tienen bits bajos distintos de 0.
- La imagen dejaría de ser la de MAME bit a bit.

Alternativas exactas, sin hacer:

1. Búferes de 320×224 en vez de 320×240, con el VI (`neo_vi.c`) poniendo los bordes. Ahorra 2 × 20 480 bytes. Hay que tocar `V_START`/`V_VIDEO` y comprobar que el VI no escala.
2. Un solo búfer de 32 bpp con la pasada de color de la RSP sincronizada con el barrido. Ahorra 307 200 bytes, pero que no haya cortes depende de tiempos, no de datos. No es demostrable con las capturas.

### Lo que queda del carril B y no se recorta (por qué)

| Qué | Bytes | Por qué se queda |
|---|---|---|
| `runs` | 327 680 | 16384 runs. Si el camino por líneas se queda sin sitio, el fotograma falla. Máximo medido: 5417, en la prueba de VRAM de la BIOS. Sin una cota del hardware, no se baja |
| `items` + `item_order` | 229 376 | El camino de sprites cae al de líneas si su cota no cabe (exacto, pero unas 4 veces más lento). Cota máxima medida en la pasada: 13 034 de 16 384 |
| `zrun` | 131 072 | Tramos por zoom, sacados de `zoomy`. La caché de 32 o 64 zooms es exacta pero más lenta (ver arriba) |
| `fixruns` | 107 520 | 40 columnas × 224 líneas: es la cota del hardware |
| `wlog_buf` | 65 536 | 8192 escrituras por fotograma. La prueba de VRAM de la BIOS ya pierde escrituras en 5 fotogramas |
| `stat_v` | 24 576 | estadísticas de la pasada; bajarla mueve el bss (ver arriba) |

Para llegar a 1,5 MB faltan unos 0,63 MB que no son del vídeo. Lo mayor, ya
pendiente en la tabla de arriba: la P ROM fija paginada (carril A, hasta
1 MB) y la BIOS (128 KB, que también se lee solo como datos).
