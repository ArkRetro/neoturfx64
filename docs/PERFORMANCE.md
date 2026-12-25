# Rendimiento

## Temporización (SPEC §12)

El Neo Geo produce 59,185606 Hz (MAME: 6 MHz / (384 × 264)), no 60 Hz. El
port reprograma el VI NTSC de la N64 (`src/neo_vi.h`, misma derivación que
`msx_vi` del port de Metal Slug X): 265 líneas de 3104 relojes de VI dan
59,183296 Hz, 39 ppm más lento, con la ventana visible de libdragon sin
cambios. El paso exacto entre vblanks del Neo Geo y campos de VI está en
`NEO_VI_STEP_NUM/DEN` (401 640 625 / 401 624 949). Así un fotograma emulado
va en un campo de VI, sin frameskip ni repetición, y la velocidad del combate
es la original. Una salida a 60,0 Hz exactos exigiría repetir fotogramas y
queda descartada mientras no haya una estrategia demostrable. Presupuesto por
fotograma: 16 896 µs.

## Medidas en consola real

ares no modela con fidelidad la caché de datos, así que las cifras buenas son
las de la consola. `kof98.z64` y `kof98-native.z64` las dan en pantalla: el
panel DEBUG (L + R) cada 30 fotogramas y el modo bench (pantalla fija de
medianas y máximos tras 3600 fotogramas de demo sin tocar nada). Uso en
`CONTROLES.md`, «Modo bench»; los resultados van a `HARDWARE_VALIDATION.md`.

## Medidas en ares (µs o ms por fotograma)

| Parte | Medida | Fuente |
|---|---|---|
| 68000, attract estable | 9,24 ms (mediana; 9,84 al empezar la ronda) | `kof98-cpu-bench` en ares, lane-a 027ad42 |
| 68000, combate estable | 18,16 ms (mediana; 19,31 al empezar la ronda), máx. 28,4; 3 cargas de superposición | ídem |
| Vídeo CPU, combate | 10,6-11,2 ms | VIDEO.md, MEMORY.md |
| Vídeo RSP (color + rectángulos), combate | 4,97 ms mediana, 5,40 máx.; con un registro por run (N4) 5,73 ms, 6,55 máx. | MISTER_BENCH.md, VIDEO.md |
| Vídeo CPU (`kof98-video-bench.z64`), combate | 8,19 ms → 7,35 ms mediana (N4 paso 1: un registro por run, piezas en la RSP) → 7,03 ms (paso 3: zoom completo sin tablas) → 6,19 ms (color por paleta, sin el modo de 1,85 ms); `item_lines` en la RSP (paso 2) medido: 6,77 ms pero 7,48 ms de RSP (14,4 máx.), apagado | VIDEO.md |
| `nhw` en `kof98-native.z64` (líneas `KOF NATHW`, con su instrumentación, ≈1,2 ms) | attract: 45-258 ms → 3,1-4,7 ms (io 2,1-3,0, bus 0,3-0,7, poll 0,7-0,9); combate de demostración (irqs 4200-5400): 4,4-5,5 ms (io 2,6-3,1 con 1100-1200 accesos, bus 1,0-1,4 con 590-690, poll 0,9-1,1). Objetivo de ≤2 ms no alcanzado. `cpu68k` del attract 27-200 → 13-14 ms | caché de páginas de la P ROM en `nhw.c` (128 huecos, 0 páginas traídas por fotograma; 256 dejarían la caché de sprites en ≈340 huecos), líneas enteras del planificador mientras el modelo de sonido no tiene evento (`idle_until`), rutas directas de VRAM, paleta y perro guardián, imagen inicial desde el registro de escrituras |
| `kof98-native.z64`: registro de escrituras con su tiempo (sin ruta lenta por línea) e imagen sobre `NEO.vram` deshaciendo el registro (sin copia de VRAM por fotograma); bench corto (AUTO 4860, 600 fotogramas), media de ventanas de 60 entre 4920 y 5400 | `cpu68k` 16 027 → 14 932 µs, `nhw` 1092 → 481, `video_cpu` 9048 → 9769 (el deshacer pasa al vídeo); BENCHSUM NAT 15,9 → 14,9 ms, NHW 1,0 → 0,4, VID 9,0 → 9,8. Cada compilación mueve ±1-2 ms el 68000 por colocación en la caché de instrucciones | INTEGRATION.md §1.6, lane-b a5ee446 |
| `kof98-native.z64`: deshacer solo lo que la imagen necesita, `log_lines` sin división, calendario con vencimientos guardados y `line_run` sin cortes por el RTC; bench corto, media de ventanas de 60 entre 4920 y 5400 | `nhw` 481-491 → 243-244 µs (dos ROM: sobre el nativo de a5ee446 y sobre dev 037d2fd). `cpu68k` y `video_cpu` se mueven con la colocación del código: con el nativo de a5ee446, 14 932 → 14 825 y 9769 → 9794; sobre dev, 13 236 → 12 955 (sin y con `line_run`) y 9304 → 9246. Bench largo (AUTO 4860, 12 300 fotogramas, orden fijo de dev 037d2fd; los dos ejecutan el mismo juego aunque ese nativo difiera de MAME, BUGS.md), media de 204 ventanas: `cpu68k` 13 901 → 13 772 µs, `nhw` 484 → 236, `video_cpu` 7073 → 7146; BENCHSUM NAT 13,8 → 13,7 ms, NHW 0,4 → 0,2, VID 5,7 → 5,8 | INTEGRATION.md §1.6 |
| `kof98-native.z64` nativa3, dev 698c729 con layout (bench corto `53ce7659`, AUTO 4860, 600 fotogramas; media de ventanas de 60 entre 4861 y 5400) | `cpu68k` 14 590 µs, `nhw` 245, `video_cpu` 9682; BENCHSUM NAT 14,3/40,2 ms, NHW 0,2/1,0, VID 9,6/12,5, RSP+RDP 6,9/7,1, SPEED 97,9 % | TEST_RESULTS |
| Audio en `kof98-native.z64`, bench largo (AUTO 4860, 12 300 fotogramas; sin `m29 m35 m51 m53 m54 m55` para caber en el ISViewer de ares), lane-c f5a7120, md5 `26da6eed8a0578f92948a8849c4264f6` | AUD 3,9 ms mediana, 32,1 máx. (BENCHSUM). Media de las 204 ventanas `KOF SOUND`, por fotograma: audio 2,96 ms, de ellos Opus (cola) 2,47, final de Opus 0,03, ADPCM-A 0,09; el resto, unos 0,37, es el mezclador en CPU y lo que no se ve en la espera. En las 156 ventanas con música: audio 3,58, Opus 3,23. Espera al RSP por fotograma de audio: 0,27 de media | AUDIO.md §9.6 |
| `kof98-native.z64` nativa3, dev 698c729 con layout, bench largo (`KOF_BENCH_FRAMES=12300`, AUTO 4860; ROM `b4aa762e`); 12 ventanas de 4920 a 17100 | `cpu68k` 14 926 µs, `nhw` 234, `video_cpu` 8356. Mediana de `speed` de las líneas KOF LIVE desde 4920: 67,4 fps, mínimo 49,1 (204 líneas). `interp_insns` acumulado: 134 393 en 17 100 fotogramas. BENCHSUM NAT 13,9/156,3 ms, NHW 0,2/2,3, VID 5,6/58,3, RSP+RDP 3,2/7,7. Frente a dev 037d2fd con layout (L7), con la misma medida (12 ventanas del registro corto): `cpu68k` 16 170 → 14 926, `nhw` 231 → 234, `video_cpu` 9071 → 8356. Con la media de todas las líneas KOF LIVE del registro completo desde 4920: `cpu68k` 13 772 → 14 040, `video_cpu` 7146 → 7020. La medida del registro completo no se compara con la del corto | TEST_RESULTS |
| Filas del fix sin comparar (lane-b 4d599a6), bench largo (AUTO 4860, 12 300 fotogramas, 49 canciones; ventanas de 4920 a 17 100). Base: fuentes de 783efef (`cb11658e`); con el cambio `dc8fe0f7` | `video_cpu` 9145 → 8602 µs (−543); build por imagen construida 5359 µs (sprites 2972, fix 425). `cpu68k` 16 103 → 16 297 (colocación del código), `nhw` 236 → 234. Mediana de `speed` 65,6 → 65,0 fps (mín. 38,9 → 37,5): el vídeo ya no limita, la velocidad la marcan el 68000 y el audio. Cifras de ares | TEST_RESULTS |
| Registros de `rdp_lspc_run` por la caché de datos en vez de 7 palabras no cacheadas (punto 2 del encargo de velocidad), mismo bench sobre 4d599a6 | write-back por registro (`869b7c88`): `video_cpu` 9860 µs, sprites 3690, fix 587; write-back al final (`e41d0651`): 10 019, sprites 3592, draw 529. Ambos peores que 8602 en ares (que puede no parecerse a la consola real); descartados, parche guardado fuera del repo | — |
| aPLib en combate (bench Ln3, fotogramas 4920-17 100, 171,8 s) | superposiciones nativas (KOVZ) 1791 cargas, 13 166 KB, 2657 ms = 1,55 %, en ráfagas de hasta 338 ms por 300 IRQ; fallos de bloque de sprite ≈2943, 1080 ms = 0,63 % (≈300 µs por bloque); prefetch 276 bloques, 0,04 %; páginas de la P ROM 358 (tiempo sin medir por ventana). El 4,8 % del perfil 4920-5400 solo cubre 4920-4986 (16 384 muestras), en una ráfaga de superposiciones | NEXT_STEPS |
| Cargas de superposición, `kof98-native.z64` dev 47ff528, bench largo (AUTO 4860, 12 300 fotogramas, `hot_layout.ld` 05dd10df; media de todas las líneas KOF LIVE de 4920 a 17100; cargas desde la IRQ 5100) | aPLib (`85d29990`): 1791 cargas, 3309 ms, 251 µs/KB, `cpu68k` 14 526 µs, 65,5 fps de mediana. LZ4 (`38e7b46d`): 1977 ms, 150 µs/KB, 14 470, 66,1 fps. Crudo (`9b32a1fd`): 2655 ms, 202 µs/KB, 14 488, 66,0 fps. Perfil con `NAT_BACK`, aPLib (`369b396f`): 729 cargas, 1252 ms, `cpu68k` 14 172 (mediana 14 102 → 13 817), 66,5 fps, `cache_slots` 857 → 794. `NAT_BACK` + LZ4 (`234da246`, 81be04c): 762 ms, `cpu68k` 14 141 (mediana 13 710), 66,7 fps, máximo de 12 cargas y 9,6 ms en una IRQ. Igual con 48 ventanas (`b589df62`): 667 cargas, 501 ms, 14 197, 66,5 fps, 11 cargas y 8,1 ms, `cache_slots` 716. Sobre c445fd9 (dev 59c1975), LZ4: orden 05dd10df (`20d83155`) `cpu68k` 14 311 (mediana 13 889), combates 13 656 / 13 848; orden ad3b3fe6 del perfil de ese código (`58b56068`) 13 868 (13 664), combates 13 332 / 13 551, 66,8 fps | CPU.md §10 |
| RDP | ≈ 1,75 ms | ídem |
| Audio, lado de eventos en CPU | mediana 0,173 s/s, máximo 0,260 (mezcla de 203 s) | AUDIO.md §7.2d |
| Z80 recompilado aislado | 0,121 s/s | AUDIO.md §7.6 |
| Z80 en tramos de 180 ciclos, como en `kof98` | 0,767 → 0,532 s/s (≈ 9 ms por fotograma); el resto depende de los tramos del planificador | AUDIO.md §7.6 |
| Llamadas al Z80 del planificador | 555-566 por fotograma (host, `-DSCHED_STATS`); con el Z80 perezoso (`sched_lazy`, por omisión) 3 396 729 → 110 470 en chain_live | CPU.md §8 |
| Z80 en `kof98.z64` (z80+ym − ym), media de 84 ventanas | 14,67 → 3,32 ms con el Z80 perezoso, exacto | CPU.md §8 |
| Orden de `.text` para la caché de instrucciones (`tools/icache_layout.py`, `--section-ordering-file`) | combate 19,31 → 17,96 ms pero attract 9,84 → 11,37 ms en `kof98-cpu-bench`: no se adopta | lane-a; guión y gancho del Makefile fuera del repositorio |
| Superposiciones por interrupción en la parte estable (host, `ovl_host.c`) | combate chain_pv_cmb 0,003, attract chain_live 0,061 → 0,046, Kyo-Iori 7,2 → 0,051 con `tr_kyo_iori` como traza caliente (+690 instrucciones residentes); cada carga ≈ 4 ms en ares | CPU.md §9 |
| RAM de la N64 | −180 KB: sin las tablas `recomp_insn_pc/len` (el intérprete da la longitud) | CPU.md §9 |
| Intérprete 68000 de respaldo | host, chain_kyo_iori entera: 3,35 s con 83 M instrucciones interpretadas (código solo de semillas) frente a 1,57 s con el código de tr_attract (11 M) | CPU.md §9 |
| FM en la RSP | 0,595 s/s de máximo; por defecto en `kof98.z64` desde esta ronda (exacto) | AUDIO.md §7.2c, INTEGRATION.md §2 |
| Fallo de caché de sprites | 197 µs por bloque de 1 KiB (aPLib de libdragon; máx. 364) | INTEGRATION.md §3.3 |
| Página de la P ROM (4 KB, aPLib) | 777 µs | ídem |
| Página de la P ROM en la release (4 KB; ráfagas de `KOF SLOWP` en el playtest, dev 59c1975) | aPLib 1,26 ms por página; LZ4 (`p.blk` con nivel 1, lane-b cee5166) 0,86 ms | `make KOF_SLOW_US=…` |
| Logo NEOGEO | 541 fotogramas en 9,15 s, 0 tarde; CPU 7,7-8,3 ms de media, máx. 11,2 | LOGO_NEOGEO.md |
| `kof98.z64` completa | más de 62 ms por fotograma (no tiempo real) | INTEGRATION.md §3.2 |
| `kof98.z64` ROM n.º 3, combates de demostración (4860-5460), mediana | 68000+Z80+YM 45,6 ms (n.º 2: 53,6), Z80+YM 6,2 (15,6), YM 3,6 (12,4), vídeo CPU 10,9, RSP+RDP 3,2, audio 2,2 (5,4) | INTEGRATION.md §2, §3.2c |
| Espera de `display_get` (2 búferes) | mediana 9,6 ms → 0,02 ms con el búfer tardío (`late_poll`); fotograma entero 51,2 → 42,9 ms (600-10 860) | INTEGRATION.md §1.2, §3.2c |
| Imagen y simulación aparte (`steps`/`multi`) | combate: 30 de cada 60 fotogramas sin imagen (`multi=30`), 30 fps de imagen | INTEGRATION.md §3.2c |
| Frameskip progresivo (deuda en ticks, `KOF_MAX_SKIP=3`) | 15 imágenes/s (`skips=0/0/0/15`). Velocidad real: combate de demostración 19-22 fps (34-36 %), attract 28-32 fps (48-55 %). Techo sin imagen: 1/(`cpu68k`+`audio`) | INTEGRATION.md §3.2c |

