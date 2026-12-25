# Pulstar: validación de hitos y banco de rendimiento (carril C)

## 0. Las capturas de referencia: `/home/user/pul-c/build/cap` (no se borran)

`build/cap/chain_*` de pul-c es la copia de referencia de las 22 capturas de MAME 0.264. Los `build/cap` de pul-a y
pul-b enlazan aquí, así que borrar una captura de pul-c la quita a los tres carriles. Por eso están protegidas con
`chmod -R a-w` y `chattr -R +i`. El atributo inmutable hace falta porque los agentes corren como root, y root se salta el
`chmod`. Para cambiar una captura a propósito: `chattr -R -i build/cap/chain_X`, rehacerla y volver a protegerla. Lo
intermedio (`*.out`, `*.log`) queda fuera de `chain_*` y se puede borrar.

El 21-12-2026 se rehicieron 6 que se habían borrado por error (opts_s1, game_s6b, game_s7, game_s8, game_s9 y ending).
Se hicieron con MAME 0.264 y sus recetas: `tools/pul_game_cap.sh` con `build/cov/game/full_197008.txt`, y para opts_s1 su
`run.sh` original con el `saveram0` y el `inputs.txt` que se conservaban en `build/cov/tr_opts_s1`. Las 6 dan tablas de
cadencia (`tools/pul_cadence.py mame`) idénticas byte a byte a las de las capturas originales (`build/cad/*.mame`,
`*.mame.sum`), y con 20b863d el host da EQUAL BY FRAME en las 6. Otras 7 (irq2, play_s1, play_s2, game_s2, game_s3,
game_s4 y best) se copiaron con `cp -a` de `/home/user/pul-a/build/cap`.

## 1. Validación de un hito: `tools/pul_validate.sh REV`

`REV` es una rama o un commit. El script deja el árbol de REV en `build/val/SHA` (`tools/pul_tree.sh`) y da
`VERDICT SHA: PASS` o `FAIL` en la última línea. Los registros quedan en `build/val/SHA/out/`.

- **Código nativo.** Se regenera con el recompilador de REV (`tools/gen_native.sh`: `tools/native68k.py` y
  `nat_hand_pulstar.h` de REV sobre las trazas). La línea `native: same/differs` lo compara con el
  `build/native/pulstar_native.c` de PUL_REF.
- **Datos fijos.** Lo que no depende del commit sale de PUL_REF (por omisión `/home/user/pul-b`, solo lectura):
  ROM, capturas, trazas, romfs del cartucho, Z80 recompilado, layout de I-caché y lista caliente. Si un hito cambia
  cómo se hacen esos datos, hay que regenerarlos antes en PUL_REF.
- **Host.** Las 22 capturas de `tools/native_traces_pulstar.txt` (`check_native.sh NATIVE_FD_C=1 NATIVE_CAD=1`,
  desde el encendido) deben dar EQUAL BY FRAME. chain_boot, chain_attract, chain_play_s2 y chain_game_s4 van con
  `SND_AREC_CHECK`: 4 líneas `arec:` con 0 muestras distintas y 0 estados distintos.
- **Cadencia.** `tools/pul_cadence.sh NFD_TABLES=1` sobre esas 22 pasadas: EQUAL.
- **ares (`PUL_DISPLAY`, por omisión 94).** `pulstar-native-check.z64` de chain_boot_vid (283/283 imágenes,
  `cycles_bad`, `ram_bad` y `lost` a 0) y de chain_play_s1 hasta el cuadro 3000 (ciclos y CRC de la RAM en cada IRQ,
  `cycles_bad` y `ram_bad` a 0). Ninguna línea KOF ERROR.
- **Paralelismo.** `PUL_JOBS`, por omisión 4: PUL_JOBS−2 trabajos de host normales, el de AREC y las dos pasadas de
  ares.
- **Modo largo (`PUL_LONG=1`, solo en los hitos; unos 50 min más).** El cartucho de replay de las entradas de
  chain_ending desde el encendido, en ares hasta el cuadro `PUL_LONG_END` (37000). Sus órdenes de sonido de los
  cuadros `PUL_LONG_FROM` (35000) a `PUL_LONG_END` (`make KOF_LATCH_LOG=F0:F1`, líneas `KOF LATCHC`) se comparan
  con las escrituras de 0x320000 que MAME registra en chain_game_s2 (`tools/pul_latchcmp.py`). Deben ser los mismos
  valores con los mismos ciclos del 68000, salvo una constante por instrucción: `LATCH EQUAL`. El replay va en
  tramos de 3300 s como mucho, encadenados con estados de ares. El cartucho se enlaza sin el layout de I-caché
  (`GAME_LAYOUT=`), porque es una build de diagnóstico.

