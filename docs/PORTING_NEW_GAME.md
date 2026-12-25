# Portar otro juego de Neo Geo con este árbol (de KOF98 a Pulstar)

Este árbol viene del port nativo de KOF98 (ArkRetro/KOF98X64, dev 71a8fb7, r1e).
Aquí se separa lo que es **genérico de Neo Geo** (sirve para cualquier
cartucho tal cual) de lo que es **propio de KOF98** (hay que rehacerlo, desde
la ROM o desde capturas de MAME 0.264, para cada juego), y se dice qué se ha
hecho ya para Pulstar (fase 1) y qué queda.

## 1. El juego en la compilación: `GAME`

`make GAME=pulstar` (el valor por omisión) o `make GAME=kof98`. Todo lo que
cambia con el cartucho sale de `tools/game.py`:

| Dato | De dónde sale | pulstar | kof98 |
|---|---|---|---|
| Tabla de ficheros (nombre, tamaño, CRC-32, SHA-1, región, desplazamiento) | `mame -listxml GAME` de MAME 0.264 | 14 ficheros `089-*` | 16 ficheros `242-*` |
| Hardware de cartucho | `neogeo.cpp`: `GAME(...)` → configuración de máquina → `cartslot_fixed(tipo)` | `neobase` → `"rom"`: sin protección ni cifrado | `kof98` → `"rom_kof98"`: protección `NEOGEO_KOF98` (0x100-0x103 / 0x20aaaa) y p1 cifrado |
| Imagen del programa 68000 (`build/prog/p68k.bin`) | `tools/game_program.py` (`ROM_LOAD16_WORD_SWAP`; kof98: `tools/kof98_program.py`, descifrado) | 3 MB: p1 en 0x000000, sp2 en 0x100000 | 6 MB (se paginan 5) |
| Bancos de 0x200000 | `write_banksel`: banco n = región (n+1)·0x100000 si cabe, si no 0 | n = 0, 1 | n = 0..3 |
| C ROM | `ROM_LOAD16_BYTE` por parejas | 28 MB (c1-c6 4 MB, c7-c8 2 MB) | 64 MB |
| Teselas de sprite (`--tiles`) | `neosprite_base_device::get_region_mask`: la región redondeada a potencia de 2; las teselas de más leen los ceros del búfer redimensionado | 0x40000 (0x38000 reales) | 0x80000 |
| S ROM, M1, V ROM | tabla | `089-s1`, `089-m1` (128 KB), v1-v2 (8 MB) | `242-s1`, `242-m1` (256 KB), v1-v4 (16 MB) |
| Título del cartucho N64 | decisión del port | `PULSTAR ARKRETRO` | `KOF98 ARKRETRO` |

Comprobado contra MAME 0.264: `tools/game_program.py --check` contra los
volcados de `tools/mame/dump_program.lua` (región `:cslot1:maincpu` idéntica,
3 145 728 bytes; la vista de la CPU en 0x000000 igual salvo los vectores de
la BIOS en 0x00-0x7f; la ventana de 0x200000 igual a la imagen desde
0x100000).

Las macros que llegan al C: `GAME_PROM_SIZE` (lo que pagina `p.blk` y lo que
`nhw` comprueba en el registro de banco), `GAME_NAME` y `GAME_KOF98` (la
protección de kof98 en `src/native/nhw.c`; sin ella el cartucho «rom» de
MAME: las escrituras en 0x200000-0x2fffef no hacen nada y 0x2ffff0-0x2fffff
cambia el banco).

## 2. Genérico de Neo Geo (sirve igual para Pulstar)

* **Hardware** `src/native/nhw.c` (+ `nhw.h`, `nram.h`, `src/native/nat_nhw.c`):
  LSPC, paletas, latch del sistema, vigilante, uPD4990A, bancos, IRQ1
  (VBlank) e IRQ3 con la temporización de MAME 0.264 (tablas de microcódigo
  `tools/recomp/mame0264/`). **Falta la IRQ2** (interrupción de posición del
  raster): `nhw` la marca como no modelada (`unmodelled 3c0006`) y la
  ejecución se para. KOF98 no la usa; **Pulstar sí** (sección 4).