## Pulstar: primer cartucho nativo (fase 2, carril A)

`pulstar-native.z64` (lane-a 9a3e3df + main 424c45e; código nativo de las
trazas de los equipos host iguales por cuadro a MAME, docs/CPU.md «Trazas
del código nativo de Pulstar»), `KOF_MAX_SKIP=1` por omisión, Free Play,
sin layout de caché (eso es F4) y sin audio del juego (no hay `rom:/audio`
de Pulstar: solo suena el jingle del logo). Medido en ares 146 en Xvfb, de
las líneas `KOF LIVE` (medias de 60 fotogramas; aquí, mediana de esas medias
por ventana de 600 y la peor ventana de 60), con `tools/live_windows.py`.
`registros por imagen` es la mediana de `recs` de `KOF VIDEO` (registros de
sprites que construye lspc): da la carga de sprites de la escena. Velocidad
en fps sobre los 59,19 del Neo Geo. Cifras de ares, no de consola.

Attract sin mandos (`run_ares.py --seconds 1200`; código de 5 trazas, 532
funciones; escenas por la palabra 0x101320 de `chain_attract`):

| fotogramas | escena | cpu68k µs | vídeo CPU µs | velocidad fps (%) | peor de 60 | registros |
|---|---|---|---|---|---|---|
| 1-600 | BIOS y logo NEOGEO | 14 678 | 4072 | 83,5 (141 %) | 34,6 | 311 |
| 601-1200 | eyecatch, presentación | 19 664 | 6656 | 54,5 (92 %) | 49,4 | 186 |
| 1801-2400 | intro | 29 235 | 11 064 | 38,1 (64 %) | 37,5 | 803 |
| 2401-3000 | demo fase 2 | 28 434 | 11 304 | 35,0 (59 %) | 34,1 | 848 |
| 7201-7800 | demo fase 4 | 30 762 | 10 740 | 36,5 (62 %) | 35,3 | 918 |
| 12 601-13 200 | demo fase 3 | 30 358 | 10 276 | 36,8 (62 %) | 33,6 | 821 |
| 17 401-18 000 | demo fase 1 | 30 642 | 11 460 | 33,2 (56 %) | 29,0 | 913 |
| 6001-6600 | título / BEST PILOTS | 16 779 | 5934 | 64,5 (109 %) | 61,5 | 561 |

Partida: réplica de los mandos de `chain_play_s1` (`make pulstar-native.z64
KOF_REPLAY=build/cap/chain_play_s1/inputs.txt`; código de 6 trazas, 792
funciones). La réplica sigue los fotogramas de la captura, pero no está
comprobado que la partida en ares sea la de MAME (el reloj de ares no es el
de la captura); juega la fase 1 hasta el jefe:

| fotogramas | escena | cpu68k µs | vídeo CPU µs | velocidad fps (%) | peor de 60 | registros |
|---|---|---|---|---|---|---|
| 1801-2400 | título | 17 872 | 6379 | 56,6 (96 %) | 38,2 | 615 |
| 2401-3000 | START, inicio de la fase 1 | 26 299 | 9010 | 40,4 (68 %) | 33,1 | 657 |
| 4801-5400 | fase 1 | 31 096 | 9824 | 35,4 (60 %) | 28,4 | 753 |
| 7801-8400 | fase 1 | 31 369 | 10 110 | 34,1 (58 %) | 26,6 | 811 |
| 12 001-19 800 (13 ventanas) | fase 1, tramo con más sprites | 30 254-31 434 | 10 682-11 324 | 36,4-37,4 (62-63 %) | 33,9 | 919-965 |
| 21 001-24 600 | fase 1 | 23 790-26 796 | 9308-9884 | 43,0-45,6 (73-77 %) | 40,0 | 715-756 |

`nhw` 245-290 µs y audio 0,7 ms en todas. Con `KOF_MAX_SKIP=1` la imagen es
de 30 por segundo en partida (`skips=0/30`), así que el techo lo pone el
68000: unos 30 ms por fotograma de Neo Geo en las escenas con más sprites,
frente a los 16,9 del presupuesto (en KOF98, unos 14 ms en combate). El
vídeo en CPU (9-11 ms por imagen construida, una de cada dos) va detrás.
El reparto y los primeros cortes, en la sección siguiente; el layout de caché,
al final con el código congelado.

## Pulstar: reparto del 68000 y primeros cortes (carril A)

Reparto con ares-cprof (README de `/home/user/int-tools/ares-cprof`: ciclos de
la CPU de la N64 por función del ELF y por clase) de toda la CPU en dos
ventanas de Pulstar (las ROM de la tabla anterior, código de 6 trazas, 792
funciones) y, para comparar, en la medida del combate de KOF98 del carril B
(`combat2`, mismo motor, ≈110 %). ms de CPU de la N64 por fotograma del Neo
Geo (ciclos / 93,75 MHz / fotogramas de la ventana); grupos por nombre de
función (`nf_*` el código generado; bus: `nat_*_bus*` y los accesos inline;
intérprete: `ix_*`, `nat_exact_r`, `opcode_at`, `nat_find` y su glue
`mr*/mw*`; vídeo: `lspc_*`, `rdp_lspc_run`, caché de sprites, fix):

| | réplica de `chain_play_s1`, fase 1 (fotogramas 12 360-19 680) | attract, demo de la fase 1 (16 980-18 480) | KOF98, combate 2 (9840-12 120) |
|---|---|---|---|
| total CPU | 27,3 | 26,7 | 15,8 |
| código generado `nf_*` | 11,2 (41 %) | 9,6 (36 %) | 6,1 (39 %) |
| — de él, las copias a VRAM desenrolladas 0x9e02e, 0x9e952, 0x9f61c (+0x9f782, 0x9f7b2) | 5,7 (21 %; 90 % relleno de icache) | 5,6 (21 %) | — |
| bus del 68000 | 5,3 (19 %) | 5,3 (20 %) | 2,7 (17 %) |
| — de él, `nat_w16_bus` (puertos del LSPC: unas 2650 escrituras de VRAM por fotograma, ≈146 ciclos cada una) | 4,1 | 4,2 | 1,5 |
| intérprete exacto | 3,3-3,4 (12 %) | 3,8 (14 %) | 0,5 (3 %) |
| vídeo en CPU (`lspc_build_path` 2,8 / 2,6 / 1,4) | 4,6 | 4,2 | 2,7 |
| `nhw` (planificador, IRQ, fotograma: `nhw_frame_state` 0,65) | 0,9 | 1,0 | 0,5 |
| espera RSP/RDP | 0,4 | 1,2 | 0,4 |
| clases: ins / dfill / dwb / ifill / dhit / unc (%) | 31,0 / 13,1 / 7,4 / 39,9 / 7,7 / 1,0 | 30,9 / 15,4 / 8,8 / 34,6 / 7,2 / 3,0 | 32,1 / 13,7 / 7,7 / 37,8 / 7,4 / 1,2 |

Lo que Pulstar hace distinto de KOF98:

- Copia el fondo a la VRAM con cinco rutinas de código lineal (0x9e02e: 1076
  instrucciones; 0x9e952: 1603; 0x9f61c: 176 copias), saltadas desde la tabla
  de 0x9e00e. Traducidas instrucción a instrucción son varios KB de C sin
  bucle: casi un relleno de icache por instrucción, 5,7 ms.
- Escribe en la VRAM unas 2650 palabras por fotograma por el puerto de datos,
  cada una con su llamada a `nat_w16_bus` (4,1 ms, frente a 1,5 de KOF98).
- El 12-14 % de intérprete no era código sin traza: el 87 % de sus
  instrucciones eran código que sí está en las trazas pero que
  `tools/native_funcs.py` no tenía como entrada de función, porque se llega a
  él por una llamada que hace el código nativo (un JSR/JMP indirecto tomado en
  nativo, que no deja arista en la traza) o por un RTS a una dirección que el
  juego apila (0xb47a: `move.l #$b556,d0; movem.l d0,-(a7)`, 57 062 veces en
  `chain_play_s1`). El resto (13 %) son las ejecuciones exactas en los puntos
  de comprobación, inherentes.
- Los cambios de banco en 0x2ffff0 (`nhw_w16`, 0,07 %), la IRQ2 (`nhw_irq_take`
  0,06 %) y la paleta no pesan.

Cortes, de mayor a menor (réplica de `chain_play_s1` en ares sin cprof, media
de `cpu68k` de las líneas `KOF LIVE` de los fotogramas 4801-9600, fase 1;
cada ROM con las 6 capturas iguales por fotograma en `check_native`):

| ROM | `cpu68k` µs | velocidad media | latches de sonido |
|---|---|---|---|
| base (6 trazas, 792 funciones; `103544d2`) | 30 151 | 36,7 fps (62 %) | 1348 iguales a MAME |
| 1. las cinco copias a mano (`tools/recomp/nat_hand_pulstar.h`), por `nat_w16` (`8dd79aab`) | 28 608 (−1543) | 37,8 | 1415 iguales |
| 2. y sus escrituras a los puertos del LSPC inline (`09e98ff6`) | 26 834 (−1774) | 41,8 | 1644 iguales |
| 3. y las entradas de función de las trazas (1065 funciones; `d1951a4a`) | 22 694 (−4140) | 50,2 (85 %) | 1843 iguales |

1. Las copias a mano: cada rutina se lee una vez de la P ROM (banco fijo) a
   una lista de pasos (las 11 formas de instrucción que usan; un opcode que no
   sea una de ellas deja la función al código generado para siempre) y se
   ejecuta con un bucle: los mismos accesos al bus con el mismo `il`, `ipc` y
   `acc`, los mismos registros, banderas y ciclos. `NAT_HAND_DIFF` en
   `chain_play_s1`: 46 769 + 23 381 + 22 600 + 10 750 + 345 llamadas iguales
   al código generado (0x9f61c, 0x9e952, 0x9e02e, 0x9f782, 0x9f7b2); con
   el código de 1065 funciones y `NAT_HAND_FUZZ=3` (D1 y D7 al azar) en
   `chain_attract`, 71 302 llamadas y 213 906 estados aleatorios iguales.