Duración con 3f76880 (PASS):

| Pasada | Tiempo total | Host | ares p1 |
|---|---|---|---|
| Primera (boot_vid y play_s1 en serie) | 41 min | 13 min | 26 min |
| Pasadas de ares en paralelo, con el banco de ares corriendo a la vez | 40 min (PASS) | 21 min | 19 min (desde el cartucho) |

- **cache_slots.** Se guarda la línea `cache_slots=` (KOF LIVE, arranque) de cada cartucho que pasa por ares (bv,
  p1 y el largo) en `out/slots.txt`. El veredicto falla si falta alguna o si la de play_s1 es menor de 256.

- **Release.** `tools/pul_release.sh ÁRBOL` (con `PUL_BASE_MAP` = mapa de la release anterior) compila con la orden
  explícita y falla si el romfs del cartucho no es exactamente `tools/pul_release_romfs.txt` o si `end` cambia de
  posición módulo 8 KB. Sin `KOF_REPLAY`+`KOF_REPLAY_ROM` el Makefile quita replay.bin del romfs, como calendar.bin.
  Comprobado sobre 5dce2bc: mismo ELF que la release entregada; el z64 pasa de 25985024 a 25739264 B (sin replay.bin).

- **Tablas del heap (regla de pul_cand.sh).** `end` igual módulo 8 KB no basta. En lane-c-a7, con `end` idéntico
  al de 5dce2bc, table_buf quedaba 0xc60 más lejos: un índice de 0xc18 B caía en otro hueco de los memalign del
  arranque. Y cache_slots mueve slot_frame, pending y slot_held (4 B por slot cada una). pul_cand.sh lee con
  `tools/pul_heapptr.py` los punteros reales en el primer estado de la pasada y los compara módulo 8 KB con
  `PUL_HEAP_REF` (la salida de pul_heapptr.py para la base). Sin PUL_HEAP_REF falla; si alguna tabla se mueve,
  falla, salvo con PUL_HEAP_MOVE=1, que lo declara con el desplazamiento de cada una.

Registro de validaciones:

| Hito | Release (md5) | Veredicto | cache_slots |
|---|---|---|---|
| 85e5e65 | 41bd68e4 | PASS; replay largo retomado tras un reinicio de la máquina | play_s1 327 |
| 46c3b54 | 521ffa52 | PASS | play_s1 no verificada (el log completo se borró con el árbol; antes de este cambio solo se guardaba un extracto). El cartucho largo da 370 |

### La fecha de encendido de los replays

MAME toma la fecha del uPD4990A del reloj del sistema al arrancar. Las capturas la fijan (`tools/mame/fixtime.c`,
`KOF_EPOCH` en su run.sh: 2026-12-06 06:43:54, domingo), y los chequeos del host usan la misma. Sin
`calendar.bin`, la N64 arranca el calendario en 2000-01-01 (`nhw_init`).

Con otra fecha, la BIOS lee bits distintos del calendario en el cuadro 276 (0x320001 bit 7, pc 0xc12cda) y sigue
otros caminos. A partir de ahí, el 68000 se aparta de MAME de 10 a 300 ciclos en algunos tramos y vuelve a 0 en la
siguiente espera. En una ralentización sin esperas, ese desvío retrasa o adelanta un cuadro entero una escritura
del bucle principal: en el replay de chain_ending, la orden c0 de 35451 salió en 35449. Ahí empezó la separación
de la RAM en 36867.

No era el Z80: en 35400-36880 ni MAME ni la N64 leen 0x320000. Con `calendar.bin`, las 789 IRQ hasta el cuadro 1200
(ciclo y PC) son las del host.

Por eso `make KOF_REPLAY=...` mete en el romfs de Pulstar el `calendar.bin` de la captura del replay
(`tools/replay_calendar.py`: calendar.txt, o si no `KOF_EPOCH` del run.sh junto a las entradas; `KOF_EPOCH` en el
entorno manda). Una build sin replay lo quita, para que la release lleve la fecha por omisión. Las ROM check_*
ya llevaban el suyo (`tools/build_native_check_romfs.py`).

## 2. Banco de rendimiento en ares: `tools/pul_bench.sh REV`

**El cartucho.** Una réplica de la partida entera: `build/cap/chain_ending/inputs.txt`, del encendido al final,
DSW 0xbf y RAM de respaldo nueva, como en MAME. Lleva:

- `KOF_FRAME_LOG=1`: una línea KOF FT por cuadro.
- `KOF_REPLAY_HASH=1`: hash de la RAM cada 600 cuadros, nunca dentro de una ventana.
- `KOF_REPLAY_ROM=1`: la tabla de mandos en el romfs (`replay.bin`, leída por PI). En RAM no cabe con la caché de
  sprites.