* **68000 nativo**: `tools/native68k.py`, `tools/native_funcs.py`,
  `tools/recomp68k.py` (semántica), `tools/recomp/native_rt.h`,
  `m68k_rt.h`, el intérprete exacto `m68k_interp.h`. Sin trazas, todo el
  programa corre en el intérprete (la vía de la fase 1).
* **Vídeo**: `src/lspc.c`, `rdp_lspc.c`, `spr_cache.c`, `colour.c`,
  `rsp_*.S`, `neo_vi.c`; `tools/build_sprites.c` (ya admite parejas de C ROM
  de tamaños distintos y el relleno a la máscara de MAME), `tools/build_romfs.py`
  (fix, zoomy, niveles de paleta: la captura `lut` de MAME da la misma tabla
  para pulstar que para kof98, md5 d537f4e2…).
* **Logo NEOGEO y crédito** `src/neogeo_logo.c`, `src/logo_credit.c`:
  la malla y la sintonía salen de una captura del eyecatch de la BIOS con el
  cartucho del juego (`tools/mame/run_neogeo_eyecatch.py --game`,
  `tools/build_neogeo_logo.py --game`). Pulstar deja el eyecatch a la BIOS
  (byte 0x114 = 0, el script no cambia nada); su logo plano está en el
  fotograma 800 (kof98: 400): `--dump-frames 800,850 --frame 800`.
* **Free Play**: `KOF_DSW ?= 0xbf` es el DIP del sistema MVS (SW:7), no del
  juego.
* **Opciones soft DIP** `src/kof_options.c`: lee la tabla de la cabecera
  (0x116 + 4·país, tabla europea de la BIOS euro), así que vale para
  Pulstar (su tabla europea está en 0x200). Pendiente: Pulstar puede usar los
  dos ajustes de tiempo (0x10) y las dos cuentas (0x14) que KOF98 deja a 0xFF
  y que la pantalla no ofrece.
* **FlashRAM** `src/kof_save.c` (la RAM de respaldo entera), **mando**
  `docs/CONTROLES.md` (A/B/C/D, START, moneda, el puerto de entradas de
  `nhw`), **salto de imágenes** `KOF_MAX_SKIP`, **audio de producción**
  (motor `src/audio/kof_audio.c`, Opus/VADPCM, ADPCM-A en `adpcma.c`).
* **Comprobación**: `tools/check_native.sh` (nativo en el anfitrión contra una
  captura de MAME, `tools/framediff.py`), `tools/mame/capture_chain*.lua`
  (con `KOF_IRQ_PC` / `KOF_RTE_PC`), `kof98-native-check.z64` en ares,
  `tools/icache_layout.sh`, `tools/winbuilder`.

## 3. Propio de KOF98 (inventario)

Lo que sigue lleva direcciones, nombres o datos de KOF98. Lo marcado ✔ ya
está parametrizado por `GAME`; lo demás sigue siendo de kof98 y no entra en
`pulstar.z64`, o se rehace en la fase 2.

**ROM y cartucho**
* ✔ `tools/verify_rom.py` (tabla), ✔ `tools/kof98_program.py` (descifrado de
  p1, solo para kof98), ✔ protección en `src/native/nhw.c` (`GAME_KOF98`).
* `src/neo/neo_hw.c` (capa del recompilador, no la usa el nativo):
  protección y comentario «IRQ2 unused by kof98».
* `tools/winbuilder/roms.go`, `build.sh`, `build.bat`, `tools/docker`,
  `tools/setup_wsl.sh`: tabla y nombres `kof98.zip` / `kof98.z64`.