2. Sus escrituras a 0x3c0000 y 0x3c0002 llaman a `nhw_vram_addr_w` /
   `nhw_vram_data_w` en línea, lo que hace `nat_w16_bus` para esas dos
   direcciones exactas con el desfase de microcódigo conocido (con
   `NAT_HAND_DIFF`, las llamadas al bus de siempre, para comparar).
3. `nathost` con `NATIVE_TRACE` anota cada dirección sin función a la que
   llama el código nativo (`nat_call_pc`) como entrada (línea `"entries"` de
   la traza); `tools/native_funcs.py` las toma como entradas de función. Con
   las trazas `build/trace/*.calls1.jsonl` de las 6 capturas: 792 → 1065
   funciones; en `chain_play_s1`, instrucciones interpretadas 3 795 250 →
   400 078 y llamadas a código sin traducir 240 802 → 0 (lo que queda son las
   ejecuciones exactas en los puntos de comprobación: unas 17 por fotograma).

En total 30 151 → 22 694 µs (−25 %), de 36,7 a 50,2 fps (de 62 % a 85 %)
en esos fotogramas; los cortes 1 y 2 juntos −3,3 ms frente a los 5,7 + parte
de 4,1 ms del perfil (las escrituras al LSPC siguen ahí: su registro y la
VRAM son memoria, no llamada). Siguiente por peso: el bus (`nat_w16_bus`
de las demás rutinas), `lspc_build_path` y el resto del código generado.

La réplica sigue a MAME: los bytes del latch de sonido (`KOF LATCH`) que
escribe cada ROM son, en orden, los primeros de los 4176 de `chain_play_s1`
(los 4176 en la réplica completa de la ROM base).

## Pulstar: medida de la fase 1 completa (carril A)

`make pulstar-native.z64 KOF_REPLAY=build/cap/chain_play_s1/inputs.txt KOF_FULL_RATE=1`, en ares con
`tools/test_pulstar_ares.py replay --until 24000`. Es la partida entera tal como queda: código nativo de 1456
funciones con superposiciones (413 residentes, 468 grupos en 32 ventanas, colocados por orden de uso), sonido exacto
con el ADPCM en la RSP del carril B, `nhw` y vídeo. `KOF_FULL_RATE=1` arma todas las imágenes, así que cada fotograma
lleva su coste entero. Ventanas de 60 fotogramas, en µs. `frame_min` es nuevo en la línea `KOF LIVE`.

Corregido de paso: en el código nativo, `cpu68k` incluía el `video_frame` del propio fotograma (`v_last` se tomaba
después de él). Ahora `cpu68k` es el 68000 con `nhw` y el sonido que corre dentro, sin el vídeo.

Fase 1 (fotogramas 2401-24 000, 360 ventanas). De cada ventana se toma la mediana; la tabla da la mediana, el mínimo y
el máximo de esas medianas, y el máximo de los máximos:

| parte | mediana | mín. | máx. | máximo de un fotograma |
|---|---|---|---|---|
| fotograma | 34 226 | 23 037 | 40 978 | 107 942 |
| `cpu68k` (68000 + `nhw` + sonido) | 23 604 | 15 746 | 27 930 | 58 203 |
| `nhw` (dentro de `cpu68k`; con el Z80 y el YM2610) | 10 437 | 8 897 | 13 963 | 25 634 |
| vídeo en la CPU | 10 171 | 6 009 | 18 129 | 68 662 |
| audio (entrega) | 223 | 178 | 253 | 470 |

El fotograma más rápido de cada ventana: mediana 29 414 y mínimo 18 921. Las 360 ventanas pasan de 16 896 µs, el
fotograma de la Neo Geo.

Arranque (1-600): mediana de 30 301. Título y presentación (601-2400): 23 892.

Dentro del vídeo (medianas por ventana): armado `lspc` 7393, copia de la VRAM 1833, dibujo 504, color 250. Dentro del
sonido: Z80 + YM2610 3479, de ello el YM2610 en CPU 1842.

Reparto por función, con el muestreador de PC (`KOF_PROF=12000,12060`; 16 384 muestras cada 100 µs, unos 36 ms por
fotograma):

| función | % | ms por fotograma | parte |
|---|---|---|---|
| `head` (`neo_sched.c`) | 15,7 | 5,7 | planificador |
| `lspc_build_path` | 13,5 | 4,9 | vídeo |
| `nh_vrun` (`nat_hand_pulstar.h`, las copias a VRAM) | 12,3 | 4,5 | 68000 a mano y `nhw` |
| `slice` (`neo_sched.c`) | 5,6 | 2,0 | planificador |
| `rdp_lspc_run` | 3,8 | 1,4 | vídeo |
| `nhw_frame_state` | 3,6 | 1,3 | `nhw` |
| `z80_exec`, `z80_read` | 3,5 | 1,3 | Z80 |
| `ym2610_generate_ev_block` y demás del YM | 3,2 | 1,2 | YM2610 |
| `execute_timers`, `sched_vbl`, `run_to`, `flush` | 3,7 | 1,3 | planificador |
| funciones `nf_` y accesos `nat_*_bus_c` | 16,5 | 6,0 | 68000 nativo |

El planificador (`head`, `slice` y los temporizadores) se lleva el 25 %, más que el propio 68000.

### De dónde vienen las llamadas a `head` (fotogramas 12 000-12 060)

Contadores provisionales (no están en git) en `neo_sched.c` y en los puntos de `nhw.c` que entran en el planificador,
en la misma réplica en ares:

| origen | entradas | `head` | tramos | `execute_timers` |
|---|---|---|---|---|
| `sched_vbl` (subida de IRQ1, una por fotograma) | 60 | 135 015 | 40 354 | 27 132 |
| `sched_sync` (escritura del latch de sonido) | 44 | 55 948 | 16 753 | 11 222 |
| sondeo de interrupciones (`irq2_until`), registros de vídeo | 83 + 60 | 0 | 0 | 0 |
| respuesta del Z80, uPD4990A, reinicio | 0 | 0 | 0 | 0 |

Las escrituras a la VRAM (159 433 en la ventana) no entran en el planificador: `nhw_vram_data_w` solo anota en el
registro de escrituras. `head` sale del bucle de tramos, unas 3200 llamadas por fotograma (3,3 por tramo) en unos 950
tramos por fotograma. Por el temporizador que cierra cada tramo: líneas (`T_LINE`) 25 294, el TP del uPD4990A a
4096 Hz (8192 cambios por segundo) 26 097, cuantos perfectos tras el latch 5372, YM2610 268, y unos pocos de VBL, DPV y
flujo. Los totales pasan de 264 líneas por fotograma porque cuentan también los tramos que la ventana perezosa repite
cuando el Z80 abortó dentro (`flush`).

### Corte 2: copias a la VRAM por tramos y `head` en línea

- `nh_vrun` (copias a mano de `0x9e02e` y demás): cada racha de `move.w (a5)+,(a6)` o `move.w d7,(a6)` al puerto de
  datos se hace de una vez (`nhw.h` `nhw_vram_run_ok` y `NHW_VRAM_RUN`) cuando ninguna de sus escrituras tomaría el
  camino lento de `nhw_vram_data_w`: la última antes del fin del fotograma y sitio en el registro para todas. Mismas
  entradas, mismos tiempos (12 u 8 ciclos entre escrituras), mismo `R.ileft` al final. Si no, palabra a palabra como
  antes. En la ventana de arriba van por tramos el 90 % de las escrituras (quedan 15 912 de 159 433 por el camino de
  una en una).
- `head`: el caso común (`hd` conocido y el valor guardado del YM2610 vigente por `timer_gen`) en línea; lo demás en
  `head_slow`, igual que antes. Sigue siendo función del estado: no cambia qué devuelve ni cuándo se recalcula.

Comprobación: las 11 capturas EQUAL BY FRAME con `regs_bad 0`; `chain_play_s1` en ares con `ram_bad`, `vram_bad`,
`palette_bad`, `latch_bad` y `cycles_bad` a 0 y 4176 bytes del latch iguales; los contadores de la tabla de arriba
salen idénticos con y sin las copias por tramos.

Fase 1, la misma medida (360 ventanas):

| parte | antes | corte 2 | mín. | máx. | máximo de un fotograma |
|---|---|---|---|---|---|
| fotograma | 34 226 | 32 340 | 21 503 | 38 124 | 106 256 |
| `cpu68k` | 23 604 | 21 616 | 14 140 | 23 832 | 60 426 |
| `nhw` | 10 437 | 9640 | 8231 | 10 470 | 27 613 |
| vídeo en la CPU | 10 171 | 10 121 | 6047 | 18 142 | 68 600 |

El fotograma más rápido de cada ventana: mediana 27 832, mínimo 17 442. Arranque 30 663, título 24 549. Ojo: cualquier
cambio mueve el código y los datos, y eso solo ya mueve los tiempos varios puntos (sección «Orden del código»); el
−5,5 % del fotograma incluye ese efecto.

### Corte 3: tramos sin efecto dentro de la ventana (`win_run`)

Los cortes de las líneas y del TP no se quitan, porque deciden cuándo ve el 68000 lo que hace el Z80 y el acarreo de
su posición (docs/CPU.md 8, «Tramos sin efecto dentro de la ventana»). Lo que se hace es tomarlos en un bucle con las
mismas funciones que `slice`.

Cuentas en el host, desde el encendido, con el Z80 recompilado (que ahora va por omisión en Pulstar):

| captura | fotogramas | llamadas a `slice` antes | después | tramos (iguales) | `head` después |
|---|---|---|---|---|---|
| chain_play_s1 | 24 386 | 22 524 842 (924 por fotograma) | 1 583 864 (65) | 13 799 496 (566) | 78 133 265 (3204) |
| chain_game_s4 | 89 745 | 82 398 590 (918) | 6 730 037 (75) | 51 818 963 (577) | 284 320 895 (3168) |
| chain_2p | 9599 | (sin ventana: 5 526 476) | 469 155 (49) | 5 222 643 (544) | 30 466 397 (3174) |

- El número de tramos no cambia.
- `head` sigue en unas 3200 llamadas por fotograma, pero ahora van en línea dentro del bucle.
- `win_run` se cuenta también en las ventanas que `flush` rehace, así que puede pasar del número de tramos.

Comprobación:

- Modo `-DSCHED_WINRUN_CHECK`: 12 capturas, unos 300 millones de tramos comparados, 0 diferentes.
- Las 11 capturas con el código real: EQUAL BY FRAME, `regs_bad 0`.
- `chain_play_s1` en ares: todo a 0 (`cycles_bad`, `ram_bad`, `vram_bad`, `palette_bad`, `latch_bad`) y el latch
  4176/4176.
- `chain_game_s5` falla igual sin `win_run`, con `regs_bad 20` desde la interrupción 15 208: es un fallo previo.

Fase 1 (360 ventanas):

| parte | corte 2 | corte 3 | mín. | máx. | máximo de un fotograma |
|---|---|---|---|---|---|
| fotograma | 32 340 | 31 021 | 20 406 | 37 215 | 100 781 |
| `cpu68k` | 21 616 | 20 215 | 13 084 | 22 244 | 61 713 |
| `nhw` | 9640 | 8350 | 7212 | 9103 | 16 853 |
| vídeo en la CPU | 10 121 | 10 132 | 6033 | 18 106 | 68 661 |

El fotograma más rápido de cada ventana: mediana 27 070, mínimo 16 850. Arranque 32 215, título 23 623. Como antes,
la medida incluye el efecto de mover el código.


### Paso 4: armado `lspc`, las escrituras de la imagen sin repartir dos veces

Perfil de PC del corte 2 (fotogramas 12 000-12 060) dentro del armado: un tercio se iba en mover el registro de
escrituras de VRAM (unas 2650 por fotograma, casi todas a SCB1): reparto en cuatro listas (`build_sprites`), enlace
de las de SCB1 por sprite en cada corte de líneas (`take_writes`) y aplicación, sprite a sprite, de las de los sprites
sin nada en pantalla.

- `nhw_frame_state` ya recorre el registro entero (hacia atrás) para deshacerlo y contar las escrituras por clase.
  En esa misma pasada las deja ya repartidas en `lspc_wpool` (`lspc_state_t.wsplit`, `lspc.h`): SCB2/SCB4 y los
  «otros» de abajo arriba (se dan la vuelta al final), el mapa fix y SCB1 de arriba abajo, dos por mitad. Si una
  mitad no basta, o el registro no va en orden de líneas, `lspc` las reparte él mismo como antes. `lspc` solo las
  lee, así que una segunda construcción de la misma imagen (bandas, reintento) las vuelve a tomar.
- Las escrituras de SCB1 se reparten una sola vez, cuando ya se conocen los items: las de un sprite sin items se
  aplican en el acto (nada lee su SCB1 en la imagen) y las demás se enlazan en el mismo orden que antes.

Comprobación:

- `chain_boot_vid` en ares: 283/283 imágenes iguales a MAME y todo a 0.
- `chain_play_s1` en ares: `cycles_bad`, `ram_bad`, `vram_bad`, `palette_bad` y `latch_bad` a 0, y latch 4176/4176.
- En la compilación de comprobación (`lspc_check_wsplit`), `build_sprites` compara las listas con el registro antes de
  usarlas: 973 y 21 707 imágenes, sin diferencias.

Fase 1 (360 ventanas, medianas por ventana):

| parte | corte 3 | paso 4 | mín. | máx. | máximo de un fotograma |
|---|---|---|---|---|---|
| fotograma | 31 021 | 30 161 | 19 699 | 36 151 | 120 961 |
| `cpu68k` | 20 215 | 20 098 | 12 967 | 22 006 | 79 751 |
| `nhw` | 8350 | 8306 | 7209 | 9117 | 16 782 |
| vídeo en la CPU | 10 132 | 9557 | 5229 | 17 173 | 71 639 |

- Armado `lspc`: de 7314 a 5870. Por partes: scb3 de 1471 a 297, items de 1264 a 512 y sprites de 3918 a 4084.
- La copia (`nhw_frame_state`, que ahora reparte) sube de 1834 a 2605.
- Neto en el vídeo: unos −0,6 ms.
- Probado y descartado: crear las líneas de caché del reparto sin leerlas (CACHE 0x0d) no cambia la copia
  (2622 → 2683 en las primeras 60 ventanas).

El fotograma más rápido de cada ventana: mediana 26 300, mínimo 15 981. Arranque 28 714, título 22 663.

### Paso 5: escrituras de SCB3 o del modo a mitad de imagen por el camino de sprites

Antes, una escritura de SCB3 o del registro de modo (auto-animación) en las líneas visibles mandaba la imagen entera a
`build_lines` (línea a línea). En la réplica de `chain_play_s1` eran 117 imágenes de la fase 1, entre ellas los peores
fotogramas (21616, 22338, 23303, 23822: unos 30 ms de `build_lines`).

Ahora `build_sprites` (`src/lspc.c`) las toma con la regla de MAME que ya sigue `build_lines` (una escritura de la línea
L la ve el dibujo de L y el `parse_sprites` de L+1):

- Las escrituras de SCB3 y las del modo van a la lista `pw` (las del modo con la dirección `MODE_ADDR`) y cortan los
  tramos: SCB3 en L y en L+1, el modo en L.
- En el tramo que empieza en L+1 se vuelve a hacer `parse_scb3` y `parse_list`, y los bordes de las listas nuevas se
  añaden a los cortes.
- Cada item lleva el modo con el que se dibujan sus líneas (`item_t.aad`), y `item_lines` e `item_job` lo usan en vez de
  `st->aa_disabled`.
- Como los cortes solo se conocen al ir parseando, el tope de items se comprueba tramo a tramo. Si se pasa, se
  restauran SCB2-4 (copia de 0x8000-0x85ff) y la imagen va por `build_lines`, como antes.
- No toca la vía rápida `sprite_items`, que solo se usa sin esas escrituras.

Comprobación:

- `chain_boot_vid` en ares: 283/283 imágenes iguales a MAME, todo a 0 y `line_path` 0 (antes, 3).
- `chain_boot_vid2`: 5/5 iguales y todo a 0.
- `chain_play_s1` en ares con `KOF_PIC_CRC_ALL=1`: `cycles_bad`, `ram_bad`, `vram_bad`, `palette_bad` y `latch_bad` a 0,
  latch 4176, `line_path` 0. Los 24 385 CRC de imagen, iguales uno a uno a los de la pasada `bandB_after` (camino por
  líneas en esas imágenes).
- `check_native.sh` no aplica: el cambio está solo en `lspc.c`, que las comprobaciones del host no enlazan.

Fase 1 (360 ventanas, medianas por ventana):

| parte | paso 4 | paso 5 | mín. | máx. | máximo de un fotograma |
|---|---|---|---|---|---|
| fotograma | 30 161 | 31 146 | 19 713 | 37 705 | 87 598 (antes 120 961) |
| `cpu68k` | 20 098 | 20 506 | 13 179 | 22 679 | 54 374 |
| `nhw` | 8306 | 8524 | 7253 | 9172 | 18 210 |
| vídeo en la CPU | 9557 | 10 150 | 5002 | 18 506 | 55 419 (antes 71 639) |

- El máximo de un fotograma baja 33 ms y el del vídeo, 16 ms.
- Las medianas suben alrededor de 1 ms, también en `nhw`, donde no ha cambiado nada: es el efecto de mover el código y
  los datos («Orden del código»). El cambio solo afecta a las imágenes que antes iban línea a línea.
- No se ha medido una pasada de control con la misma disposición de memoria.

### Probado y descartado: SCB1 sin deshacer en `nhw_frame_state`

La idea era no deshacer en `nhw_frame_state` las escrituras de SCB1 de las líneas visibles. Con el registro en orden de
líneas, `lspc` habría devuelto a su valor inicial solo las de los sprites con items, justo antes de dibujarlos (el valor
`old`, de la más nueva a la más vieja). Daba las mismas imágenes: `chain_boot_vid` 283/283 y `chain_boot_vid2` 5/5.
En los fotogramas 2401-6000 de la fase 1 no ganaba nada:

- la etapa de sprites pasaba de 3913 a 4104 µs;
- el fotograma, de 27 736 a 28 066 µs.

Los fallos de caché solo cambian de sitio, porque esas palabras se leen enseguida al dibujar. Queda descartado.

Intérprete exacto en la fase 1: la mediana es de 1098 instrucciones por ventana de 60 fotogramas (unas 18 por
fotograma) y el máximo, 5779. Solo pesa en los fotogramas sueltos de los cambios de escena, no en la mediana.

## Peores fotogramas de la release (dev d7a3d4b y 59c1975, playtest en ares)

Con `make KOF_SLOW_US=N`, la release escribe una línea `KOF SLOWX` por cada
fotograma que pasa de N µs, con su reparto (nativo, cargas de superposición,
páginas, sprites, vídeo, audio, espera), y una `KOF SLOWP` con las páginas
cuando un fotograma carga 8 o más. Ojo: el intervalo de un `frame_cb` al
siguiente lleva el vídeo, el audio y la espera del fotograma anterior más el
nativo de este, así que en `KOF LIVE` `cpu68k` es igual a `frame` e incluye
el vídeo.

- Picos de 47-87 ms en combate:
  - ráfagas de recargas de superposiciones nativas (8-19 cargas, 15-25 ms;
    el 85 % de las cargas son recargas), cosa del carril A;
  - ráfagas de páginas de la P ROM al cambiar de ronda (19-33 páginas, 22-43
    ms; el 62 % son recargas).
- Vídeo de 25-30 ms en los cambios de escena: copia (deshacer el registro)
  10-11 ms y build 14-18 ms. Son reescrituras masivas de la VRAM; la ruta
  por línea solo salió una vez. Queda para después (NEXT_STEPS).
- Arranque: el fotograma 133 tarda 236 ms (641 bloques de sprites en frío).
- Audio del attract: picos de 28 ms en `rsp_wait` (carril C).

### Caché de páginas de la P ROM (`nhw.c`, `rom_far`)

La P ROM son 1280 páginas de 4 KB. Simulación en sombra en la misma partida
(`make NHW_PAGE_SIM=1`, línea `KOF PAGESIM`), cargas totales por política y
número de páginas. FIFO con 128 da lo mismo que la caché real. El mínimo
obligatorio son 189 cargas.

| Política | 128 | 144 | 160 | 176 | 192 o más |
|---|---|---|---|---|---|
| FIFO | 585 | 304 | 233 | 213 | 189 |
| LRU | 559 | 315 | 194 | 189 | 189 |
| Reloj | 528 | 305 | 201 | 189 | 189 |

Hecho (lane-b cee5166): reloj en lugar de FIFO (el bit de referencia se pone
en cada acierto de `rom_ptr` y de `rom_far`), `p.blk` en LZ4 y las páginas
suben hasta 176 mientras la caché de sprites conserve 700 huecos
(`KOF_MIN_SLOTS`; cada hueco ocupa 1052 B). La release queda con 156 páginas
y 701 huecos. Las variantes check siguen con 128 o 129 páginas porque tienen
menos montón. Playtest de la release: 272 cargas de página frente a 431 y
597 con FIFO de 128 (dos pasadas instrumentadas sobre dev 59c1975); mediana
de `speed` 57,5 fps frente a 53,7-54,1. La comparación es aproximada: las
dos de antes llevaban la instrumentación y el playtest no repite el mismo
camino de partida (964 escrituras del latch frente a 1015 y 891).

Valorada y no hecha: una caché única para sprites y páginas (dos tipos de
entrada en los mismos huecos), para tener 176 páginas o más sin perder
huecos de sprites. Ahorraría unas 60 cargas de 0,86 ms por partida y no
compensa el riesgo de una divergencia silenciosa.

## Audio en los fotogramas sin imagen (`video_skip`)

El mezclador de libdragon pide la RSP con la lista highpri, que solo entra
entre comandos. `rsp_rects` era un único comando por imagen: calcula todos
los rectángulos en la RSP y espera dentro de `RDPQ_Send` cuando el RDP va
64 KB por detrás. C2 movió `audio_feed` a justo después de `tl_wait` (con la
RSP libre) en los fotogramas con imagen; en los que no la llevan, el
mezclador seguía esperando a que acabara `rsp_rects` del fotograma anterior.

- Esperar al RDP en el pase de color con un comando que se vuelve a ejecutar,
  en lugar de `rdpq_fence`: sin efecto en ares (pico de audio 30,04 frente a
  30,05 ms en el playtest); descartado.
- `rsp_rects` que se para solo cuando el envío esperaría al RDP: sin efecto en
  ares (`rsp_wait` igual ventana a ventana). En ares el RDP no le hace esperar;
  el tiempo es el cálculo de la propia RSP.
- `rsp_rects` que se para en cada envío al RDP cuando la lista highpri lo pide
  (o cuando el envío esperaría al RDP) y sigue desde ahí: playtest de la
  release con `KOF_SLOW_US=20000` (dev 75946a9), fotogramas sin imagen con más
  de 5 ms de audio 36 → 1, máximo 15,6 → 4,4 ms salvo uno de 12,7 en el
  arranque; `rsp_wait` de las ventanas 60-540 de 250-900 µs a 255. Los
  fotogramas con imagen no cambian. Coste: el estado del overlay pasa de 8 B
  a 3,3 KB (se copia en cada cambio de overlay) y la release pierde 8 KB de
  montón, 2 páginas de la P ROM (156 → 154).

## Imágenes con muchas escrituras de VRAM (cambios de escena)

Medido con la línea `KOF SLOWV` (`make KOF_SLOW_US=N`: cada imagen cuya
copia y construcción pasan de 10 ms, con su registro y el reparto) en el
playtest de la release. Ejemplo de un cambio de escena (neo_frame 5493, igual
en 1108, 1462, 1522 y 1843): 6568 escrituras de VRAM, 5734 en líneas
visibles, 1 de paleta, ninguna perdida.

- Antes: copy 10,9 ms = `log_lines` 4,7 + deshacer 4,0 + recorrido de
  `video_frame` buscando paleta y latch 2,2; build 17,3 ms = prep 0,6 + scb3
  8,3 + items 3,9 + sprites 3,1 + fix 1,4. Cada pasada por el registro (65 KB,
  8 veces la caché de datos) cuesta en ares unos 0,33 µs por entrada, por
  los fallos de caché, y había cinco: `log_lines`, deshacer, el recorrido de
  paleta y latch, y en `build_sprites` el recuento y el reparto en listas.
- `build_sprites` reconstruye todos los sprites en cada imagen, no solo lo
  que cambió. Las imágenes del arranque (neo_frame 133-277 y 384-528, sin
  ninguna escritura) tardan 39 ms en build (sprites 31,7, items 5,3).
- Hecho (exacto, mismas entradas y mismo orden): `nhw_frame_state` hace en
  una sola pasada hacia atrás `log_lines` (la línea como `(t * 10923) >> 19`
  − 24, exacto para t de 0 a 12 671), el deshacer, la primera y la última
  entrada que no es de VRAM (el recorrido de paleta y latch de `video_frame`
  solo mira ese tramo) y el recuento de las escrituras visibles por lista que
  `build_sprites` hacía en su propia pasada (`lspc_state_t.wcount`, dado solo
  si las líneas del registro no retroceden). Resultado en esas imágenes:
  copy 10,9 → 6,9 ms, scb3 8,3 → 5,7 ms, build 17,3 → 14,1 ms; en total
  unos 28 → 21 ms.