- `KOF_BENCH_DRAW`: imágenes solo en las ventanas, cada una con 300 cuadros de calentamiento delante. Fuera de las
  ventanas solo se salta la imagen (video_skip). La lógica, el sonido y los mandos corren igual. Así ares avanza unas
  3 veces más rápido: unos 2200 cuadros por minuto frente a 700.

**Numeración.** La línea KOF FT n es el n-ésimo cuadro emulado, desde el ciclo (n−1)·202752: el cuadro n de MAME
(`tools/replay_pads.py`). Hasta el 9000, las entradas son las de chain_play_s1, así que la ventana 6000-9000 es el
banco común de la fase 1.

**Ventanas.** Los 300 cuadros más cargados de cada palabra de fase y los 10 más cargados de la partida, por objetos
en uso. Salen de `tools/pul_maxload.sh build/cov/game/full_197008.txt 201000`, en `build/cov/maxfull/windows.txt`:

| Ventana | Fase |
|---|---|
| 6000-9000 | 1 (banco común) |
| 15732-16031 | 1 |
| 54720-55019 | 2 |
| 40691-40990 | 3 |
| 82690-82989, 83163-83462 | 4 |
| 105379-105678 | 5 |
| 125896-126195, 132196-132795, 138700-138999 | 6 |
| 157242-157541 | 7 |
| 169400-169699 | 8 |
| 192605-192904 | 9 |

**Tramos.** ares va por tramos de PUL_SEG segundos (por omisión 3000). Entre tramos se encadenan estados de ares
cada 12000 campos de VI y se guardan los dos últimos. Hace falta el ares de B con `tools/ares/state-save-load.patch`.
Un estado solo vale para el cartucho que lo guardó. ares 146 a veces se cierra solo: el tramo siguiente sigue desde
el último estado.

**Salida.** `tools/pul_ftstats.py` da, por ventana: media, p50, p95, p99, peor (y su cuadro), cuadros por encima de
16 896 µs y el reparto (cpu, z80, nhw, vídeo, espera, audio). Escribe `build/bench/out-SHA/bench.txt`, `bench.csv`
y `hash.txt`.

### 94b0768 frente a 1023f60 (ares, hasta el cuadro 158400)

Medias, p95 y peor cuadro en ms; `cpu` es la parte del 68000 en ms. 1023f60 es 94b0768 más la recolocación de las
superposiciones con los spans de la N64 (`ovl_place.py --novl`, `docs/CPU.md`) y el layout ebe8ce8f. Los 248 hashes
de RAM hasta el 158400 son idénticos en los dos, y los de 94b0768 coinciden con MAME. w8 y w9 no se pasaron con
1023f60.

| Ventana | media 94b0768 | media 1023f60 | p95 94b0768 | p95 1023f60 | peor 94b0768 | peor 1023f60 | cpu 94b0768 | cpu 1023f60 |
|---|---|---|---|---|---|---|---|---|
| fase1_banco | 19,65 | 19,57 | 24,71 | 24,43 | 32,21 | 34,63 | 13,67 | 13,61 |
| w1 | 22,51 | 21,81 | 27,42 | 26,34 | 30,99 | 29,72 | 14,89 | 14,63 |
| w3 | 27,56 | 25,29 | 33,32 | 30,16 | 36,53 | 33,31 | 19,54 | 17,72 |
| w2 | 20,45 | 20,19 | 25,36 | 25,18 | 29,59 | 28,96 | 13,58 | 13,43 |
| w4 | 23,68 | 22,02 | 28,28 | 26,15 | 33,12 | 28,55 | 14,45 | 13,88 |
| w4b | 19,95 | 20,10 | 23,14 | 23,65 | 27,28 | 29,90 | 13,23 | 13,39 |
| w5 | 32,19 | 27,81 | 38,11 | 31,41 | 52,25 | 39,25 | 20,70 | 18,01 |
| w6a | 25,09 | 24,12 | 32,97 | 30,95 | 37,12 | 33,84 | 16,26 | 16,08 |
| w6b | 26,37 | 24,65 | 34,34 | 30,43 | 43,36 | 36,00 | 17,07 | 16,52 |
| w6c | 25,94 | 24,39 | 33,48 | 30,51 | 36,36 | 34,30 | 16,97 | 16,49 |
| w6 | 26,26 | 24,75 | 34,41 | 31,59 | 39,47 | 35,20 | 16,98 | 16,57 |
| w7 | 31,78 | 20,44 | 49,80 | 26,13 | 55,06 | 31,44 | 23,96 | 12,33 |
| 151500-158400 | 30,13 | 17,92 | 50,11 | 27,95 | 73,30 | 42,21 | — | — |