* 0x500000 fijo en `src/cpu_main.c`, `tools/recomp/hwchain.c`,
  `covhost.c` (✔ `nathost.c` toma el tamaño de la imagen).

**Código 68000 de KOF98 escrito o elegido a mano**
* `tools/recomp/nat_hand.h`: funciones de KOF98 escritas a mano (0x5E06,
  0x5F24, 0x608A, 0x60E0, 0x6118, 0x630E, 0x639A, 0x6816, 0xAD6C). ✔
  `native68k.py --game`: para otro juego solo se usa la de la BIOS
  (0xC11D94, la espera del TP del calendario).
* `native68k.py`: semillas `a3da,a494` (✔ solo kof98) y `A5_FAST` (A5 =
  0x108000, con guarda: correcto en cualquier juego, solo más lento si el
  juego no usa ese A5).
* `tools/recomp68k.py`: las cuatro variantes de código en RAM de KOF98
  (0x8d0, 0xf6330, 0x924, 0xf6304) y semillas.
* `tools/gen_native.sh`, `tools/native_hot.sh`, `tools/check_chain.sh`,
  `tools/build_kof98.sh`, `tools/build_cpu_bench.sh`: las trazas
  (`tr_play`, `tr_cov_*`…), capturas (`chain_live`, `chain_play`…) y semillas
  de KOF98.
* Makefile: `NAT_PROFILE_MD5` (perfil, grupos de superposición,
  `hot_layout.ld`, trazas de caché), `BOOT_BLOCKS_MD5` (`tools/boot_blocks.sh`:
  bloques del primer cuadro de la BIOS con el cartucho de kof98),
  `CAPTURE_FRAMES`, `PLAY_FRAMES`.
* `tools/framediff.py`: bucles de espera de KOF98 (0xa142…) en `irqs`.
* `tools/ghidra_decomp.sh`, `tools/m68k_map.py`, `tools/sprite_sets.py`,
  `tools/hot_layout.py`, `tools/tick_diff.py`: análisis de kof98.

**Sonido**
* `src/audio/snd_proto.c`: el modelo de respuestas del Z80 sin Z80. La parte
  de la BIOS (sm1) es genérica; la del driver del juego (242-m1: tiempos 0094,
  0DCA, 0DBC/0E75 y la tabla de parámetros 0D7B) es de KOF98. Para Pulstar
  hay que desensamblar el manejador NMI de `089-m1` y medir sus respuestas
  (ver 5).
* `src/audio/kof_audio.c` + `tools/sound_driver.py`,
  `tools/render_sound_commands.py`, `tools/pack_audio.py`,
  `tools/pack_music.py`, `tools/build_audio_index.py`,
  `tools/mame/render_sound_commands.lua`: catálogo de comandos de 242-m1,
  renders y 49 canciones de KOF98. `pulstar.z64` arranca sin `rom:/audio`
  (mudo).
* `src/audio/snd_cpu.c`, `tools/recompz80.py`, `tools/z80_cover.py`,
  `tools/test_z80_recomp.py`: el Z80 recompilado con las listas de PC de
  KOF98.

**Capturas y pruebas**
* `tools/mame/*.lua`: ✔ `capture_chain.lua` (entrada y RTE del manejador de
  IRQ1 por entorno), ✔ `capture_video.py` (`GAME`); siguen con kof98
  `capture_protection.lua`, `capture_sound_latch.lua`, `watch_cart_writes.lua`,
  `run_trace.sh` y `run_trace_z80*.sh` (`mame kof98`).
* `tools/inputs_*.py`, `tools/mame/play_inputs.txt`: guiones de partida de
  KOF98. `tools/test_kof98_ares.py`, `playtest_kof98_ares.py`,
  `ares_live_ok.py`: nombres y capturas de KOF98 (✔ `tools/run_ares.py`
  genérico).

**Nombres y textos**
* Ficheros y objetivos `kof98-*.z64`, `KOF98_ROMFS`, `build/kof98/`,
  `kof98_native_reset`, prefijos `kof_`/`KOF` en registros y funciones (se
  quedan: son del motor del port, no datos del juego).
