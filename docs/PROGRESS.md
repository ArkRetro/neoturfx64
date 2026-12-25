# Progreso (6-12-2026)

Estado de cada fase de `docs/SPEC.md` §15. Cifras de ares salvo que se diga
otra cosa; el detalle está en el documento de cada parte.

| Fase | Estado | Prueba | Detalle |
|---|---|---|---|
| 0 Investigación | Hecha | `tools/verify_rom.py` (CRC y SHA-1 de `mame -listxml kof98`); imagen del programa descifrada | `ROM_FORMAT.md`, `CPU.md` §1-2 |
| 1 Motor gráfico | Hecho, exacto | 39/39 fotogramas de attract y 241/241 de combate iguales a MAME | `VIDEO.md` |
| 2 Lógica original | Hecha hasta el attract | 68000 recompilado desde el encendido: IRQ, ciclos y RAM iguales a MAME (`check_chain`, 5 capturas) | `CPU.md` |
| 3 Primer combate | Combate de demostración y combates capturados con entradas (también Kyo contra Iori, ronda 1 completa hasta el K.O.) reproducidos exactos en el host; variables de partida comparadas por tick con MAME; no a tiempo real | `chain_cmb`, `chain_pv_cmb` (2888 IRQ), `chain_kyo_iori` (4088 IRQ); `tools/tick_diff.py` | `CPU.md` §7, `SYMBOLS.md`, `TEST_RESULTS.md` |
| Depuración (SPEC §14) | Panel de depuración en `src/kof_debug.c`: tiempos, RAM, caché de sprites, sprites y tiles, paleta, estado de P1 y P2, cajas de colisión y comandos de sonido; se activa con L+R. Falta engancharlo en `kof_main.c` (carril B) | `tools/debugtest/test_kof_debug.c` sobre volcados de captura: PASS | `CONTROLES.md`, `SYMBOLS.md` |
| 4 Motor generalizado | Tablas de sprites de los 38 juegos de personaje y 9 escenarios sacadas del programa | `tools/sprite_sets.py`, validado con trazas | `VIDEO.md` «Precarga» |
| 5 Juego completo | `kof98.z64` integrada: 68000 + vídeo + Z80/YM2610 en vivo, exacta frente a `chain_live`; en el host, IDÉNTICA hasta el fotograma 7300 (`chain_live7300`, 6888 IRQ, con el calendario); en ares llega al fotograma 10 166 (PC 0x0925ee sin recompilar, fuera de las trazas) | `INTEGRATION.md` §2 | mandos de `CONTROLES.md` aplicados (moneda en Z, pendiente); cartucho de juego comprimido con libdragon (46,4 MiB) con el logo NEOGEO, y `kof98-check.z64` de validación aparte |
| Nativo (PLAN_NATIVO N1/N2) | Código nativo del carril A sobre `nhw` (carril B) en `kof98-native.z64`; validado en la N64 (ares) con `kof98-native-check.z64` | chain_live, chain_play, chain_kyo_iori y chain_vsall: ciclos y RAM en cada IRQ, imágenes, lecturas del exterior y latch, 0 distintas (`HOT=1 tools/gen_native.sh`, dev dcaf503); copia para el usuario en `downloads/kof98x64-nativa2.z64` (fuera de git) | `INTEGRATION.md` §1.6.1 |
| 6 Optimización | En curso; no llega a tiempo real. 68000 (`kof98-cpu-bench`): combate 18,16 ms, attract 9,24 ms. Z80 perezoso por omisión: 14,67 → 3,32 ms por fotograma en `kof98.z64`. RAM: −180 KB de tablas de instrucciones | `PERFORMANCE.md` | `CPU.md` §7-8 |
| 7 Hardware real | Cartuchos de medición entregados para MiSTer; sin resultados aún | `HARDWARE_VALIDATION.md` | |

## Partes

- **Compilación** (SPEC §18, `docs/BUILD.md`): `./build.sh kof98.zip neogeo.zip` hace en Linux toda la cadena: dependencias, comprobación de la ROM, capturas de MAME que falten, recompilación y `kof98.z64`, con registro en `build/build.log`. `build.bat` lo lleva a Windows por WSL o Docker, y `tools/winbuilder` es el generador `.exe` con la ROM cifrada.