- **Superposiciones en 151500-158400** (KOF NATOVL): 109660 cargas, 14,6 por IRQ y máximo 32 con 94b0768. Con
  1023f60, 25 cargas, 0,004 por IRQ y máximo 7.
- **Intérprete del 68000** (KOF LIVE `interp_insns`, instrucciones por cuadro): w5 baja de 111,7 a 36,2; w3 de 83 a
  30; w7 de 30 a 10.
- **Caché de sprites** (KOF VIDEO, por cuadro):
  - 1023f60 arranca con 297 slots, frente a 455 de 94b0768, porque tiene 166 KB más de memoria estática.
  - Fallos: w5 pasa de 0 a 1,6 y w7 de 2,2 a 4,0.
  - Decodificación: w5 pasa de 128 a 358 µs y w7 de 534 a 879 µs.

### ee2cc9f (la ROM entregada) frente a 94b0768, 1023f60 y 3a31f33

Medias en ms de `pul_bench.sh` en ares, con los mismos cuadros. La pasada de ee2cc9f llega a 193035 y la de 1023f60 a
158472; 3a31f33 se paró en 111382 (sin w6-w9). p95, peor y cuadros por encima de
16 896 µs son de ee2cc9f. Los 303 hashes de RAM de ee2cc9f, hasta el 192000, son iguales a los de 94b0768.

| Ventana | 94b0768 | 1023f60 | 3a31f33 | ee2cc9f | p95 ee2cc9f | peor ee2cc9f | cuadros por encima (ee2cc9f) |
|---|---|---|---|---|---|---|---|
| fase1_banco | 19,65 | 19,57 | 19,66 | 18,99 | 23,65 | 31,10 | 2449 |
| w1 | 22,51 | 21,81 | 22,42 | 21,45 | 26,11 | 30,84 | 298 |
| w2 | 20,45 | 20,19 | 20,79 | 19,89 | 24,99 | 28,87 | 279 |
| w3 | 27,56 | 25,29 | 26,30 | 25,34 | 30,51 | 33,83 | 300 |
| w4 | 23,68 | 22,02 | 22,43 | 21,48 | 25,77 | 29,40 | 300 |
| w4b | 19,95 | 20,10 | 20,46 | 19,57 | 23,57 | 27,49 | 260 |
| w5 | 32,19 | 27,81 | 28,91 | 27,74 | 32,21 | 38,29 | 300 |
| w6a | 25,09 | 24,12 | — | 23,63 | 30,68 | 33,86 | 300 |
| w6b | 26,37 | 24,65 | — | 24,17 | 30,91 | 34,85 | 300 |
| w6c | 25,94 | 24,39 | — | 23,92 | 30,27 | 35,23 | 300 |
| w6 | 26,26 | 24,75 | — | 24,19 | 31,50 | 34,98 | 300 |
| w7 | 31,78 | 20,44 | — | 19,68 | 24,69 | 31,45 | 256 |
| w8 | 24,51 | — | — | 21,68 | 27,49 | 30,75 | 291 |
| w9 | 20,33 | — | — | 19,32 | 25,37 | 30,62 | 243 |

Notas:
- **Arranque:** ee2cc9f arranca con 416 huecos de caché de sprites, 1023f60 con 297 y 3a31f33 con 433.
- **w5:** fallos de caché de sprites por cuadro, 0,4 en ee2cc9f y 1,6 en 1023f60; decodificación, 194 frente a 358 µs.
- **w7:** fallos, 2,6 frente a 4,0; decodificación, 613 frente a 879 µs.
- **3a31f33:** pierde de 0,4 a 1,1 ms en todas las ventanas medidas. Según el cprof de w5 (`tools/pul_cprof.py diff`), no ejecuta
  más instrucciones: llena más líneas de caché. Por cuadro, +0,66 ms de código, +0,44 de datos y +0,19 de escrituras.
  item_job y lspc_build_path pierden en datos; las funciones nativas nf_00C39C, nf_00C63C y nf_00C174 y el intérprete pierden en código.

### Repetir con un candidato: `tools/pul_cand.sh REV`

Lanza `pul_bench.sh` desde el encendido hasta el 193006, con todas las ventanas, sin perfil y con estados cada 6000
cuadros. Antes de lanzarlo, comprueba con md5sum que `/home/user/pul-b/build/native` tiene el layout y el
`ovl_place.txt` del candidato.

En el arranque mira el `cache_slots` de KOF LIVE. Si hay más de 32 slots menos que en c4d6496, para la pasada y
escribe `slots.txt`. c4d6496 tiene 432 slots (`PUL_REF_SLOTS`), medidos en el build de medida de B con
static=5074464. La cifra cuadra con 94b0768, que tiene 455 slots con static=5049888, a 1052 B por slot.