- Descartado: copiar la VRAM entera en vez de deshacer escritura a
  escritura. La imagen necesita la VRAM del principio del fotograma, que solo
  se tendría copiándola en cada fin de fotograma (lo que se quitó); el
  deshacer ya es una sola pasada.

### Los 8 KB de montón de `rsp_rects`

No son el estado de `rsp_rects` (3,3 KB más en la imagen de su DMEM, en
`.data`), sino el alineamiento de `.bss`: `runs` de `lspc.c` va alineado a
8 KB (la disposición fija de los estáticos de `lspc.c` en la caché de datos,
VIDEO.md), así que `.bss` empieza en un múltiplo de 8 KB y todo lo anterior
(texto, `.rodata`, `.data`, `.sdata`, `.sbss`) se redondea hacia arriba.
Antes del cambio quedaban unos 300 bytes hasta el siguiente múltiplo;
cualquier carril que añadiera eso habría perdido los mismos 8 KB. Para
recuperarlos habría que bajar unos 4,2 KB antes de `.bss` (con la release
actual) o usar el hueco: no se hace.

## Reparto de ciclos por instrucción (ares con reparto)

`/home/user/int-tools/ares-cprof` (fuera de git; README.txt): ares 146 con un
parche que, sin cambiar la emulación, carga cada ciclo de la CPU a la
instrucción que corre, en seis clases: instrucción (1), relleno de línea de la
caché de datos (40), write-back (40), relleno de la de instrucciones (48),
acierto de datos (1) y acceso no cacheado. `cprof.py` lo suma por función y
por instrucción entre dos fotogramas `KOF LIVE`. Es determinista: mide
diferencias de 0,1 ms que el bench no ve.

Combate 2 del bench (`KOF_BENCH_AUTO=1 KOF_BENCH_FRAMES=12300`, layout
ad3b3fe6, lane-b 8e4ec43; fotogramas 9840-12120, 3375 M ciclos, unos
1,48 M por fotograma):
- Por clase: relleno de icache 37,8 %, instrucción 32,1 %, relleno de
  dcache 13,7 %, write-back 7,7 %, acierto 7,4 %, no cacheado 1,2 %.
- Código generado `nf_*` 38,9 % (el 67 % de su tiempo es relleno de icache;
  `nf_006118` 3,75 %, `nf_00639A` 3,4 %), ayudantes `nat_*_bus` 17,1 %
  (`nat_w16_bus` 9,4 %, `nat_w32_bus` 2,2 %), `lspc_build_path` 9,0 %,
  `rdp_lspc_run` 3,7 %, `nhw_frame_state` 1,7 %.
- `nat_w16_bus`: 946 llamadas por fotograma, 754 de ellas escrituras de datos
  de VRAM, a unos 170 ciclos cada una: despacho unos 62 (marco de pila,
  `R.left`, decodificación de la dirección, ciclo en 64 bits), lectura de
  `old` 13,5 (el fallo de la línea de VRAM: el 17,8 % de las escrituras, el
  87 % van de una en una), store y avance 11, entrada de 10 bytes del
  registro unos 65 (38 de ellos fallos: 0,625 líneas nuevas por entrada).
- El registro (`make NHW_WSTAT=1`), por fotograma de combate: 858 escrituras
  de VRAM, 420 antes de la primera línea visible fuera del mapa fix, 8 al
  mapa fix antes de ella, 430 en líneas visibles; SCB1 358, SCB3 328, SCB4
  98, SCB2 31, fix 43; 28 de paleta.

- Hecho (exacto): en el modo in-place, las escrituras de VRAM anteriores a la
  primera línea visible (tiempo del registro < 1920, línea < 16) que no van
  al mapa fix ya no tienen entrada en el registro (`nhw_hot_t.pre_lim`, en
  la mitad del antiguo `pal_bank`: la estructura sigue en 56 bytes). Nadie
  las leía: `nhw_frame_state` no las deshace, la construcción volvía a
  escribir en `NEO.vram` el valor que ya tenía, y el reintento, que deshace
  todo el registro, llega al mismo estado dado. El camino lento (`wlog`)
  sigue la misma regla, así que el registro sale igual por los dos caminos.
  Son el 49 % de las escrituras del combate (420 de 858 por fotograma).
  Playtest de la release: mediana 62,65 → 63,05 fps; en el combate (3420 a
  8820) el mínimo de las ventanas pasa de 58,52 a 60,35 fps. Con el reparto
  de ciclos (mismo bench, combate 2; antes fotogramas 9840-12120, después
  9960-12120 por dónde caen los volcados), por fotograma: `nat_w16_bus`
  139,0 → 122,6 k ciclos (-175 µs), `nat_w32_bus` 32,3 → 30,1 k (-23 µs),
  `nhw_frame_state` 24,7 → 15,0 k (-103 µs). Reparto del combate de la
  release con P1 (3187 M ciclos): relleno de icache 38,7 %, instrucción
  32,7 %, relleno de dcache 13,0 %, write-back 6,8 %, acierto 7,5 %, no
  cacheado 1,3 %.

## Arranque e imágenes quietas

Playtest de la release (P1, md5 `2cc9982e`), ventanas de 60 fotogramas en
el arranque (fotogramas 120-540): 32-50 fps. Las razones (KOF SLOWX/SLOWV,
`make kof98-native-release KOF_SLOW_US=20000`):
- Cada imagen construida, unos 39 ms: `lspc_build_path` rehace 6778
  rectángulos (sprites 31,6 ms, items 5,3, fix 1,4) en imágenes sin ninguna
  escritura de vídeo. Con el salto de imágenes al máximo se construye 1 de
  cada 4.
- CPU del 68000: unos 20 ms por fotograma. Con el reparto de ciclos
  (fotogramas 120-540, 656 M ciclos), la mayor parte es E/S de la BIOS y
  del juego, no vídeo:
  - `nat_w8_bus_c` 18,2 %, `nat_r8_bus_c` 5,3 %, `nat_r8_glue` 4,1 %,
    `nhw_r8` 1,8 % y `upd4990a_bits` 1,6 %;
  - `read16` 12,8 % y `mr8` 8,7 %;
  - código de superposiciones en el montón unos 16 %, `nf_C11D94` 5,0 %
    y aPLib 6,0 %;
  - `lspc_build_path` 4,2 %.

  Es del carril A, tras el layout.
- Dos imágenes con unos 640 bloques de sprites nuevos (fotogramas ≈133 y
  ≈400), de 170 a 190 ms cada una.

Hecho (exacto): imágenes quietas (`kof_main.c` `still_ok`). La imagen sale
de cinco cosas: el estado al principio del fotograma (VRAM, paleta, cerrojo
del sistema y registro de modo), las escrituras del fotograma (todas van al
registro: VRAM, paleta, `LSPC_W_MODE` y las 8 salidas del cerrojo) y la fase
de la autoanimación (`aa_counter & 7`, o desactivada). Lo demás no se lee.

La imagen de un fotograma es la última construida cuando se cumplen todas
estas condiciones:
- el fotograma de esa imagen no escribió nada en el vídeo: sin entradas en
  el registro, sin escrituras sin entrada (las anteriores a la primera línea
  de P1: `nhw_hot_t.pre_w`) y sin pérdidas;
- tampoco escribió nada ninguno de los fotogramas posteriores;
- la fase de la autoanimación es la misma;
- el modo DEBUG está apagado (su texto cambia).

Esa imagen no se construye: se trata como una saltada y la pantalla
conserva la anterior. `nhw_hot_t` sigue en 56 bytes: `nw` y `wmax` pasan a
16 bits (`MAX_WRITES` es 8192) y dejan sitio a `pre_w`.

Las ROM de comprobación la construyen igualmente y comparan su CRC con el de
la última imagen quieta (`KOF LIVE video still_checks/still_bad`).

| Ventana (fotograma final) | 120 | 180 | 240 | 300 | 360 | 420 | 480 | 540 |
|---|---|---|---|---|---|---|---|---|
| Playtest, P1 (fps) | 41,8 | 32,0 | 34,5 | 46,5 | 49,8 | 35,5 | 34,2 | 43,2 |
| Playtest, imágenes quietas | 42,4 | 47,9 | 65,4 | 64,0 | 54,8 | 41,8 | 63,6 | 66,5 |

Las que siguen lentas (120, 180, 420) son la CPU del 68000 y las dos
imágenes de bloques nuevos.

Bench (sin entradas, ares estándar), P1 → imágenes quietas:
- arranque 120-540: mediana 38,5 → 59,6 fps, mínimo 32,0 → 40,8;
- combate 2 (9840-12120): mínimo 60,06 → 60,95, mediana 63,27 → 62,75, CPU
  14 068 → 14 001 µs, vídeo 8080 → 8079 µs.

En el combate no cambia nada: todos sus fotogramas escriben en el vídeo.
Las funciones calientes siguen en sus direcciones del layout:
`nat_w16_bus` crece 8 bytes y `nat_w32_bus` 16.

Underruns de música antes del combate (fotogramas 600, 960, 1920 y 2160 del
playtest): cada uno coincide con el arranque de una canción y siempre son 2.
- `ring_start` deja el anillo de Opus vacío, así que la primera lectura del
  mezclador decodifica en el sitio, y eso se cuenta como underrun.
- No hay hueco audible: las muestras son las mismas y la AI tiene 4
  búferes.
- No tienen que ver con cargas de página o de superposición.
- Carril C (dev b6b2b93): la decodificación del arranque de canción se
  cuenta aparte (`music_starts`).

ares cuenta un tick por instrucción de la CPU; las cifras de hardware real
saldrán de los cartuchos de medición (`MISTER_BENCH.md`,
`HARDWARE_VALIDATION.md`).

### R2: esperas de la BIOS y bloques de la primera imagen

Tres cambios en el arranque, exactos frente a MAME (`check_native` de
`chain_live` y `chain_live7300`: EQUAL BY FRAME, con y sin `NAT_HAND_DIFF=1`
`NAT_HAND_FUZZ=3`, y el reset del perro guardián en el mismo fotograma):
- Espera del TP del calendario en 0xc11d94 (fotogramas 131-276 y 381-497,
  unas 3000 vueltas por fotograma): función a mano (`nat_hand.h`). Las
  vueltas que leerían el mismo byte de 0x320001 se quitan de una vez
  (`nat_nhw.c nat_tp_skip`): antes del siguiente vencimiento del uPD4990A
  (`upd4990a_bits_until`) y del siguiente cambio de los mandos (host:
  `nat_read_until`), con el sondeo de interrupciones en su sitio. Quedan como
  las deja la última vuelta: el perro guardián en su patada, los campos de
  acceso de R y `nhw_cyc`/`nhw_seen` en su lectura, y el volcado de E/S
  recibe los dos accesos de cada vuelta. En `chain_live`: 726 434 vueltas
  quitadas. `NAT_HAND_DIFF` no compara esta función (sus 4 llamadas pasan
  por el intérprete exacto) ni le da estados al azar (leería el calendario y
  los mandos de verdad).
- Bucle de retardo del cartucho en 0x00b434 (`subq.l #1,d0` / `bcc`, hasta
  el reset del perro guardián): `native68k.py idle_skip` quita las vueltas
  que el contador de ciclos y D0 permiten, con D0 y los flags de la última.
- Los 641 bloques de sprites de la primera imagen de la BIOS (la prueba de
  VRAM), los mismos en los fotogramas 133 y 385: `tools/boot_blocks.sh` los
  saca en el build de la ROM (el código nativo en el host hasta la primera
  interrupción y `lspc.c` sobre esa VRAM; iguales a los de la captura de
  MAME), a `build/native/boot_blocks.h`, fuera de git, con md5
  `BOOT_BLOCKS_MD5`. `kof_main.c` los decodifica antes de arrancar el 68000
  (150,6 ms) y `spr_cache.c` los retiene hasta que, tras el reset, una imagen
  vuelve a usarlos, o hasta que una imagen no tenga otro hueco.

Tiempo en ares desde el primer fotograma hasta el fotograma 600 (título en
pantalla en ambos), suma de las ventanas de KOF LIVE, compilados sin
layout (`NAT_LAYOUT=`): antes 10,22 s; después 8,43 s + 0,15 s de la
precarga = 8,58 s. El layout (`hot_layout.ld`) se rehízo para este código
con `tools/icache_layout.sh` (`same` correcto): réplica de m1, combate
mínimo 62,67 fps (ventana 4260), 0 ventanas por debajo de 59,5, mediana
66,83; bench NAT 14,0 ms (antes, sobre d42c329: 61,43 / 0 / 66,98 y 13,9).

### Salto de imágenes de la release (r1d)