* Títulos: `KOF98 ARKRETRO`, `KOF98CHECK`, `KOF98NCHECK`, `KOF98 VIDEO TEST`…
  (✔ `pulstar.z64`: `PULSTAR ARKRETRO`).
* `docs/*`: la documentación de estado describe KOF98.

## 4. Lo que tiene Pulstar y KOF98 no

* **IRQ2 (posición del raster)**. El manejador de VBlank (vector 25 →
  0x584; si la BIOS manda, salta a 0xC00438; RTE en 0x5B6) llama a 0x1EF6,
  que escribe 0x600 en el modo del LSPC (0x3C0006: IRQ2 apagada) y, con el
  estado de juego (0x101320) en 3 o 5 y su bandera, 0x6D0 (IRQ2 encendida,
  recarga en VBlank y repetición) más el contador (0x3C0008/0x3C000A). El
  vector 26 (0x5B8) copia paletas a mitad de cuadro (0x1E9C) y reconoce con
  0x3C000C = 2. Para eso hay que traducir de `neogeo.cpp` 0.264
  `adjust_display_position_interrupt_timer`, `set_display_counter_*`,
  `display_position_interrupt_callback` y `display_position_vblank_callback`
  (`NEOGEO_VBLANK_RELOAD_HTIM` = 1146 mclk), el nivel 2 en la toma de
  interrupciones de `nhw`/`native_rt.h`, y comprobarlo con una captura que
  llegue a esos estados. Hasta entonces la ejecución se para con
  `unmodelled 3c0006` en cuanto el juego la enciende (no pasa en los 3000
  primeros cuadros del attract).
* P ROM de 3 MB con dos bancos; C ROM que no es potencia de dos (ya
  resuelto, sección 1).

## 5. Cómo se construye hoy `pulstar.z64` (fase 1)

    make capture-lut                      # niveles de paleta (MAME 0.264, 3 cuadros)
    GAME=pulstar python3 tools/mame/run_neogeo_eyecatch.py --rom-dir /home/user/roms \
        --output build/pulstar/eyecatch --end-frame 1100 --dump-frames 800,850
    python3 tools/build_neogeo_logo.py build/pulstar/eyecatch --frame 800
    make pulstar.z64                      # romfs (tools/build_game_romfs.py) y cartucho

Sin trazas: `build/native/pulstar_native.c` no tiene funciones nativas y el
68000 entero corre en el intérprete exacto. Comprobación en el anfitrión:
`tools/check_native.sh` (por omisión `chain_boot`), con la captura de
arranque del carril C desempaquetada en `build/cap/chain_boot`
(`tools/cap_compact.py unpack`): MAME 0.264, BIOS euro, DSW 0xbf (Free Play),
`KOF_EPOCH=1796539434`, sin entradas, cuadros 1-3000.

## 6. Resultados de la fase 1 (comprobados contra MAME 0.264)

| Prueba | Resultado |
|---|---|
| `verify_rom.py --game pulstar` | 18 ficheros (14 del juego + 4 de BIOS) con tamaño, CRC-32 y SHA-1 de MAME |
| Imagen del programa contra `dump_program.lua` | región idéntica (3 145 728 bytes); vista de CPU igual salvo vectores de BIOS; banco 0x200000 = imagen desde 0x100000 |
| Niveles de paleta (`capture-lut`) | md5 d537f4e2…, el mismo que con kof98 (no depende del juego) |
| Logo NEOGEO (`build_neogeo_logo.py`, cuadro 800 de la captura del eyecatch) | diferencia máxima RGB 7 contra la captura (dentro del umbral de la herramienta) |
| `check_native.sh chain_boot` (captura del carril C, 2587 IRQ1, 3000 cuadros, con el reinicio por vigilante tras el cuadro 290) | **IGUAL POR CUADRO**: RAM, latch, LSPC, paletas, entradas, raster; 0 accesos de E/S con desfases distintos |
| ares en Xvfb `:91` (`tools/run_ares.py --seconds 900`) | 5220 cuadros sin parada: logo NEOGEO animado con jingle, BIOS, intro, título «PUSH START» con CREDIT 00 (Free Play: `KOF DSW bf`), demo del attract jugando hasta «GAME OVER», título y «BEST PILOTS» (vuelta del attract); sin sonido del juego. Comparación visual con los cuadros de MAME; la comparación píxel a píxel en ares (cartucho de comprobación) queda para la fase 2 |