### Coste por función de 9ef55db en w3 y w5: `tools/pul_cprof_ovl.py`

Se hace en dos pasos con el cartucho de banco de la pasada (`out-9ef55db/bench.z64`, md5 bb54c62b) y su ELF.
1. ares sin perfil va desde el estado del banco (`state.s1.42000` para w3, `state.s2.24000` para w5) hasta pocos
   cuadros antes de la ventana. Guarda un estado cada 10 runs y se queda con el último anterior a F0-5.
2. Desde ese estado, ares-cprof vuelca cada 4 ms emulados (unos 6 volcados por cuadro) a un FIFO, que lee
   `pul_cprof_ovl.py collect`. Además se guarda un estado cada 2 runs. `pul_cprof_ovl.py res` lee de cada estado
   `nat_ovl_res` y `nat_ovl_loads` en la RDRAM y lo borra al momento.

Con eso, el código de las 32 ventanas de overlay lleva el nombre de la función del grupo cargado en cada cuadro, no
`__text_end`. Cada grupo se enlaza solo en 0, como lo enlaza `link_cpu_overlays.py` en su ventana. Comprobado en el
estado de antes de w5: las ventanas 0, 1, 9, 16 y 31 de la RDRAM son byte a byte la imagen de su grupo, enlazado en
su ventana.

Columnas:
- `ms/fr` y las clases: instrucciones (2 relojes por instrucción ejecutada), llenados de I-caché, llenados de
  D-caché, escrituras de D-caché, y aciertos de D-caché más accesos sin caché.
- `B/fr`: bytes de código distintos que se ejecutan en el cuadro (instrucciones con relojes de instrucción, x4).
- `calls/fr`: relojes de instrucción de la primera instrucción entre 2. Un bucle que vuelve a la primera instrucción
  también cuenta.

El total de CPU por cuadro cuadra con la media del banco: w3 24,33 frente a 24,35 ms, y w5 25,09 frente a 25,12 ms.

w3 (40691-40990):
```
frames 40691-40990: 300 frames, 1825 dumps, CPU 24.33 ms per frame; frames with an overlay load between their states: 2 (their window clocks 0.000 ms/frame, named by the state before)
by class (ms/frame): instr 8.00  dfill 4.56  dwrite 2.40  ifill 7.35  dhit 1.87  uncached 0.15
  # function                                     object            ms/fr  instr  ifill  dfill dwrite dhit+unc   B/fr calls/fr
in the overlay windows: 0.148 ms/frame, 54 functions of 21 groups; the most: nf_022572 [ovl_095] 0.075, nf_021A3E [ovl_469] 0.024, nf_0202E4 [ovl_094] 0.012, ovl_095_entry [ovl_095] 0.006, nf_011BAE [ovl_666] 0.006
  1 lspc_build_path                              lspc.o            1.960  0.679  0.113  0.526  0.455    0.187   4135      1.5
  2 item_job                                     lspc.o            1.303  0.817  0.017  0.221  0.090    0.159    672    169.2
  3 nh_vrun.isra.0                               main.o            1.245  0.466  0.084  0.450  0.134    0.110   1925      5.4
  4 rdp_lspc_job                                 rdp_lspc.o        1.182  0.675  0.018  0.206  0.106    0.176    772    170.7
  5 z80_exec                                     snd_cpu.o         0.796  0.147  0.513  0.059  0.029    0.048  15982      8.3
  6 nf_00C40E                                    main.o            0.739  0.249  0.274  0.096  0.050    0.070   2136     41.7
  7 nf_00C39C                                    main.o            0.686  0.191  0.328  0.081  0.045    0.040   1668     37.9
  8 ym2610_generate_ev_block                     ym2610.o          0.684  0.290  0.188  0.087  0.064    0.055   2109     16.0
  9 chain_items                                  lspc.o            0.579  0.214  0.017  0.172  0.110    0.067    654      1.5
 10 ns_pos                                       nsched.o          0.486  0.123  0.243  0.076  0.030    0.014   2486     10.5
 11 nhw_vram_run_copy_x                          nhw.o             0.464  0.215  0.026  0.129  0.052    0.041    962     92.3
 12 colour_prepare                               colour.o          0.428  0.158  0.017  0.156  0.063    0.033    902      0.7
 13 memcpy                                       libc_a-memcpy.o   0.411  0.057  0.061  0.193  0.076    0.023    344     39.4
 14 spr_cache_pin                                spr_cache.o       0.407  0.115  0.004  0.161  0.088    0.039    147    270.6
 15 nf_00C39C_g                                  main.o            0.370  0.108  0.229  0.010  0.002    0.023   3490      4.0
 16 nat_w16_bus_c                                main.o            0.360  0.153  0.090  0.052  0.014    0.051    644    323.2
 17 new_item_e                                   lspc.o            0.337  0.193  0.012  0.024  0.049    0.059    495    217.4
 18 nf_00C174                                    main.o            0.293  0.105  0.124  0.031  0.014    0.020    988      4.3
 19 fix_emit_rows                                lspc.o            0.280  0.080  0.021  0.132  0.027    0.021    698      1.5
 20 nf_0045DA                                    main.o            0.268  0.184  0.017  0.038  0.018    0.009    796      0.5
 21 memset                                       libc_a-memset.o   0.250  0.065  0.050  0.068  0.033    0.035    269     49.9
 22 ix_exec                                      main.o            0.232  0.046  0.112  0.038  0.021    0.014   2038     32.7
 23 nf_00C63C                                    main.o            0.229  0.042  0.173  0.004  0.003    0.007    687     33.8
 24 nat_exact_r                                  main.o            0.216  0.045  0.094  0.045  0.018    0.014    978      3.4
 25 frame_cb                                     kof_main_native.  0.214  0.032  0.079  0.069  0.028    0.007   4007      1.0
```