Al principio, r1d no saltaba imágenes (`KOF_FULL_RATE=1`). Medido con la
réplica de m1 sobre dev 3d35f0d (velocidad en % de 59,19 Hz):
- combate: mínimo 40,9 fps (69,1 %, ventana 4260) y mediana 49,7 (83,96 %);
- 83 de 84 ventanas por debajo.

El usuario eligió saltar como máximo una imagen seguida:
`kof98-native-release` compila con `KOF_MAX_SKIP=1`. Los contadores
`win_dist`, `ov_dist` y `bn_dist` tienen siempre 4 entradas, por dos motivos:
el layout los coloca con su tamaño, y la línea SKIPS del panel imprime cuatro.

Réplica de m1 con `KOF_MAX_SKIP=1`. Código: lane-a 9052668 (+1 de 0x3c0006 y
layout nuevo), fusionado en lane-b. Ejecución en ares hasta el fotograma
8400. Latch: 664 escrituras, iguales a las de la réplica FULL_RATE.

| Tramo | Mínimo por ventana | Mediana | Ventanas por debajo de 59,19 | Imágenes construidas |
|---|---|---|---|---|
| Combate (3420-8400) | 56,97 fps, 96,26 % (ventana 4260) | 65,84 fps, 111,24 % | 1 de 83 | 2857 de 4980 fotogramas, 57,37 % |
| Todo | 31,60 fps, 53,39 % (ventana 120, arranque) | 65,84 fps | 6 de 140 | 5026 de 8400, 59,83 % |

r1e (dev 003ce35 con lane-a a610850), `KOF_MAX_SKIP=1`, réplicas en ares:

| Réplica | Mínimo por ventana | Mediana | Ventanas por debajo de 59,19 | Imágenes construidas |
|---|---|---|---|---|
| m1, combate (3420-8400) | 59,21 fps, 100,04 % (ventana 4260) | 66,74 fps, 112,76 % | 0 de 83 | 3210 de 4980 fotogramas, 64,46 % |
| `chain_vsall`, combate (1560-7980) | 60,26 fps, 101,82 % (ventana 4980) | 66,90 fps, 113,03 % | 0 de 107 | 4830 de 6420, 75,23 % |
| m1, todo | 25,78 fps (ventana 120, arranque) | 66,50 fps | 5 de 140 | 65,23 % |
| `chain_vsall`, todo | 25,76 fps (ventana 120) | 66,88 fps | 5 de 134 | 74,14 % |

## Color en la CPU en el playtest y réplicas del playtest

Playtest 1 de la release de dev 9d7b49e con imágenes quietas (md5
`6a963db9`): mínimo de combate de 49,7 fps. El color pasó a la CPU (unos
15,8 ms de envío más 2,2 de color por imagen) en 62 de las 147 ventanas,
desde el fotograma 2160. El playtest 2 de la misma ROM no lo hizo (mínimo
59,85). En la check playv, `cpu_colour` sale 0, y el carril A2 vio que las
escrituras de paleta son iguales byte a byte antes y después de P2. La
causa es el contenido.

Réplicas (exactas): `make kof98-native.z64 KOF_REPLAY=<ares.log>` toma las
entradas de las líneas KOF PAD de ese playtest en sus fotogramas
(`tools/replay_pads.py`, en `read_pads`). El uPD4990A ya arranca con la
fecha fija de `rom:/calendar.bin` y avanza con el tiempo emulado. Con los
pads de m1, las líneas KOF LATCH (fotograma y byte del comando de sonido)
salen iguales a las de m1 hasta el último pad registrado (fotograma 6284:
el log se corta en `KOF_PAD_LOG_MAX`=400). Las de dos réplicas son
idénticas. Opciones:
- `make KOF_PAD_LOG_MAX=n` registra las n primeras entradas;
- `KOF_REPLAY_HASH=1` añade un hash de la RAM del 68000 cada 600
  fotogramas, que cuesta unos 9,5 ms en su fotograma: no se usa en las
  réplicas que miden la velocidad;
- `KOF_COLOUR_STAT=1` explica cada imagen que va a la CPU;
- `KOF_REPLAY=build/cap/<captura>/inputs.txt` toma los mandos de una
  captura de MAME. Cada puerto lee lo mismo que en su
  `kof98-native-check`: la línea del fotograma F va al fotograma F − 2 de
  `read_pads` (detalle en `tools/replay_pads.py`).

Medida con `KOF_COLOUR_STAT`: 982 imágenes a la CPU, todas por ids (bandas
1, sin escrituras de paleta durante la imagen). Necesitan de 642 a 744
colores distintos de 64-65 paletas, frente al límite de 640.

Arreglo (exacto): la tabla de la RSP guarda 3 bytes por id (rojo, verde,
azul), y caben 853 ids en los mismos 2560 bytes de DMEM.
- La dirección es 3·id = (pen · 0xC000) >> 16 (`vmudl`) más la tabla
  (`vadd`). El TLUT sigue siendo (id << 2) | 1.
- El `llv` de 4 bytes lee el rojo del id siguiente; un `vor` por vector
  pone el alfa 0xff en su lugar.
- `tools/gen_rsp_colour.py` coloca los `vmudl`, `vor` y la DMA de entrada en
  huecos libres.
- En RDRAM, cada banda sigue ocupando 2560 bytes: mismo heap y mismos
  estáticos.

Réplica de m1 sin hash ni estadísticas (md5 `686a7069`), ventanas de combate
3420-8820:

| | Color a la CPU | Mínimo (ventana) | Ventanas < 59,5 | Mediana | Underruns |
|---|---|---|---|---|---|
| Tabla de 4 bytes (con estadísticas) | 982 imágenes | 48,81 (4080) | 51 | — | 0 |
| Tabla de 3 bytes | 0 | 59,32 (4260) | 1 | 63,76 | 0 |

En la ventana 4260 se construye 1 de cada 4 imágenes de principio a fin.
Su reparto, frente a la mediana del combate:
- `cpu68k` 15 798 µs (14 105);
- `video_cpu` 8410 (7627);
- `rsp_rdp` 6122 (5774);
- audio 1871 (1852).

Lo que falta es CPU del 68000, por contenido: hay más objetos en pantalla
(carril A2, con cprof sobre esta réplica).

### Réplica de `chain_vsall` (cobertura del criterio)

Release de dev 60b8357 con los mandos de la captura
(`make kof98-native.z64 KOF_REPLAY=build/cap/chain_vsall/inputs.txt`, md5
`30b75acf`, romfs `KOFROMFS 04e382e6… files=112`), en ares estándar con
`tools/playtest_kof98_ares.py` (sus teclas no cuentan con la réplica).
`chain_vsall` son los 8000 primeros fotogramas de la pasada `tr_cov_vsall1`:
- moneda de los dos jugadores;
- selección versus;
- dos combates: Kyo, Benimaru y Daimon contra Kyo, Terry y Andy.

No son todos los personajes: los 38 están en la pasada entera, de
492 707 fotogramas.

**La réplica es exacta.** Las 276 escrituras del latch de sonido antes del
fotograma 8000 tienen el mismo fotograma y el mismo byte que en MAME (el
ciclo de cada `IOW 0x320000` de `debug.log`, contando el reinicio del
perro guardián del fotograma 291).

Ventanas de 60 fotogramas hasta el 7980:

| Tramo | Ventanas | Mínimo (ventana) | Mediana | < 59,5 | Saltadas por ventana (mín/mediana/máx) | Underruns |
|---|---|---|---|---|---|---|
| Arranque (60-540: BIOS y reinicio del perro guardián) | 9 | 42,23 (120) | 53,87 | 6 | 15/30/45 | 0 |
| Menús y selección (600-1500) | 16 | 59,90 (1260) | 68,17 | 0 | 17/25/35 | 7 (600: 3, 660: 2, 1260: 2) |
| Combate (1560-7980, desde el READY de la imagen 1500) | 108 | 62,64 (7080) | 66,08 | 0 | 16/31/39 | 1 (1620) |

- El arranque va como el de la réplica de m1, con el mismo latch hasta el
  fotograma 549 (en m1, 43,75 en la 120 y 50,05 en la 420).
- La ventana 1260 es la pantalla VS: 47 cargas de página y un fotograma de
  51 ms.
- El underrun de la 1620 está en la entrada del primer asalto, con 6 cargas
  de página y un pico de audio de 5779 µs en un fotograma. En m1 hay uno
  igual en la 2160, antes de la ventana 3420 del criterio.
  Es una espera al empezar la canción del asalto, no un underrun (sección
  siguiente).

Fotogramas por segundo / imágenes saltadas, por ventana:

```
60:82.8/20 120:42.2/42 180:51.7/32 240:65.0/15 300:53.9/32 360:55.2/24 420:50.0/45 480:65.0/17 540:52.3/30 600:72.0/25
660:67.4/29 720:70.5/17 780:68.9/21 840:70.4/23 900:69.9/25 960:67.7/21 1020:70.5/22 1080:67.8/27 1140:64.1/34 1200:65.6/33
1260:59.9/35 1320:68.5/25 1380:68.6/21 1440:67.1/28 1500:63.7/33 1560:63.2/35 1620:63.5/36 1680:66.2/29 1740:65.6/27 1800:66.3/28
1860:66.7/32 1920:66.3/32 1980:66.2/28 2040:65.7/27 2100:65.4/25 2160:66.7/31 2220:66.1/29 2280:67.0/30 2340:66.6/30 2400:64.5/28
2460:65.7/28 2520:65.0/27 2580:67.2/29 2640:64.7/34 2700:64.9/34 2760:66.5/27 2820:65.2/24 2880:66.1/26 2940:62.8/36 3000:66.6/29
3060:67.3/32 3120:68.0/30 3180:66.2/30 3240:67.0/26 3300:64.5/23 3360:66.1/25 3420:64.9/32 3480:68.4/32 3540:66.9/28 3600:66.1/27
3660:66.7/31 3720:63.6/38 3780:67.3/33 3840:66.9/31 3900:68.5/32 3960:63.5/35 4020:65.8/28 4080:65.7/25 4140:68.1/32 4200:64.7/32
4260:68.6/33 4320:66.9/31 4380:68.7/33 4440:65.0/31 4500:68.5/33 4560:67.1/28 4620:66.4/27 4680:66.5/25 4740:66.9/33 4800:66.2/27
4860:65.9/29 4920:66.0/28 4980:66.9/31 5040:68.8/22 5100:68.2/16 5160:67.0/22 5220:66.8/25 5280:66.0/26 5340:63.8/34 5400:63.2/33
5460:64.8/34 5520:68.4/32 5580:67.5/32 5640:65.9/32 5700:65.6/31 5760:66.9/29 5820:67.7/30 5880:67.3/29 5940:66.8/34 6000:63.7/33
6060:66.3/32 6120:67.2/30 6180:68.1/33 6240:66.7/30 6300:69.0/31 6360:66.7/32 6420:67.3/31 6480:64.2/34 6540:66.0/30 6600:67.8/30
6660:68.4/32 6720:66.1/35 6780:65.0/32 6840:66.0/30 6900:66.5/28 6960:65.4/28 7020:62.9/37 7080:62.6/39 7140:63.6/34 7200:65.3/33
7260:64.2/33 7320:65.9/33 7380:65.9/32 7440:64.3/32 7500:63.8/38 7560:63.3/33 7620:65.1/32 7680:64.6/32 7740:63.9/34 7800:63.1/35
7860:63.7/33 7920:65.0/32 7980:64.0/32
```

### Esperas al empezar una canción

Traza por fotograma (`make KOF_AUDIO_TRACE=1`: líneas `KOF ATRACE` de
`kof_audio.c` en cada `ring_start`, en los 6 feeds siguientes y en cada
decodificación que espera una lectura del mixer), sobre la misma réplica de
`chain_vsall`:
- Un búfer del AI son 952 muestras a 24 kHz. El mixer pide al anillo de la
  música 650 muestras a 16 kHz en la primera lectura de una canción y 636
  en las siguientes. Un frame Opus da 384.
- `ring_start` deja el anillo vacío. La decodificación anticipada añade un
  frame por feed (en la cola de `kof_audio_frame`).
- En los 1-2 feeds tras el arranque, una lectura pide más de lo que hay y
  decodifica en el sitio: 1,9-2,2 ms por frame, y 2,8-3,2 ms el primero de
  la canción. Si el AI pide 2 búferes en el mismo feed (fotograma 593:
  1286 muestras con el anillo vacío), son 3 esperas.
- En `chain_vsall` suenan 6 canciones, y todas las esperas caen a 2 feeds o
  menos de un `ring_start`:
  - m21 (548) y m22 (591): fotograma 593;
  - m28 (616) y m23 (648): 649;
  - m53 (1249): 1250-1251;
  - m30 (1581): ventana 1620.
- Las cargas de página coinciden porque las canciones empiezan en los
  cambios de escena.