- **CPU 68000:** recompilador estático 68K→C (`tools/recomp68k.py`), capa de
  hardware `src/neo/`, planificador de MAME traducido (`src/neo/neo_sched.c`),
  intérprete de respaldo para lo no traducido (`tools/recomp/m68k_interp.h`,
  IDENTICAL con todo salvo 1713 instrucciones interpretado) y Z80 perezoso
  (14,67 → 3,32 ms por fotograma en `kof98.z64`).
- **Vídeo:** LSPC traducido de `neogeo_spr.cpp`, RDP con salida de pens y color
  en la RSP (`src/rsp_colour.S`), rectángulos en la RSP (`src/rsp_rects.S`,
  un registro por run desde N4: vídeo CPU 8,19 → 7,35 ms en combate, ares).
- **Audio:** driver Z80 recompilado (m1; sm1 por el intérprete de MAME), YM2610
  traducido de ymfm con temporizadores, FM en la RSP (`rsp_fmv`, `rsp_fmeng`).
  Desde el encendido, con el reset del watchdog, coinciden con MAME el FM por
  eventos (0 muestras distintas en `chain_live`) y el stream de 20 ms. Dentro de
  `kof98.z64` (ares, attract), Z80 + YM pasan de 30,1 a 7,0 ms por fotograma:
  - YM de 16,3 a 4,1 ms, con bloques entre accesos y caché de V-ROM asociativa;
  - Z80 en 2,9 ms, con el modo perezoso del carril A;
  - ya no se espera a la RSP (4,0 ms);
  - `audio_feed` en 2,7 ms.

  Todo es exacto. El objetivo de 6 ms queda pendiente (`AUDIO.md` §7.7).
- **Cobertura (N5, `docs/COVERAGE.md`):** pasadas de MAME con entradas y
  covhost (el código nativo del carril A sobre `nhw`). Cubren: versus con los
  38 personajes y sus comandos, arcade con continuar, GAME OVER, Rugal y los
  finales de Japón y Kim, y la demo del attract (la CPU con 0x00-0x1a).
  Nueve trazas `tr_cov_*` para el carril A: la base pasa de 32 930 a 73 530 PCs.
- **Calendario:** uPD4990A traducido de MAME.

## Pausa del 2026-12-19 (puntos de reanudación)

`main` (7721243 + este commit) solo lleva trabajo validado. Lo que está a medias queda en las ramas `wip/lane-*` de GitHub.

- **A (vídeo), `wip/lane-a`:**
  - d2e45fd: KOF_COLOUR_VERIFY con hash por fila y contadores de sprites simples. Solo afecta a builds de diagnóstico y no ha pasado regresión.
  - 1982f23 (WIP): NHW_VRAM_RUN con vram y tiempo en variables locales. Faltan boot_vid, play_s1 y el banco.
  - La verificación del color en la RSP no tiene resultado (KOF_COLOUR_PASSES=0). Hay que relanzar la partida de carga máxima, unas 2,3 h.
  - Medido: del 99 al 100 % de los sprites son simples, lo que avala las tiras de RENDER_PULSTAR.md.
- **B (68K a mano), `wip/lane-b`:**
  - H1 (0aae038) está validado y ya en main.
  - 52958f1 (WIP H2): 0xc560 a mano. NAT_HAND_DIFF y FUZZ salen EQUAL. De las capturas, 4 de 16 EQUAL: faltan las otras 12, pul_cadence y la medida.
  - El pulstar_native.c regenerado no cuadra con el layout: enlazar con `GAME_LAYOUT=` o volver a `.canon16`.
- **C (cobertura), `wip/lane-c` = main:**
  - Jefe 0x0607 sin superar. Hay que retomar desde st140000 (pre6_140000_t15.txt): 4 vidas, con el jefe presente.
  - Todas las ramas mueren hacia 140009–140045 al salir de la esquina, por debajo de la cadena 0605.
  - st140400 no sirve.
  - Las notas están en build/cov/game/game.out (local, sin git).