w5 (105379-105678):
```
frames 105379-105678: 300 frames, 1882 dumps, CPU 25.09 ms per frame; frames with an overlay load between their states: 5 (their window clocks 0.005 ms/frame, named by the state before)
by class (ms/frame): instr 8.63  dfill 4.49  dwrite 2.38  ifill 7.54  dhit 2.00  uncached 0.07
  # function                                     object            ms/fr  instr  ifill  dfill dwrite dhit+unc   B/fr calls/fr
in the overlay windows: 0.209 ms/frame, 115 functions of 31 groups; the most: nf_02919A [ovl_289] 0.066, nf_029230 [ovl_290] 0.049, nf_028AC2 [ovl_281] 0.012, nf_027D7C [ovl_280] 0.010, nf_027BC4 [ovl_287] 0.009
  1 lspc_build_path                              lspc.o            1.926  0.736  0.095  0.484  0.399    0.212   4140      1.2
  2 item_job                                     lspc.o            1.506  0.970  0.014  0.236  0.079    0.206    675    253.8
  3 rdp_lspc_job                                 rdp_lspc.o        1.265  0.830  0.016  0.130  0.066    0.224    774    255.0
  4 nh_vrun.isra.0                               main.o            1.237  0.486  0.043  0.472  0.126    0.111   1833      4.4
  5 nf_00C39C                                    main.o            0.885  0.213  0.492  0.090  0.044    0.045   1639     41.2
  6 nf_00C40E                                    main.o            0.741  0.268  0.244  0.102  0.052    0.075   2143     42.0
  7 new_item_e                                   lspc.o            0.672  0.416  0.018  0.053  0.087    0.098    945    255.2
  8 chain_items                                  lspc.o            0.653  0.238  0.014  0.209  0.117    0.075    685      1.2
  9 z80_exec                                     snd_cpu.o         0.617  0.115  0.392  0.051  0.024    0.035  12110      8.2
 10 ns_pos                                       nsched.o          0.599  0.155  0.299  0.091  0.035    0.018   2489     13.3
 11 colour_prepare                               colour.o          0.557  0.208  0.022  0.202  0.081    0.045   1086      0.9
 12 memcpy                                       libc_a-memcpy.o   0.520  0.070  0.085  0.233  0.101    0.030    348     49.9
 13 ym2610_generate_ev_block                     ym2610.o          0.374  0.162  0.103  0.051  0.039    0.018   1592     10.5
 14 nat_w16_bus_c                                main.o            0.346  0.155  0.077  0.048  0.014    0.051    640    324.7
 15 nhw_vram_run_copy_x                          nhw.o             0.337  0.163  0.017  0.088  0.039    0.031    778     65.6
 16 keep_lines                                   lspc.o            0.317  0.224  0.025  0.022  0.022    0.024   1464      1.0
 17 spr_cache_pin                                spr_cache.o       0.316  0.100  0.003  0.114  0.064    0.035    155    234.7
 18 ix_exec                                      main.o            0.290  0.058  0.138  0.047  0.028    0.018   2200     41.7
 19 nat_exact_r                                  main.o            0.281  0.058  0.128  0.054  0.023    0.018   1006      4.8
 20 nf_0114E6                                    main.o            0.274  0.047  0.172  0.031  0.014    0.010    586     11.7
 21 memset                                       libc_a-memset.o   0.268  0.064  0.062  0.073  0.038    0.031    275     57.6
 22 parse_scb3                                   lspc.o            0.248  0.123  0.006  0.056  0.044    0.018    383      1.0
 23 frame_cb                                     kof_main_native.  0.228  0.032  0.080  0.078  0.030    0.008   4052      1.0
 24 nf_00C174                                    main.o            0.222  0.081  0.090  0.023  0.011    0.017    999      3.3
 25 data_cache_hit_writeback                     n64sys.o          0.220  0.030  0.016  0.001  0.172    0.000     68     24.8
```