- El AI no se para nunca después del arranque: los 4 búferes libres solo se
  ven en los fotogramas 0 y 132.
- El número de esperas cambia entre ejecuciones (en la réplica con traza, 0
  en la 1620): depende de cuándo libera el AI un búfer respecto al feed.

Desde ahora, `KOF SOUND` separa:
- `music_start_waits`: las esperas de una canción nueva hasta que una
  lectura se sirve sin decodificar;
- `music_underruns`: las de después, con la canción en marcha (la
  decodificación anticipada se quedó atrás);
- `ai_dry`: los feeds que encuentran el AI parado, con el bit de ocupado
  de su registro de estado a 0. El AI sigue parado hasta que un feed le
  escribe un búfer, así que todo hueco del sonido se ve en el feed
  siguiente.

El criterio (PLAN_NATIVO) pide `ai_dry` 0 y `music_underruns` 0, y las
esperas salen siempre en el informe.

Réplicas con los contadores (release de dev 8728453, ares estándar; heap
`heap_total` 3 603 144 y estáticos `static` 4 718 904, los mismos que la
réplica anterior de `chain_vsall`):

| Réplica | Tramo | Mínimo (ventana) | Mediana | < 59,5 | `music_underruns` | `music_start_waits` | `ai_dry` |
|---|---|---|---|---|---|---|---|
| `chain_vsall` (md5 `d71bc273`, latch 276/276 igual a MAME) | arranque 60-540 | 43,73 (120) | 53,79 | 6 | 0 | 0 | 1 (ventana 180, antes de la primera canción) |
| | menús 600-1500 | 59,46 (1260) | 68,30 | 1 | 0 | 6 | 0 |
| | combate 1560-7980 | 62,47 (1560) | 66,25 | 0 | 0 | 1 (1620) | 0 |
| m1 (md5 `c5c6e866`) | arranque 60-540 | 43,75 (120) | 52,86 | 6 | 0 | 0 | 1 (180) |
| | menús 600-3360 | 60,05 (2160) | 64,59 | 0 | 0 | 5 | 0 |
| | combate 3420-8820 | 59,64 (4260) | 63,91 | 0 | 0 | 0 | 0 |

La ventana 1260 de `chain_vsall` (pantalla VS, 47 cargas de página) queda
esta vez en 59,46 y en la anterior en 59,90. Es un menú: el criterio de fps
mide el combate.

## Orden del código y de los datos para las cachés del VR4300

La CPU de la N64 tiene 16 KB de caché de instrucciones (directa, líneas de
32 bytes) y 8 KB de caché de datos (directa, 512 líneas de 16 bytes). La
réplica limpia de m1 (combate 3420-8820, ares estándar) cambia varios fps
según dónde caigan el texto y los datos:

| Build | `.rodata` mod 8 KB | Mínimo (ventana) | < 59,5 | Mediana |
|---|---|---|---|---|
| Orden ad3b3fe6 (LR2) | 0x1578 | 59,57 (4260) | 0 | 64,43 |
| + 0xAD6C a mano (LRa2) | 0x1db8 | 59,17 (4260) | 1 | 64,51 |
| + `.text` para la caché de instrucciones, a mano (LRl2) | 0x1fb8 | 62,57 (4740) | 0 | 66,18 |
| 538391c, el mismo orden de `.text` | 0x0a08 | 54,97 (4260) | 6 | 63,46 |
| 538391c con 0x15b0 bytes de relleno (`.rodata` en 0x1fb8) | 0x1fb8 | 59,8 | 0 | — |
| Datos en el desplazamiento 0 de sus 8 KB | 0 | 57,24 (5160) | 2 | — |
| `doff` con todos los datos de kof_main fuera | 0x13d0 | 60,70 (5160) | 0 | 65,84 |
| `doff` solo sin los datos distintos entre variantes | 0x1370 | 62,88 (4260) | 0 | 67,16 |
| Final (código con vs2p y vs2p_fp) | 0x1370 | 61,43 (5160) | 0 | 66,98 |

La caída de 538391c era de la caché de datos. El perfil de ares-cprof de la
ventana 4260 pasa de 2408 a 3479 µs por fotograma en llenados de datos y de
1281 a 1979 en write-backs (`nat_w16_bus`, 289 → 860; 0x639A, 14 → 655),
con el mismo texto. `.rodata` y `.data` se movían módulo 8 KB con la
longitud de `.text`, que es distinta en la release, la réplica y el bench.

`tools/icache_layout.sh` (CPU.md §10) coloca ahora las dos cosas:
- `.text`, a partir de trazas de líneas sin orden;
- `.rodata` y `.data`, alineados a 8 KB más un desplazamiento. `doff` lo
  elige con trazas de datos de ares-cprof (`ARES_CPROF_DTRACE`), simuladas
  con `tools/icache/ic.c dsim` como la caché de datos de ares (verificado:
  333 718 llenados y 180 298 write-backs, los mismos que ares-cprof en la
  ventana 40-41 s del bench).

Las secciones que no son iguales en las tres variantes (el código y los
datos de `kof_main`) van detrás de todo, de modo que el texto y los datos
quedan en la misma dirección (los datos, módulo 8 KB) en la release, la
réplica y el bench (`icache_layout.py same`).

Resultado final (`hot_layout.ld` e1d54dd3, `--rodata-off 0x1370 --data-off
0x2c0`):
- llenados más write-backs de datos en las dos ventanas: 748 837 → 730 808;
- llenados de instrucciones: bench 380 487 y réplica 483 182, con 12 520
  bytes de huecos vacíos;
- 142 páginas de la P ROM (`KOF MEM pages` 581 640) y 1491 cargas de página
  en la réplica;
- réplica de m1 (md5 `2530e6c6`): mínimo de combate 61,43 (5160), ninguna
  ventana por debajo de 59,5, mediana 66,98;
- bench (md5 `cc02a320`): `BENCHSUM NAT` 13,9, frente a 14,0 de LB (257a009).

## MAX_SKIP=1

`KOF_MAX_SKIP` vale 1 por omisión (decisión del usuario tras medir la réplica
de m1: al menos 30 imágenes por segundo). Objetivo: todas las ventanas de
combate de las réplicas de m1 (fotogramas 3420-8820) y de `chain_vsall` al
100 % de velocidad. Medido en ares con la réplica (`make KOF_REPLAY=...`),
con el layout de 9052668 y MAX_SKIP=1: en m1, mínimo 94,3 % (ventana 4260),
93 % de las ventanas al 100 %. Las causas se buscaron con ares-cprof (reparto
por función e instrucción) y trazas de datos (`ARES_CPROF_DTRACE`, simuladas
con la caché de datos de ares). Cambios, todos exactos (la imagen no cambia):
- La medida del RSP y el RDP (`rsp_rdp` de KOF LIVE): la CPU esperaba a una
  imagen de cada 8, un 2 % del tiempo de combate (`__rsp_check_assert` y
  `rspq_syncpoint_wait`). Solo con la superposición DEBUG o con
  `make KOF_RSP_MEASURE=1`; si no, `rsp_rdp=0/0`. Ventana 4260: +1,0.
- Datos de lspc en la caché de datos: el enlace del nativo deja las secciones
  `.bss.0lspcNN` en el orden inverso del objeto (no hay `--sort-section`), así
  que los arrays de relleno de lspc.c (`pad01`...) no hacían lo que dice su
  comentario. Los escalares
  (`nruns`, `nfw`...) caían en las líneas de la pila principal: en la ventana
  4260, 51 600 rellenos por segundo entre 0x803b9810 y 0x807ff810 (el 13 % de
  todos los de la caché de datos). `icache_layout.py` (`write_data`) pone ahora
  las `.bss.0lspc*` juntas y en orden de NN: cada array y los escalares quedan
  donde dice lspc.c. Ventana 4260: +3,4.
- Páginas de la P ROM: se descomprimen directamente en su hueco (antes en
  `page_tmp` y una copia de 4 KB); el decodificador puede escribir 8 bytes
  más allá, que son los primeros del hueco siguiente (se guardan y se ponen
  otra vez) o los 16 que se reservan tras el último.
- Tablas que lspc vuelve a llenar en cada imagen (`open_run`, `whead`,
  `last_item`, `item_count`, `act_pos`, `ondiff`, `wcut`, `cut`, `edge`):
  `tclear` marca antes sus líneas enteras con CACHE Create Dirty Exclusive
  (0x0d), sin leerlas de la RAM (unos 23 000 rellenos por segundo de combate).
- `tools/icache_layout.sh` traza también la ventana 5101-5160 de m1, la más
  lenta con MAX_SKIP=1.

Comprobado: `make check` del host 39/39; `kof98-native-check.z64` con
`chain_playv` y las imágenes de MAME (3600-7999): 10 588/10 588 IRQ con
ciclos, RAM, VRAM, paleta y latch iguales, 4406/4406 imágenes, 779 cargas de
página.

Resultado con el layout nuevo (réplicas en ares):
- m1, combate: 91 ventanas, mediana 112,8 %, 99 % de ellas al 100 %; la 4260,
  al 100 %. Queda por debajo la 5160 (97,7 %; 99,5 % y 100,8 % en otras
  pasadas o layouts).
- `chain_vsall`: todas las ventanas desde la 1320 al 100 % o más. Queda la
  1260 (89,7 %; 96,3 % con el layout anterior), con 47 cargas de página: es
  la carga antes del combate (READY en el fotograma 1500 de la captura).

Las dos ventanas que quedan son cambios de escena, no combate continuo. En
m1 5160 (`KOF_SLOW_US=25000`, sin layout): fotogramas de 26 a 45 ms con
5500-5740 escrituras de VRAM (copia y deshacer del registro 6-8 ms,
construcción 10-14 ms) y cargas repetidas de superposiciones del nativo
(fotograma 5150: 15 cargas, 12 de ellas de grupos ya cargados antes, 10,8 ms).
Con MAX_SKIP=1 la deuda se corta en 2 fotogramas, así que un fotograma así
pierde tiempo para siempre. Pendiente: las ventanas de superposiciones
(perfil `HOT=1 tools/gen_native.sh`) y las imágenes con muchas escrituras.
La velocidad de una ventana varía entre layouts y pasadas (en la 4260, de
99,2 a 100,1 con el mismo código).

## Pulstar: fuente canónica, layout y banco de la fase 1 (carril B, 2026-12-18/19)

Fuente canónica: `tools/gen_traces.sh` sobre `tools/native_traces_pulstar.txt` (16 capturas; `chain_game_s6a`
pendiente porque su ejecución pasa de 1 h) y `HOT=1 HOT_MIN=0.05 tools/gen_native.sh`. El resultado es
`build/native/pulstar_native.c`, md5 `09d70de351ab83b5fac3c80c64a6f3a6`:
- 1599 funciones y 37 928 instrucciones;
- 419 calientes residentes y 514 grupos de superposición (553 cargas en las 16 capturas, como máximo 7 por
  interrupción);
- las 16 capturas dan EQUAL BY FRAME.

Layout de I-cache (`tools/icache_layout_game.sh`, ventanas 2340-2400 y 3120-3180 de la réplica de `chain_play_s1`,
con `KOF_LAYOUT_WINDOWS="2340:2400:800 3120:3180:1000"` porque ares ya no llegaba en 420/520 s):
- `same` da el mismo .text en las tres builds (solo faltan las secciones ausentes);
- los 540 avisos son .sdata/.sbss, que la etapa 1 no coloca.

Medida emparejada en ares (réplica de `chain_play_s1`, 600 s, 108 ventanas KOF LIVE de 60 fotogramas desde la 1200):

| | sin layout | con layout | diferencia |
|---|---|---|---|
| fotograma | 25 685 µs | 24 678 µs | −1007 (mediana −1063) |
| `cpu68k` | 17 350 µs | 16 776 µs | −574 |
| `video_cpu` | 7953 µs | 7514 µs | −439 |

Se integra: el layout va por omisión (Makefile `GAME_LAYOUT`).

Banco común (`docs/FLUJO.md`): fotogramas 6000-9000 de la réplica de `chain_play_s1` con layout. El perfil
ares-cprof (dumps 158-241) da 27,7 ms de CPU por fotograma; RSP y RDP corren aparte. Por subsistema:

| Parte | ms/fotograma | Mayores |
|---|---|---|
| 68000 nativo y bus | 11,0 | `nh_vrun` 3,5 (copias a VRAM 0x9e02e/0x9e952; fallos de D-cache en la RAM de trabajo, la VRAM y el registro); `nf_*` con la I-cache como mayor coste (p. ej. `nf_00C40E`: 0,25 de rellenos de I-cache frente a 0,10 de instrucciones) |
| Vídeo (carril A) | 8,6 | `lspc_build_path` 3,2, `nhw_frame_state` 2,0, `rdp_lspc_run` 0,85, `frame_cb` 0,6 |
| Planificador | 3,5 | `win_run` 2,35 (≈840 tramos por fotograma, ≈280 instrucciones cada uno), `slice_rest` 0,6 |
| Z80, YM2610 y audio | 3,5 | `ym2610_generate_ev_block` 0,75, `z80_exec` 0,7 |