Lo que hizo falta por el camino: en la demo del attract (IRQ 2448) el
programa ejecuta `ori #4,sr` (0xB35E) con un VBlank pendiente, y las tablas
de puntos de muestreo de interrupción (`tools/m68k_mame_irq.py`) no tenían
los manejadores que escriben SR porque el recorrido del microcódigo de MAME
paraba en la rama de violación de privilegio. Ahora esa rama se salta (es un
estado de excepción y los programas de Neo Geo corren en modo supervisor)
solo para `ori/andi/eori #,sr` y `move <ea>,sr`; las tablas regeneradas de
MAME 0.264 (`tools/recomp/mame0264/`, `IRQPOINTS_MD5` del Makefile) añaden
esos 14 manejadores y nada más. Para kof98 no hay capturas en este árbol: el
cambio debe pasarse por sus comprobaciones al llevarlo a KOF98X64.

Velocidad en ares (intérprete puro), de `KOF LIVE` (`cpu68k` = mediana/máximo
en µs por cuadro de los últimos 60): ~21 ms en la BIOS e intro (cuadro 1020),
~318 ms en el título y el attract (cuadros 2580-2820, `speed` ≈ 3 fps), y
cuadros sueltos de ~0,5 s cuando se limpia la VRAM (se desborda el registro
de escrituras del LSPC, `KOF LOST`, y se usa la foto completa: no es un
error). La fase 2 (código nativo) es la que tiene que
llevarlo a 60 fps.


## 7. Fase 2 (propuesta)

1. **IRQ2**: traducir de `neogeo.cpp` 0.264 el temporizador de posición de
   pantalla (sección 4) a `nhw.c` y a la toma de interrupciones nativa;
   pedir al carril C una captura con partida (estados 3/5 de 0x101320) e
   igualarla por cuadro con `check_native.sh`.
2. **Código nativo**: trazas MAME del carril C (arranque, attract, partida)
   a `native68k.py --game pulstar --trace`; lista caliente, overlays y
   disposición de la caché de instrucciones como en KOF98
   (`native_hot.sh`, `hot_layout.ld`); `boot_blocks` para pulstar; cada paso
   igual por cuadro contra las capturas y un cartucho de comprobación
   (`pulstar-native-check.z64`) comparado en ares.
3. **Rendimiento a 60 fps**: medir con `KOF LIVE` en ares tras el paso 2
   (hoy ~318 ms de 68000 por cuadro en el attract, todo interpretado) y
   ajustar `KOF_MAX_SKIP` según la decisión de simulación/imagen separadas.
4. **Audio**: desensamblar el driver del 089-m1 (NMI, órdenes del latch,
   respuestas al 68000) para la parte m1 de `snd_proto.c`; grabar en MAME
   0.264 cada orden del latch y empaquetarla (`rom:/audio`), como en KOF98.
5. **Mando y opciones**: leer en el código de Pulstar qué entradas usa y
   documentar el mapa N64 como decisión del port (`docs/CONTROLES.md`);
   adaptar el menú de opciones (DIP de software del juego en 0x200:
   campos de tiempo y cuenta) y las partidas guardadas.
6. **Compilador**: `build.sh`/`build.bat`/winbuilder con `GAME=pulstar`, y
   quitar o aislar los objetivos `kof98-*`.