w5 frente al cprof de ee2cc9f (`build/bench/cprof/w5_ee2cc9f`, el mismo cuadro). Son 2,63 ms entre ee2cc9f y
9ef55db: d04e08d, 85e5e65, fe29228 y los dos hands de A. Los 0,82 ms del banco frente a fe29228 son sobre todo los
hands 0x114E6/0x11584:
- nf_0114E6 sube 0,23 ms y nf_011584 sube 0,10 ms.
- Sus llamadas, ahora en línea, bajan 0,92 ms: nf_011640 −0,31, nf_004796 −0,22, nf_004752 −0,16, nf_0046EC −0,11,
  nf_0114F4 −0,07 y nf_0046D2 −0,05.
- Neto: −0,59 ms, casi todo en llenados de I-caché.

Lo demás viene de antes: ns_pos −0,42 ms, new_item_e −0,33 ms y la mano de C39C −0,10 ms neto. En el viejo, la línea
de las ventanas de overlay es `__text_end`.
```
old: 303 frames 27.72 ms/frame; new: 300 frames 25.09 ms/frame
                                               total    instr    dfill   dwrite    ifill     dhit uncached
old                                           27.723    9.379    4.838    2.518    8.802    2.129    0.057
new                                           25.093    8.629    4.489    2.377    7.536    1.996    0.066
new-old                                       -2.629   -0.750   -0.349   -0.141   -1.265   -0.133    0.009

function                                         old     new new-old  d  instr d  dfill d dwrite d  ifill
ns_pos                                         1.022   0.599  -0.423    -0.185   -0.084   -0.029   -0.102
new_item_e                                     1.004   0.672  -0.332    -0.261   -0.067   -0.001    0.005
nf_011640                                      0.322   0.012  -0.310    -0.036   -0.005   -0.002   -0.260
nf_00C39C                                      1.184   0.885  -0.299    -0.093    0.024    0.018   -0.237
nf_0114E6                                      0.047   0.274   0.227     0.042    0.031    0.014    0.130
nf_004796                                      0.229   0.010  -0.219    -0.056   -0.006   -0.002   -0.145
nf_00C39C_g                                    0.000   0.195   0.195     0.067    0.011    0.005    0.098
nf_004752                                      0.162   0.007  -0.156    -0.018   -0.000    0.000   -0.134
nf_00C40E                                      0.883   0.741  -0.142     0.000   -0.004   -0.003   -0.135
tl_periodic                                    0.293   0.155  -0.138    -0.106   -0.011   -0.006   -0.007
rdp_lspc_job                                   1.397   1.265  -0.132    -0.070   -0.010   -0.014   -0.000
nf_00C174                                      0.342   0.222  -0.120    -0.000   -0.001   -0.001   -0.118
ne_add                                         0.283   0.170  -0.113     0.014   -0.095   -0.044    0.010
nf_0046EC                                      0.113   0.004  -0.109    -0.013   -0.019   -0.010   -0.064
nf_011584                                      0.058   0.153   0.095     0.021    0.008    0.003    0.055
item_job                                       1.433   1.506   0.073     0.058    0.010    0.005   -0.000
nf_0114F4                                      0.074   0.003  -0.072    -0.006   -0.004   -0.001   -0.059
set_sr                                         0.089   0.019  -0.070    -0.024   -0.003   -0.002   -0.029
n_extra                                        0.167   0.102  -0.065    -0.014   -0.022   -0.005   -0.018
n_step                                         0.204   0.146  -0.058    -0.012   -0.010   -0.002   -0.029
z80_exec                                       0.671   0.617  -0.054    -0.013   -0.012    0.000   -0.026
chain_items                                    0.599   0.653   0.054     0.000    0.032    0.023   -0.000
decompress_aplib_full_fast                     0.157   0.209   0.052     0.043    0.004   -0.001    0.001
nf_0046D2                                      0.051   0.002  -0.049    -0.005   -0.000   -0.000   -0.043
nf_00C1EC                                      0.158   0.110  -0.049     0.000   -0.000    0.000   -0.048
nf_00C392                                      0.076   0.030  -0.046    -0.003   -0.001   -0.000   -0.039
nf_00C2DC                                      0.136   0.182   0.046     0.004   -0.000   -0.000    0.034
rdp_lspc_run                                   0.219   0.176  -0.042    -0.004   -0.024   -0.011   -0.001
lspc_build_path                                1.886   1.926   0.040    -0.000    0.031    0.010    0.000
nat_set_sr_g                                   0.061   0.023  -0.038    -0.016   -0.004   -0.000   -0.007
```