Por qué hay tantos tramos (`SCHED_COUNT`, `build/schedcount.log`, por fotograma):
- la línea (`T_LINE`) dispara 264 veces;
- el temporizador 1 del uPD4990A (la salida TP, 8192 cambios por segundo) dispara ≈138 veces.

Cada disparo cierra un tramo de MAME. Con el Z80 diferido solo hacen falta para repetir la ventana si el Z80 aborta.

Probado y descartado:
- `nh_vbatch` noinline, para que el bucle de copia no guarde sus campos en la pila: en ares, sin layout en las dos
  ROM, `cpu68k` +1366 µs de media (88 ventanas). La colocación del código manda más que el cambio, y la función
  nueva queda fuera del layout. Revertido.
- Una comparación justa de un cambio de código necesita el layout regenerado para cada variante, o el tiempo propio
  de la función en ares-cprof.

Sugerencia para el carril A: en el registro de VRAM sin `NHW_LIVE` (`NHW_VRAM_RUN`, `nhw_vram_data_w`) se apuntan
también las escrituras que no cambian la palabra. Quitarlas no cambiaría el contenido de la VRAM en ningún punto:
la entrada se aplica y se deshace como algo que no hace nada. Habría que comprobar que nada más lee el registro
(`pre_w` ya lo cubre). Con eso `nhw_frame_state` y la construcción procesarían menos entradas.

### Modo producto (KOF_LIVE=1 KOF_NSCHED=1, por omisión desde dd3d1fc)

Todo lo anterior de esta sección se midió en el modo por defecto de entonces: neo_sched con tramos y registro de VRAM.
En modo producto `win_run` no existe (nsched no usa tramos).

Layout de I-cache regenerado en modo producto: `build/native/pulstar_layout.ld`, con el mismo .text en release,
replay y diag.

ROM release de vista previa: `build/release/pulstar-34921c4-release.z64` (md5 `d7153c8a…`). En ares, la atracción
va a 59,20 fps: fotograma de 16,7-16,9 ms de media, 20,6 de máximo.

Fotogramas lentos de la réplica de `chain_play_s1` (ROM con `KOF_SLOW_US=40000`, que registra los fotogramas de más
de 40 ms):
- 8276 y 8277: 56 y 73 ms, de ellos `cpu` 50 y 54 ms;
- 3043: 455 ms, con `cpu` 445;
- 3293-3295: 92-135 ms;
- 91: 210 ms, en el arranque.

En ninguno hay superposiciones (`natovl` 0) ni páginas de la P ROM que lo expliquen (≤1), y el intérprete apenas
corre (`interp` ≤ 58 instrucciones). Es código del 68000 nativo, o lo que nsched corre dentro de `cpu`.

En MAME, 0x101008 avanza en todos los IRQ 8268-8290 de `chain_play_s1`, así que en esas IRQ no hay ralentización
del original. Falta relacionar la numeración de fotogramas del port con las IRQ de la captura.

Pendiente: perfil por función de esos fotogramas, con ares-cprof a partir de un estado guardado cerca de cada uno.

### Carril A en modo producto (banco fase 1, cuadros 6000-9000, por cuadro con `KOF_SLOW_US=16670`, `GAME_LAYOUT=`)

ares es determinista: la misma ROM da los mismos tiempos. Pero sin layout, mover el código cambia los fallos de
I-cache, así que diferencias de ±0,2 ms en la mediana pueden deberse a la colocación y no al cambio.

| Cambio | p50 | p90 | peor | Notas |
|---|---|---|---|---|
| antes de d4e2aa9 | 24 545 | 39 296 | 77 841 (8276) | |
| d4e2aa9: TLUT propia de las bandas | 24 412 | 36 719 | 78 451 | la primera banda esperaba ~1,7 ms al pase de color anterior |
| 1d5eadd: locales sin inicialización por patrón | 24 237 | 36 272 | 81 771 | `build` 5016 → 4859 µs de mediana |
| `KOF_RECTS_JOBS=1` (item_lines en la RSP) | 24 543 | 37 437 | 98 980 | vídeo en CPU −0,7 ms, pero la CPU espera a la RSP: descartado |
| bandas de la guarda por registro a partir de la 2.ª (`LIVE_BANDS_LOG` 2, `PIECES_MAX_LINES` 3) | 24 471 | 37 483 | 66 874 (6210) | 2900-3400: peor 455 976 → 106 304 µs |

Cuadros 2900-3400 con otros umbrales (`LIVE_BANDS_LOG`/`PIECES_MAX_LINES`), peor cuadro: 4/6 123 ms, 6/6 165 ms,
8/8 206 ms. Arranque (réplica hasta 3400, cuadros de más de 40 ms): suma de 50,8 s a 14,0 s; el 3042, de 484 a 78 ms.

### Perfil por función del banco de la fase 1 en modo producto

Cómo se midió:
- ROM de réplica de `chain_play_s1` en modo producto, sin layout (`GAME_LAYOUT=`).
- Estado guardado de ares en el campo 11250 (fotograma ~5820).
- ares-cprof con `ARES_CPROF_EVERY=5000`, volcados 0-15: 75 s de N64, unos 3000 fotogramas (6100-9000).
- El resumen queda en `build/meas/pk/func_bench.txt`; el volcado se borra.

CPU por fotograma: 26,1 ms.

| Parte | ms por fotograma |
|---|---|
| 68K nativo y bus (B) | 11,0 |
| Vídeo (A) | 9,6 |
| Z80, YM y audio (B) | 3,1 |
| nsched (B) | 0,9 |
| Otros | 1,6 |

Funciones más caras, en ms por fotograma:
- `lspc_build_path` 3,39 (A);
- `nh_vrun` 2,61;
- `rdp_lspc_run` 1,26 (A);
- `nat_r32_bus_c` 0,73;
- `ym2610_generate_ev_block` 0,70;
- `__rsp_check_assert` 0,64 (A);
- `z80_exec` 0,59;
- `nf_00C174` 0,55;
- `nat_r8_bus_c` 0,53;
- `nf_00C39C` 0,49;
- `nhw_live_vram` 0,47;
- `nf_00C560` 0,42;
- `nf_00C40E` 0,41;
- `nf_0045DA` 0,35.

En las `nf_*` domina el relleno de I-cache. Sin layout se exagera: el layout de producto resta ~1 ms.

### H1: `nh_vrun` con las filas de las copias en un paso (`tools/recomp/nat_hand_pulstar.h`)

La lista de pasos de 0x9e02e y 0x9e952 es casi toda filas con esta forma:
- 0x9e952: `move.w d1,(a4); add.w d7,d1; move.w (a5)+,(a6) ×8`, 176 veces;
- 0x9e02e: lo mismo con `lea d16(a5),a5` delante, o con ×4.

Después de leerlas de la P ROM, `nh_vread` junta cada fila en un paso (`NHV_WAC`, `NHV_LWAC`). El paso calcula los
pc y los ciclos de cada instrucción a partir de sus longitudes y ciclos fijos:
- `lea d16`: 4 bytes y 8 ciclos;
- `move d1`: 2 bytes y 8 ciclos;
- `add`: 2 bytes y 4 ciclos.

De las banderas de la escritura y del `add` solo se calcula X. N, Z, V y C las vuelve a poner la copia que sigue
siempre en la misma fila.

Los accesos al bus son los mismos, con el mismo `il`, `ipc` y `acc`, y el número de ciclos es el mismo. Los pasos
por llamada bajan de ~300 a ~110 (0x9e02e) y de ~560 a ~200 (0x9e952).

Validación:
- `NAT_HAND_DIFF` en `chain_play_s1`: 46 769 + 23 381 + 22 600 + 10 750 + 345 llamadas iguales al código generado.
  Son las mismas cuentas que antes.
- `NAT_HAND_FUZZ=3` en `chain_attract`: 71 302 llamadas y 213 906 estados aleatorios iguales.
- Las 16 capturas de `tools/native_traces_pulstar.txt` dan EQUAL BY FRAME (con `NATIVE_NSCHED=1`).

Medida con el mismo método que el perfil anterior: ROM nueva y estado nuevo en el campo 11250.

| | Antes | Después |
|---|---|---|
| `nh_vrun`, ms por fotograma | 2,61 | 2,17 |
| `nh_vrun`, D-cache, ms en la ventana | 2144 | 1557 |
| Media de `KOF LIVE` en los fotogramas 6060-9000: `cpu68k` | 17,52 | 16,67 |
| Media de `KOF LIVE`, `frame` | 25,00 | 24,28 |

Lo que queda de `nh_vrun` (análisis por PC):
- Fallos de D-cache al leer la RAM de origen y la palabra vieja de la VRAM: ~0,55 ms.
- El bucle de `NHW_VRAM_RUN`, en `nhw.h`, que es de A: ~25 instrucciones por palabra. Recarga `h_->vram` dos
  veces por palabra.
- La llamada a `nhw_live_vram` con sus spills: ~0,2 ms, de A.

### H2: 0xc560 y 0xc40e a mano (el constructor de sprites)

Los dos están en `tools/recomp/nat_hand_pulstar.h`.

0xc560 escribe una columna: n tiles de la lista del sprite al búfer de SCB1. 0xc40e coloca un sprite y llama a
0xc560 una vez por columna; aquí las columnas se hacen todas de seguido.

Ciclos y puntos de comprobación como en el código generado. La mano solo toma la llamada cuando ningún punto la
pararía. Para 0xc40e la condición que manda es la de c544 en la última columna: tienen que quedar 126 n + 232 ciclos
en su BSR. Si no, pasa al código generado, después de devolver la palabra de $10134a, la única escritura que hay
antes de leer el número de columnas.

Las lecturas de la P ROM:
- Se hacen con `nh_span`: un puntero a la página de 4 KB en memoria (`nhw_rom_ptr`) o a la RAM, uno por columna.
- En la N64 la P ROM no es residente (`rom_resident` vale 0). Una primera versión que solo usaba la parte residente
  caía siempre al código generado y era 1,3 ms más lenta.
- Si la columna cruza una página, se lee como lo haría el código generado.

Validación:
- `NAT_HAND_DIFF` en `chain_play_s1`: 549 182 llamadas de 0xc40e iguales. 0xc560 sola: 951 758 iguales.
- `NAT_HAND_FUZZ=3` en `chain_attract`: 548 447 estados aleatorios iguales.

Medida en ares, como en H1 (sin layout, fotogramas 6060-9000):

| | H1 | H2 |
|---|---|---|
| `cpu68k`, ms | 16,67 | 16,10 |
| `frame`, ms | 24,28 | 23,81 |

Lo que cambia en el perfil:
- `nat_r8_bus_c`: de 1482 a 875 ms en la ventana.
- Instrucciones de 0xc40e más 0xc560: de 742 a 506 ms.
- El relleno de I-cache de `nf_00C40E` sigue alto sin layout: 1932 ms.

0xc39c no se ha pasado a mano. Escribe el banco en 0x2ffff0 antes de saber si el registro va por c40e o por c5a0. El
camino c5a0 tiene puntos de comprobación dentro de sus bucles y necesita la maquinaria `NH_X` / `nat_exact` de
nat_hand.h.

Sin `NAT_HAND_DIFF`:
- las 16 capturas dan EQUAL BY FRAME (`NATIVE_NSCHED=1`);
- `pul_cadence` en `chain_play_s1` da nathost EQUAL en 23 970 IRQ.

El código nativo se regenera con `tools/gen_native.sh`, porque `nf_00C560` y `nf_00C40E` pasan a `_g`. Así que el
layout se regenera también.

Layout regenerado al cerrar H1 y H2 (`tools/icache_layout_game.sh`, EXIT 0, el mismo .text en release, replay y
diag). Banco de la fase 1 con ese layout, fotogramas 6060-9000:
- `cpu68k` 14,96 ms (16,10 sin layout);
- `video_cpu` 5,61 ms;
- `frame` 22,38 ms (23,81 sin layout).

ROM release: `build/release/pulstar-dfed763-release.z64` (md5 `05264458f9cef303751da6b581d58e64`).

Pendiente: `pulstar-native-check.z64` con `chain_play_s1` en ares. Es la comprobación de RAM por IRQ en la N64,
la única que pasa por el camino de páginas de `nh_span`. Con la máquina cargada iba a 1,4 fps (420 fotogramas en
12 min), lejos del límite de 1 h, y se paró.