### Regla del heap: el comienzo del heap, igual módulo 8 KB que la base

En 46c3b54 se añadió una tabla `.bss.nh_jt_c` de 768 B. El enlazador la pone al final de `.bss`, así que corre
`end`, el comienzo del heap, de 0x804e7320 a 0x804e7620. Todo lo que se reserva en el arranque se mueve 768 B en la
D-caché de 8 KB, de correspondencia directa: las tablas de spr_cache (slot_block, slot_frame, pending) y pw, pc y
ring de colour.

Efecto medido con el cprof de w3: en item_job, los llenados de D-caché suben de 0,221 a 0,644 ms por cuadro
(+0,42 ms). El vídeo sube unos 0,35 ms en la fase 1, w1 y w3. Eso tapa los −0,36 ms de CPU de los hands del
candidato.

La corrección fue una línea del layout: nh_jt_c al final de `.sbss`, en el hueco que hay antes de `.bss` (alineado a
8 KB). Delante van las secciones `.sbss` que el layout no colocaba, para que no se muevan. Con eso, `end` y todo
`.bss` quedan en las direcciones de la base.

Regla: toda comparación de rendimiento deja el comienzo del heap y las tablas de spr_cache en la misma posición
módulo 8 KB que la base, o lo declara. `tools/pul_cand.sh` lo comprueba:
- Con `PUL_BASE_MAP=` el mapa de la base, compara el `end` de los dos mapas módulo 8 KB.
- Si no coincide, para la pasada (HEAP FAIL en `heap.txt`).
- `PUL_HEAP_MOVE=1` lo acepta y lo deja declarado en `heap.txt`.

## 3. ROM de banco para la consola (SummerCart64)

`make pulstar-native.z64 KOF_REPLAY=... [KOF_REPLAY_ROM=1] KOF_BENCH_WIN=A:B:C:D...` es el juego normal reproduciendo
una partida grabada: no hay que tocar el mando. Mide el intervalo de cada cuadro, la misma cifra que KOF FT en ares:

- en cada ventana;
- y en todos los cuadros desde el 3900, con 100 µs de resolución.

Al terminar la última ventana, la imagen se para y queda en pantalla una tabla. Esas líneas salen también por USB
como `KOF BENCHWIN` y `KOF BENCHSCR`.

- `hwbench-f1-SHA.z64`: chain_play_s1, ventana 6000-9000. Unos 3 minutos y medio desde el encendido.
- `hwbench-game-SHA.z64`: la partida entera, todas las ventanas de §2, todas las imágenes dibujadas. Algo más de una
  hora: acaba en el cuadro 192904, en los créditos de la fase 9.

### Cómo probarla

1. Copia el `.z64` a la SD del SummerCart64. Tipo de guardado: FlashRAM, aunque esta ROM no guarda nada.
2. Arranca con el Expansion Pak puesto. Tras el logo de NEOGEO, el juego empieza solo; no hay pantalla de opciones.
3. No toques el mando: los mandos los pone la partida grabada.
4. Al acabar, la pantalla queda fija con la tabla. Hazle una foto.

### Cómo se lee la tabla

Así sale `hwbench-f1` de 3f76880 en ares (la consola lo pinta igual):

```
BENCH 3f76880-dirty frame ms
from   mean  p50  p95  p99  max over
  6000 20.9 19.2 33.7 36.9 46.0 2580
  all 19.9 18.5 32.7 36.3 46.0
all: 5101 frames, 3783 over, worst 6211
worst: 6211
```

- `from`: primer cuadro de la ventana (cuadros de MAME).
- `mean`, `p50`, `p95`, `p99`, `max`: en milisegundos.
- `over`: cuadros de la ventana por encima de 16,896 ms, la duración de un cuadro de la Neo Geo.
- `all`: todos los cuadros desde el 3900, con percentiles por cubetas de 0,1 ms.
- `worst`: el cuadro más lento de cada ventana, en el mismo orden que las filas.
- `-dirty`: la ROM lleva los ganchos del banco sobre ese commit.

Las cifras se comparan con las de `tools/pul_bench.sh` para el mismo commit en ares. Hay dos diferencias: en la
consola se dibujan también las imágenes de fuera de las ventanas, y el reloj es el de la consola.
