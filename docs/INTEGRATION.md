# Integración: `kof98.z64` (attract en vivo con imagen y sonido)

Primer cartucho donde el juego corre en vivo en la N64.

- El programa 68000 de la ROM del usuario, recompilado (carril A, `build/recomp_ovl`, capa `src/neo/`, código frío en superposiciones del cartucho), arranca desde el encendido.
- Cada fotograma que entrega la capa pasa por el camino de vídeo del carril B (`lspc_build_path`, `rdp_lspc_draw`, pasada de color en la RSP) y se muestra.
- El lado del sonido corre en vivo: `snd_cpu` del carril C (código Z80 recompilado de `sm1` y `m1`, modelo del YM2610) dentro del planificador de MAME del carril A (`src/neo/neo_sched.c`, con la pega `tools/recomp/hwsnd.c`). El 68000 lee la respuesta del Z80 del modelo, y las muestras van al AI.

Programa: `src/kof_main.c`.

- Construcción: `tools/build_kof98.sh` (romfs en `build/kof98/romfs`, nunca en git).
- Prueba en ares: `tools/test_kof98_ares.py` (Xvfb :92, resultado en `build/ares-kof98/`).

## 1. Qué hace cada parte

| Parte | Origen | Cómo entra |
|---|---|---|
| 68000 | carril A: `kof98_main.c` y superposiciones generados por `tools/check_chain.sh` con `RECOMP_HOT=0.01` | igual que `cpu_main.c`: **toda la P ROM paginada**, también el MB fijo (`rom_resident = 0`, 128 páginas de 4 KB, 512 KB; `p.bin` no se carga), 111 grupos fríos en 16 ventanas de 28 KB (la ventana de cada grupo la da `ovl.bin`) |
| Mapa de código | trazas `tr_attract`, `tr_combat` y `tr_live` (attract de 6000 fotogramas, `tools/run_trace.sh build/cap/tr_live 6000`) | `--cover` de `tools/check_chain.sh` (dev); con el código copiado a 0x100000 del carril A (275b3ab) |
| IRQ1 un ciclo antes | el planificador (`neo_sched.c`, carril A) | ya no sale de la captura |
| Vídeo | `frame_end` de `neo_hw` (línea 240) | foto de VRAM y del banco de paletas visible al empezar el fotograma, más cada escritura de vídeo con su línea; el contador de autoanimación es el del final del fotograma (ver gancho 1) |
| Sonido | `snd_cpu` (carril C) en `sched_z80` (`hwz80_init` de `hwsnd.c`) | `NEO.sound_latch_sync`, `NEO.audio_rom`, `NEO.sound_reset` al modelo, como en hwchain con `HWCHAIN_Z80`. ROM: `m1` (256 KB) y los primeros 32 KB de `sm1` en RDRAM; la V-ROM (16 MB, `rom:/vrom.bin`) se queda en el cartucho tras una caché directa de 64 líneas de 512 bytes. Muestras: `snd_samples` una vez por fotograma, con las rutas de `neogeo.cpp` (salida 0 = SSG con ganancia 3,0 × 0,28 a los dos lados; 1 y 2 = FM + ADPCM izquierda y derecha × 0,98) y la conversión de `sound.cpp` (× 32768, recortada), al AI a 55 555 Hz |
| Mandos | `neo_hw_port_word` | ver 1.1 |
| Respuesta del Z80 (byte alto de 0x320000) | el modelo: `hwz80_reply`, con el planificador llevado hasta la lectura (`sched_advance(neo_hw_seen())`, como `reply_live` de hwchain) | se compara con la captura (`ext.bin`) mientras dura |
| Calendario uPD4990A (bits 6-7 de 0x320000) | `src/neo/upd4990a.c`: traducción de MAME (ver 1.4) | gancho 3; fecha de encendido en `rom:/calendar.bin` |
| Resto de puertos | `neo_hw_port_word` con los mandos | ver 1.1 |

### 1.1 Mandos (`docs/CONTROLES.md`, SPEC §11)

| Neo Geo | N64 (puerto 1 = J1, puerto 2 = J2) |
|---|---|
| A / B / C / D | B / A / C-izquierda / C-abajo |
| palanca | cruceta |
| START | Start |
| moneda | Z (provisional, pendiente en `CONTROLES.md`) |

**Prueba con el mando en ares** (`tools/playtest_kof98_ares.py`, xdotool sobre las teclas de `build/ares-kof98/data146`: Z a R-Trigger, es decir Z de la N64, y J/K a C-izquierda/C-abajo). Resultado con la ROM 39:

- moneda en el fotograma 919 y START en el 1032;
- A por los menús;
- Kyo, Benimaru y Daimon contra King, Chizuru y Mai;
- ronda 1 completa y la 2 empezada al cortar en el 8820;
- 400 cambios de entrada (`KOF PAD`), 976 escrituras al latch de sonido, sin errores ni aserciones.

Jugando con el mando el 68000 interpreta 550 000 instrucciones en 139 000 entradas y carga 130-325 superposiciones por cada 60 fotogramas: el código de combate con entradas no está en las trazas (carril A).

Los puertos se leen una vez por fotograma, en `frame_end`. Con los mandos en reposo, el puerto compuesto coincide con la captura en los bits que compone: hwchain da 809 359 lecturas iguales y ninguna distinta.

### 1.2 Fotograma

`lspc_build_path` aplica las escrituras sobre su copia de la VRAM, así que se copian los 68 KB de la foto. La paleta es la del banco visible.

Con más de 2048 escrituras de paleta, `colour.c` ya toma la pasada de CPU, y esa pasada lee las escrituras del registro completo.

**Caché de sprites.** Toma lo que queda del montón: 1485 bloques de 1 KB. El banco usa 3072. El reparto del montón y los recortes están en `docs/MEMORY.md`, sección del vídeo.

- Si un fotograma no cabe porque los bloques del fotograma anterior están fijados, se espera a que la RDP y la RSP acaben con el anterior y se reconstruye el fotograma desde su foto. Es exacto, solo cambia el tiempo.
- Los fotogramas de la prueba de VRAM de la BIOS (p. ej. el 130) usan 634 bloques distintos (`tools/cache_sim` sobre la captura `chain_f132`).

**Búferes.** El pipeline de `main.c` se mantiene: la RDP y la RSP de N-1 se solapan con la construcción de N. Cambian dos cosas, por la memoria:

- dos búferes de pantalla en vez de tres (con tres, la caché de sprites perdería unos 290 huecos y quedaría por debajo de los 634 de la prueba de VRAM de la BIOS). Antes de pedir el de N se muestra N-1, y el que N-1 sustituye queda libre en el siguiente borrado vertical. Hasta el ROM n.º 3, `display_get` esperaba a ese borrado (`wait`, 4,8-12,7 ms de mediana). Ahora N lo pide con `display_try_get`. Si no hay ninguno libre, su pasada de color se encola en el primer sondeo tras el borrado: `late_poll`, desde `z_run_timed` y el bucle principal, mientras el 68000 corre el fotograma siguiente. Como muy tarde, se encola al empezar el `video_frame` siguiente, antes de que este toque la superficie de pens, la TLUT o las tablas de color. Son las mismas órdenes y en el mismo orden para la RDP y la RSP: la imagen no cambia, solo cuándo se muestra;
- una sola superficie de pens. La RDP solo la escribe a través de la cola de la RSP, donde los rectángulos de N+1 van detrás de la pasada de color de N, que a su vez espera a la RDP (`rdpq_fence`);
- un solo búfer de registros de rectángulos, una TLUT y un juego de tablas de color. Antes de escribirlos, N espera al punto de sincronía de N-1. La RSP ya ha terminado: 0-10 µs;
- `lspc` construye sobre la foto de VRAM de `neo_hw`, sin copiarla (ver `docs/MEMORY.md`).

### 1.3 Ganchos en ficheros de otros carriles (mínimos y comentados)

1. `src/neo/neo_hw.c` (`frames_until`, carril A):
   - el temporizador de autoanimación avanza hasta el final del fotograma antes de llamar a `frame_end`, no después. Los pasos son los mismos;
   - así `NEO.aa_counter` es, en la llamada, el contador con el que se dibuja el fotograma (avanza en la línea 256). Es el valor final de `capture_video.lua`, el que usan los `.kfr`;
   - la foto del fotograma siguiente no cambia: hwchain da 37 fotogramas iguales en `chain_live`.
2. `src/audio/kof_audio.c` (carril C): el gancho de render ausente ya no se usa; `kof98.z64` no enlaza el reproductor.
3. `src/neo/neo_hw.c` y `neo_hw.h` (carril A), calendario: el carril A integró las escrituras en `neo_hw.c` (sus temporizadores cortan las porciones del planificador). Queda `NEO.calendar_r(ciclo)`, que da los bits 7-6 de 0x320000 en lugar de los del mundo exterior; `NEO.calendar_diff` cuenta las lecturas del byte bajo en que difieren de MAME (`kof_main.c` le pasa los bits de la captura mientras dura). Con el puntero a NULL no cambia nada.
4. `src/neo/neo_hw.c` y `neo_hw.h` (carril A): `neo_hw_read_mask`, los bytes de la lectura en curso. `kof_main.c` compara la respuesta y los puertos con la captura solo en los bytes leídos (`ext.bin` pone 0 en el otro byte de las lecturas de un byte, como hwchain con `ext_mask`).
5. `tools/recomp/hwsnd.c` (carril A) se compila tal cual para la N64 (con `-Wno-format`). `kof_main.c` envuelve `sched_z80.run` y `ym2610_generate` (`--wrap` del enlazador) para medir su tiempo; no cambia nada más.

Los ganchos de la ronda anterior en `tools/check_chain.sh` (`RECOMP_EXTRA_TRACES`) y `tools/recomp/hwchain.c` (`HWCHAIN_CONTINUE`) ya no hacen falta: dev trae `tr_live`/`--cover` y hwchain pasa `chain_live` entera. Se quitaron en el merge.

### 1.4 Calendario uPD4990A

`src/neo/upd4990a.c` traduce `src/devices/machine/upd1990a.cpp` de MAME 0.264 (variante uPD4990A, BSD-3-Clause, Curt Coder y hap; `THIRD_PARTY.md`) y lo que usa de `src/emu/dirtc.cpp`.

- Cableado de `neogeo.cpp`: DATA IN bit 0, CLK bit 1, STB bit 2; TP en el bit 6 y DATA OUT en el bit 7 de 0x320000. Al arrancar la máquina: CS, OE y C0-C2 a 1 (modo serie).
- Tiempo: los temporizadores de MAME guardan su vencimiento en attosegundos. Un temporizador que vence en T ya ha disparado para un acceso del 68000 en el ciclo c si floor(T / 83 333 333 333) <= c: el planificador lleva el 68000 hasta ese ciclo antes de dispararlo.
- Fecha de encendido: MAME la toma del reloj del sistema al arrancar. La de `chain_live` se lee de lo que su BIOS saca del calendario (TIME READ y desplazamiento): 06:43:58 a 4,67 s y 06:44:02 a 8,91 s del encendido, con el segundo avanzando en cada segundo entero. Es el domingo **2026-12-06 06:43:54**. Se configura con `CALENDAR="AAAA-MM-DD HH:MM:SS"` en `tools/build_kof98.sh` (`--calendar` de `build_kof98_romfs.py`).
- Comprobación en el host: hwchain sobre `chain_live` con el calendario en lugar de los bits capturados. **0 lecturas distintas de 732 686** e IDÉNTICO hasta la IRQ 5589. Con la fecha un segundo después, se separa en la IRQ 61.
- La BIOS usa las órdenes 8 (TP cada 1 s), 7 (TP a 4096 Hz), 3 (TIME READ) y 1 (SHIFT).

### 1.5 Modo DEBUG (carril C, `src/kof_debug.c`)

`kof_main.c` llama a la API del carril C; no escribe nada que lea la emulación:

- `kof_debug_init()` al arrancar; `kof_debug_pad(joypad_get_buttons(JOYPAD_PORT_1))` al final de `read_pads` (L+R lo enciende, L+C-arriba las cajas; esos botones no llegan al 68000);
- `kof_debug_sound_cmd(byte)` en cada escritura del 68000 al latch de sonido (`latch_cb`);
- `kof_debug_frame(&st, NEO.ram)` una vez por fotograma emulado (`frame_cb`), con los tiempos del fotograma, `ram_free` (solo con el modo encendido), los fallos y aciertos de la caché de sprites, los runs de sprites, las palabras de `rdp_lspc` y las escrituras de paleta del registro;
- en `video_frame`, el orden es ahora `check_picture` → `kof_debug_draw(prev.disp)` → `display_show`. Así la comprobación ve la imagen sin la superposición.

`make kof98.z64 KOF_DEBUG_ON=1` (borrando antes `build/kof98/kof_main.o`) la deja encendida desde el principio, con las cajas, para ares.

### 1.6 Modo nativo (N2: `src/native/nhw.c`, `KOF_NATIVE`)

- `nhw.c` es `neo_hw.c` con el tiempo tomado de `nhw_cyc`/`nhw_seen` (los ciclos que cuenta el código nativo del carril A), sin tablas de microcódigo ni CPU por timeslices. Usa el estado `NEO` de `neo_hw.h`, de modo que `nram.h` y el renderer no cambian.
- `neo_sched.c` se sigue llamando bajo demanda donde lo llama `neo_hw.c`. Es el modelo del orden de eventos de MAME y decide tres cosas que el 68000 ve:
  - la IRQ1 un ciclo antes;
  - cuándo se ve la respuesta del sonido (`snd_proto`, como `hwproto.c`), que la BIOS sondea al arrancar;
  - los abortos de franja del uPD4990A.
  
  Sin él, la respuesta llegaba una vuelta antes en el bucle C12028 de la BIOS y `chain_live` se separaba en la IRQ 61.
- `tools/check_nhw.sh`: hwchain con todas las respuestas de hardware de nhw (`tools/recomp/nhwchain.c`). nhw lleva sus propias copias del planificador, el calendario y el modelo de sonido. La fecha de encendido sale de `calendar.txt` o del `KOF_EPOCH` del `run.sh` de la captura.

  | Captura | IRQ1 | Resultado |
  |---|---|---|
  | chain_live | 5590 | IDÉNTICO, framediff IGUAL POR FOTOGRAMA |
  | chain_live7300 | 6889 | IDÉNTICO, framediff IGUAL POR FOTOGRAMA |
  | chain_play | 10588 | IDÉNTICO, framediff IGUAL POR FOTOGRAMA |

  En las tres, todas las IRQ1 y el reinicio del watchdog caen en el ciclo de nhw. Los fotogramas de vídeo coinciden: 39, 10 y 11 frente a MAME, este último en chain_kyo_iori. chain_pv y chain_pv_cmb no tienen fecha de encendido conocida y quedan pendientes.
- `KOF_NATIVE` / `kof98-native.z64`: `kof_main.c` prepara nhw y llama a `kof98_native_reset()` del carril A, que no retorna. Cada fotograma llega a `frame_cb` por `NEO.frame_end`, igual que ahora: ritmo, frameskip, mandos y estadísticas. Enlaza todo salvo `KOF98_NATIVE_OBJS`, que es el código del carril A.
- **ROM nativa de entrega:** `make kof98-native-release`. Rehace `romfs-prod` con las 49 canciones (`tools/kof98_prod_romfs.py --music all`, Opus de `KOF_MUSIC_DIR`, por omisión `build/audio/opus24`), vuelve a llenar `romfs-native` y compila `kof98-native.z64` sin `.sym` y sin variables de bench ni de depuración. Da 66 846 720 B (md5 `1b657f714f83d1b4fcaec3cacf27d589` sobre dev 7716727, con las tablas de IRQ de git; `a57b4fda193535a5fd9bdfc894219e14` con la reserva del sonido de AUDIO §9.6), también desde un árbol con un bench a medias (AUDIO §9.7).
- Parones del arranque y del bench (`KOF_SLOW_US`, `KOF_PROF`, CONTROLES.md):
  - Causa: `neo_hw` y `nhw` solo entregan fotogramas (`frame_end`) en `frames_until`, que se llama desde accesos o sondeos. Con IRQ1 pendiente bajo máscara (la BIOS prueba con SR=2700) `rearm` ponía el sondeo en ≈ 0 y no armaba el fin de fotograma; el tiempo de CPU de muchos fotogramas se acumulaba y luego se entregaban de golpe (fotograma 130: 4,4 s en 68K, 1,5 s en nativo). Ahora, con IRQ1 pendiente y enmascarada, el sondeo se arma en el fin del fotograma siguiente (`rearm`/`rearm_at`). No cambia ningún ciclo del 68000: solo cuándo se entrega el fotograma. `check_nhw.sh` y la cadena del hardware siguen IDENTICAL/EQUAL BY FRAME.
  - TP del uPD4990A: la BIOS lo lee ≈ 727 000 veces hasta el fotograma 122 (C11D9C). `upd4990a_bits` guarda el valor hasta el siguiente vencimiento de un temporizador (`at_floor_cyc`). Antes de él no cambia nada, así que no se sincroniza en cada lectura. Las escrituras invalidan el valor. Calendario: 0 lecturas distintas de MAME en chain_live y chain_live7300.
  - `KOF_NATIVE` ya no reserva `recomp_ovl_windows` (384 KB de bss) ni pide `ovl.bin` (el nativo usa `novl.bin`). La romfs nativa no copia `ovl.bin`. Ranuras de la caché de sprites: 1095 → 1667.
  - Lo que queda (nativo, bench AUTO hasta 600, umbral 120 ms): fotogramas 133-135 de 160-300 ms y unos pocos de 120-170 ms. El perfil de PC (`KOF_PROF=133,135`) da un 60 % en `decompress_aplib_full_fast`: son ≈ 550 fallos de la caché de sprites por fotograma, la primera vez que salen esos gráficos. No son páginas, superposiciones, latches, Z80 ni intérprete (todo a 0). Bajarlo pide otro compresor para `sprites.blk` (LZ4, más ROM) o precarga; es una decisión de tamaño de ROM, pendiente.
  - Precarga de sprites en tiempo libre (`spr_cache_prefetch`, como `scene_assets_idle` de Metal Slug X64): mientras `late_poll` espera un búfer de pantalla, descodifica bloques de las teselas que SCB1 tiene en los 381 sprites (hasta su altura en SCB3; los encadenados toman la del primero) y que no están en ninguna ranura. Una descodificación solo empieza si la más lenta vista hasta entonces acaba antes del próximo VI (`neo_vi_next`: el último VI más el último intervalo), así que el fotograma que espera nunca se retrasa. Solo usa ranuras libres o que nadie ha usado en 60 fotogramas, y no cambia ninguna imagen (las ranuras se piden igual). Medido en ares (nativo, 60-660): 0 bloques precargados. No hay tiempo libre: el arranque va al 28-33 % y el attract al 41-77 %, y la espera de pantalla tiene mediana ≈ 0. Servirá cuando el nativo pase de tiempo real. Los fotogramas 133-135 (prueba de VRAM de la BIOS) se aceptan como están.
  - Bench nativo (dev ad81f07 + estos cambios, AUTO 60-660): NAT 15,2/232,8 ms, NHW 0,4/8,4, VID 3,5/189,9, RSP+RDP 5,7/27,8, velocidad 62,9 %.
- Escrituras de VRAM y paleta, e imagen inicial (rendimiento, lane-b a5ee446):
  - Mientras el fotograma corre, el campo `line` de cada entrada del registro guarda su tiempo, `(ciclo - inicio del fotograma) / 16` (`nhw.h` `NHW_LOG_TIME`). `log_lines` lo convierte en línea (`k / 48 - 24`) una sola vez, cuando alguien lee el registro. Las rutas en línea `nhw_vram_data_w` y `nhw_pal_w` solo toman la ruta lenta (`nhw_vram_data_slow` / `nhw_pal_slow`, sin decodificar la dirección) al acabar el fotograma o con el registro lleno o apagado. Antes la tomaban en cada línea nueva.
  - `nhw_frame_vram_inplace(true)` (lo activa `kof98-native.z64`): `nhw` ya no guarda la VRAM al acabar cada fotograma, una pasada por todas las escrituras de cada fotograma aunque se salte su imagen. `nhw_frame_state` deshace el registro del fotograma sobre `NEO.vram` con los valores `old`, de la más nueva a la más vieja, y da `NEO.vram` como inicio del fotograma. `lspc_build_path` vuelve a aplicar todo el registro (todas las líneas son anteriores a `END_LINE`), lo que deja `NEO.vram` como la dejó el 68000. Un fotograma con escrituras perdidas usa una copia en `NEO.snap_vram`.
  - `kof98-native-check.z64` compara además `NEO.vram` tras la construcción con una copia del final del fotograma (`snap_bad`).
  - Solo se deshace lo que la imagen necesita: las escrituras de las líneas visibles (`line >= LSPC_FIRST_LINE`, la cola del registro) y las del mapa fix (`nhw.h` `NHW_UNDO_BEFORE_FIRST_LINE`, que `lspc_build_path` compara con la VRAM para su caché del fix). Las anteriores a la primera línea las aplica `lspc_build_path` antes de leer la VRAM. En el combate de demostración (host, fotogramas 4860-5460) hay 873 escrituras de VRAM por fotograma; 445 son de líneas visibles y 13 del mapa fix antes de la primera línea. El chequeo `KOF UNDO` de `KOF_CHECK` compara solo las deshechas. `log_lines` pasa los tiempos a líneas sin dividir (los tiempos solo crecen a lo largo del registro; si alguno retrocede, se divide). Los escritores en línea de `nhw.h` son `always_inline`: con `-Os`, el código generado dejaba `nhw_vram_data_w` como función aparte.
- Calendario y planificador en combate (lane-b): el TP del uPD4990A vence unas 8200 veces por segundo, ≈139 veces por fotograma.
  - `upd4990a.c` `sync` se ejecuta una vez por fotograma (la lectura de 0x320000) y antes calculaba `at_floor_cyc` (una división de 64 bits) de cada temporizador en cada vuelta. Ahora guarda ese ciclo al fijar cada vencimiento (`fl`).
  - `neo_sched.c` `line_run` partía las líneas en cada vencimiento de esos temporizadores, que no tienen efecto (casi una vuelta por línea, con un bucle sobre los 9 temporizadores). Ahora salta todas las líneas permitidas (hasta `p`, VBL y el Z80 ocioso) y después mueve los temporizadores más allá de la última. El estado final es el mismo: cada línea acaba con el 68000 en su inicio.
  - Comprobado en el host: `check_native.sh` (chain_live, chain_live7300, chain_play) IGUAL POR FOTOGRAMA; `check_nhw.sh` IDÉNTICO; `check_chain.sh` completo IDÉNTICO, con 0 diferencias en los bits del uPD4990A.
  - Resultados: los cuatro checks en ares iguales, con `snap_bad=0` (TEST_RESULTS.md). Bench corto (combate de demostración, AUTO 4860, 600 fotogramas, media de ventanas de 60 entre 4920 y 5400, µs): `cpu68k` 16 027 → 14 932, `nhw` 1092 → 481, `video_cpu` 9048 → 9769 (PERFORMANCE.md).

#### 1.6.1 `kof98-native-check.z64`: el nativo comprobado en la N64 contra MAME

`make kof98-native-check.z64 KOF_CHECK_CAP=chain_live|chain_play|chain_kyo_iori|chain_vsall` (`KOF_NATIVE` con `KOF_CHECK`; `KOF_END_FRAME=N` lo acorta). Es `kof98-native.z64` (código nativo, `nhw`, vídeo, sonido WAV64) con estas comprobaciones contra la captura de MAME 0.264, todas en el cartucho:

| Qué | Cómo | Fichero (de `tools/build_native_check_romfs.py`, nunca en git) |
|---|---|---|
| Ciclos del 68000 en cada IRQ | en `nat_irq_hook` (tras tomar la IRQ1, la pila como a la entrada del gestor en MAME): `nhw_cyc - NEO.origin` contra el `cyc` de la línea `IN` | `irq.bin` |
| RAM de trabajo en **cada** IRQ | CRC-32 de `NEO.ram` contra el de `e<n>_ram.bin` | `irq.bin` |
| Imágenes | `check_picture`, como `kof98-check` (todas construidas, sin salto) | `expect.bin` |
| Lecturas del exterior (puertos, respuesta del sonido, bits 6-7 del calendario) | gancho `nhw_read_check` de `nhw.h`: cada lectura de 0x300000-0x35FFFF y 0x380000-0x39FFFF, tal como la recibe el 68000, contra el registro de E/S de MAME (`IOR`) en orden: dirección, carriles de byte y valor. Las diferencias se separan en respuesta, calendario, puerto y dirección | `io.bin` |
| Mandos de la captura | `NEO.port` aplica los cambios de `inputs.txt` en la primera lectura de puerto en o tras el ciclo `(fotograma - 1) × 202752` (como `nathost.c` y `hwchain.c`) y compone el puerto con `nhw_port_word`; los mandos de la N64 no llegan al Neo Geo | `inputs.bin` |
| Latch de sonido | cada orden (escritura de byte a 0x320000) en `native_latch`: el byte y la IRQ tras la que llega (`nat_irq_n`) | `latch.bin` |
| Fecha de encendido | `calendar.txt`, o el `KOF_EPOCH` del `run.sh` (como `check_native.sh`) | `calendar.bin` |

`io.bin` y `latch.bin` llegan hasta la línea `IN` de la última IRQ. La pasada acaba en esa IRQ y comprueba que no queda nada sin leer (`io_unread_runs`, `latch_unread`). La romfs es la nativa de producción (`romfs-prod` sin `ovl.bin`) más esos ficheros y su propio `novl.bin`, enlazado contra `kof98-native-check.elf`. Cambiar de captura reconstruye la romfs, `kof_main_ncheck.o` y el cartucho (`build/kof98/ncheck.cfg`).

Resultado en ares con la generación actual (dev dcaf503 + `lane-b`; `HOT=1 tools/gen_native.sh` con el perfil de superposiciones de las capturas, el attract y las pasadas de mandos aleatorios del carril C `build/cov/arc1` y `build/cov/vsall`: 4845 funciones, 1180 residentes (texto de 2 264 440 bytes), 3665 en 1156 grupos en 32 ventanas de 8 KB, `novl.bin` de 5 081 552 bytes, 865 huecos en la caché de sprites; en el host `check_native.sh` IGUAL POR FOTOGRAMA en chain_live, chain_live7300, chain_play, chain_kyo_iori y chain_vsall, también con `NATIVE_OVL=1`, máximo 15 cargas en una IRQ):

| Captura | IRQ (ciclos / RAM) | Imágenes | Lecturas del exterior | Latch | Mandos aplicados | `unmodelled` | Interpretadas | Cargas de superposición (máx. en una IRQ; después de la IRQ 300) |
|---|---|---|---|---|---|---|---|---|
| chain_live | 5590/5590, 0 / 0 distintas | 39/39 | 809 359, 0 distintas | 173/173 | (sin mandos) | 0 | 36 356 | 695 (20; 7) |
| chain_play | 10 588/10 588, 0 / 0 | 10/10 | 863 637, 0 distintas | 1145/1145 | 1195 de 1200 (los 5 restantes, fotogramas 11 000-11 032, después de la última IRQ) | 0 | 51 477 | 1670 (20; 8) |
| chain_kyo_iori | 4088/4088, 0 / 0 | 11/11 | 777 113, 0 distintas | 412/412 | 602 de 636 (los 34 restantes, desde el fotograma 4500, después de la última IRQ) | 0 | 22 908 | 536 (20; 8) |
| chain_vsall | 7588/7588, 0 / 0 | 8/8 | 817 899, 0 distintas | 276/276 | 665/665 | 0 | 38 640 | 675 (20; 7) |

El máximo de 20 cargas en una IRQ cae en las primeras 300 IRQ (el arranque, con las ventanas vacías). Las generaciones anteriores dieron las mismas comprobaciones, todas iguales: dev cadf98d (866 residentes, 1250 grupos) con 1190, 3282, 868 y 2331 cargas y un máximo de 43 (29 después del arranque); dev 2602085 (815 residentes, 453 grupos). En modo check (CRC de la RAM en cada IRQ) la mediana de la CPU del 68000 al final es 35-41 ms (42-45 ms con cadf98d).

`chain_vsall` es una captura nueva en cadena (`build/cap/chain_vsall/run.sh`, como la de `chain_kyo_iori`: fecha fija `KOF_EPOCH=1796539434` con `fixtime.so`, NVRAM nueva, `KOF_END_FRAME=8000`, imágenes en 900, 1500, 2500, …, 7500) con los mandos de los primeros 8000 fotogramas de la pasada de cobertura del carril C `tr_cov_vsall1` (`inputs.txt` hasta el fotograma 8000, 665 cambios: moneda de los dos jugadores, selección versus y combates). Tiene un reinicio del perro guardián (fotograma 291). En el host, `check_native.sh chain_vsall` da IGUAL POR FOTOGRAMA.

Prueba con el mando en `kof98-native.z64` (el mismo código nativo; `tools/playtest_kof98_ares.py`, entradas aleatorias con semilla fija durante unos 5400 fotogramas; el equipo de la CPU cambia de una pasada a otra): moneda en el fotograma 900, START en el 1020, menús hechos en el 3420, y hasta el 8820 tres rondas contra el equipo de Kim (la tercera, Daimon contra Kim, en curso). 400 cambios de mando y 797 órdenes de sonido, sin errores, aserciones ni paradas. Desde los menús va a 50,0 fotogramas por segundo de mediana (45,2-64,7), con una mediana de la CPU del 68000 de 17,6 ms, y salta 3 de cada 4 imágenes. Superposiciones: 1595 cargas y 2,1 s en toda la pasada, de 11 a 220 cada 300 IRQ, con un máximo de 20 en una IRQ (en el arranque) y de 8 después. El intérprete de respaldo ejecutó 178 548 instrucciones en 18 074 entradas: código que no está en las trazas de la generación, sobre todo en combate (93 221 instrucciones en el fotograma 4800 y 150 393 en el 7560).

Con la generación cadf98d (2 rondas perdidas contra Chang, tercera en curso hasta el 9060) iba a 41,4 fotogramas por segundo y 19,5 ms, con 51 376 instrucciones interpretadas y 17 547 cargas de superposición (unas 5 por IRQ en combate, ≈4 ms por IRQ). Con la de 2602085, a 38,6 y 22,8 ms, con 1,64 M interpretadas.

El registro de cada carga de superposición: `kof98-native-ovllog.z64`, o `kof98-native-check.z64` con `KOF_OVLLOG=1`. `src/native/nat_ovl_log.c` envuelve `nat_ovl_fetch` con `--wrap` y escribe una línea `KOF OVLLOG` por carga: IRQ, fotograma, grupo, ventana, grupos expulsados, PC, cima de la pila y `nat_ret`. `tools/ovllog_report.py` las clasifica (llamada al grupo o vuelta a él, del JSR/BSR anterior en la ROM) y las suma por IRQ y por grupo. Los registros de cadf98d están en `build/ovllog-playtest*.txt` y `build/ovllog-chain_play*.txt` (fuera de git), para el carril A.

`lost` y `unhandled` (4-5 y 15-17) son los mismos fotogramas que en `kof98-check`: el registro de escrituras lleno en la prueba de VRAM de la BIOS y en transiciones (277-278, 528-529, 5902), y cambios del latch del sistema a mitad de fotograma. Ninguno es un fotograma capturado.

Vídeo en cada IRQ (`chain_playv`): la captura `build/cap/chain_playv` es `chain_play` otra vez con `tools/mame/capture_chain_vidirq.lua`, que añade, en la lectura del vector de IRQ1 (dirección 0x000064, una vez por interrupción, antes de la primera instrucción del gestor), la VRAM del LSPC (`m_videoram`, 0x8800 palabras), el banco de paleta que ve el 68000 (0x400000-0x401fff, leído con los puntos de observación apagados para que no entre en el registro de E/S) y las salidas del latch del sistema (`m_q` del hc259) en `vidirq.bin`. Su `debug.log` es idéntico al de `chain_play` salvo los mensajes de los puntos de observación, y sus RAM, `frames.txt` e imágenes son las mismas. Las lecturas del vector que hace el propio depurador (`e<n>_vec.bin`) se descartan. `build_native_check_romfs.py` empareja cada línea `IN` con la lectura del vector 19 ciclos antes (11 tras el reinicio del perro guardián, que el `RESET` del registro da 8 ciclos antes) y escribe `vid.bin` (CRC de la VRAM, CRC de la paleta y el latch). `kof98-native-check.z64 KOF_CHECK_CAP=chain_playv` (dev dcaf503): **10 588/10 588 IRQ con VRAM, paleta y latch iguales**, y el resto de comprobaciones como `chain_play`. Fuera de la comparación quedan las dos listas de sprites por línea que el LSPC de MAME escribe en la VRAM al principio de cada línea (`neogeo_spr.cpp` `parse_sprites`: 96 entradas y un 0 en 0x8600-0x8660 y 0x8680-0x86e0). `nhw` no las guarda y una lectura del 68000 de 0x8600 o más para la pasada como no modelada. Con ellas dentro, la primera pasada daba 10 079 IRQ distintas, todas por esas 192 palabras (`tools/vid_diff.py` con el volcado `KOF VIDDUMP` de la primera diferencia). El banco de paleta oculto se compara cuando el 68000 lo selecciona.

Imagen a imagen (`chain_play_pic`): `build/cap/chain_play_pic/run_pictures.sh` repite en MAME 0.264 las entradas de `chain_play` (el `inputs.txt` de `chain_playv`, `tools/inputs_play.py`, misma fecha de encendido) y `tools/mame/capture_pictures.lua` guarda en `pictures.bin` la imagen de cada fotograma del 3600 al 7999 (`screen:pixels()` en el `frame_done` del fotograma siguiente, como las capturas en cadena), 4400 imágenes de 320x224 de combate: las dos rondas de la prueba con el mando. Va con `-debug`, como las capturas en cadena: sin el depurador MAME se separa de ellas (la imagen del fotograma 2400 cambia; la del 1200 no). Las imágenes que la captura en cadena también guardó (3600, 4800, 6000 y 7200) son iguales byte a byte. `make kof98-native-check.z64 KOF_CHECK_CAP=chain_playv KOF_CHECK_PICTURES=build/cap/chain_play_pic/pictures.bin`: `build_native_check_romfs.py` añade el CRC-32 de las filas RGB888 de cada imagen a `expect.bin` (4406 imágenes, 4396 de `pictures.bin`) y la ROM compara la imagen de 32 bpp del renderer de la N64 con cada una. El contrato es el CRC exacto, sin tolerancia: un solo píxel distinto es un fallo. Resultado en ares (lane-b a97ff02, nativo de dev dcaf503): **4406/4406 imágenes iguales**, los 4400 fotogramas seguidos del 3600 al 7999 incluidos, con VRAM, paleta y latch iguales en las 10 588 IRQ y 0 diferencias en el resto. Sprites, animaciones y paletas de esas dos rondas son los de MAME en cada fotograma; el rectángulo blanco que se vio una vez en la prueba con el mando no sale en ninguno de estos 4400 fotogramas. Repetido con el nativo de dev 77c67a5 (4182552): 4406/4406 y el resto igual.

Vídeo en cada IRQ en las otras capturas: `build/cap/chain_livev`, `chain_kyo_ioriv` y `chain_vsallv` son `chain_live`, `chain_kyo_iori` y `chain_vsall` otra vez con `capture_chain_vidirq.lua` (mismas entradas; `chain_livev` con la fecha de encendido fija de `tools/mame/fixtime.c`, que es la de `chain_live/calendar.txt`, 2026-12-06 06:43:54). En las tres, `debug.log` es igual al original salvo los mensajes de los puntos de observación, y `frames.txt` y los volcados de RAM e imagen son iguales byte a byte. `kof98-native-check.z64` en ares con el nativo de dev 77c67a5 (lecturas PC-relativas como lecturas de programa, 4182552): **live 5590/5590, kyo_iori 4088/4088 y vsall 7588/7588 IRQ con VRAM, paleta y latch iguales**, con ciclos, RAM, imágenes (39, 11 y 8), E/S, latch y calendario sin diferencias y `unmodelled=00000000`. Con el mismo nativo, la pasada `arc9` de cobertura del carril C (843 000 fotogramas, `tools/cov_host.sh`) no tiene ningún suceso no modelado (antes, `10C190C8` en los fotogramas 1203 y 2380).

## 2. Validación en ares (encendido, sin entradas)

Captura de referencia: `build/cap/chain_live`, MAME 0.264, encendido → fotograma 6000, sin entradas.

- Usa `capture_chain_video.lua` con los fotogramas de la lista del attract del carril B, contados en esta pasada. Los `attract-*.kfr` del carril B vienen de otra pasada, con la NVRAM ya guardada, y no coinciden con un encendido limpio: el fotograma 960 se parece al 1248 de este.
- `expect.bin`: número de fotograma de `neo_hw` (el `frame_end` que lo entrega, emparejado por tiempo igual que en hwchain) y el CRC-32 de la imagen de MAME.
- Desde esta ronda el sonido va en vivo: el Z80 (`m1` y `sm1`) y el YM2610 del carril C corren dentro del planificador del carril A. La respuesta del Z80 y las E/S del Z80 ya no salen de la captura: se comparan con ella.

Pasada completa, `build/kof98_run16.z64` (sonido en vivo, FM en la CPU; la 17 es la misma con medidas de tiempo y da las mismas comprobaciones):

| Comprobación | Resultado |
|---|---|
| Imágenes contra MAME (CRC de 320x224 RGB888) | **39/39 iguales**: fotogramas 298-5948 |
| Ciclos del 68000 en cada IRQ | **5590/5590 iguales** |
| RAM de trabajo (CRC cada 60 IRQ) | **94/94 iguales** |
| Latch de sonido (escrituras a 0x320000 frente a la captura, en orden) | **173/173 iguales** |
| Respuesta del Z80 leída por el 68000 (bytes leídos) | **1533/1533 iguales** |
| Lecturas de puertos del 68000 (bytes leídos) | **809 359/809 359 iguales** |
| E/S del Z80 (puerto, valor y ciclo, frente a `z80io_boot.log` del carril C) | **69 036/69 036 iguales**; `unmodelled=0`, `sched_undecided=0` |
| Bits 6-7 del calendario frente a MAME | 0 lecturas distintas hasta el fotograma 1500; 184 en la pasada entera (pendiente, 4) |
| Superposiciones cargadas | 340, las mismas que predice el host |
| Hasta dónde llega | ya no para en el 5998: sigue sin captura hasta el **fotograma 6362**, donde el 68000 salta a código en RAM de trabajo no recompilado (PC 0x10045a; pendiente, 4) |

Ventanas cortas (≤ 20 min de ares, `KOF_END_FRAME=1500`) tras los últimos cambios:

- `build/kof98_run21.z64` (por defecto): 10/10 imágenes, 1092 IRQ, 19/19 RAM, respuestas 1097/0 mal, puertos 742 795/0, E/S del Z80 22 590/0, `calendar_diff=0`.
- FM en la RSP (`make KOF_FM_RSP=1 KOF_FM_CHECK=1`, pasadas 18 y 19): el resto de comprobaciones iguales. La RSP da **exactamente** el modelo en C del carril C (`ym2610_fmeng_sample`): 0 muestras distintas. Pero ese modelo se separa de `ym2610_generate` desde la muestra 516 444 (fotograma ~557): unas +21 en L y R. Son 67 345 de 656 011 muestras hasta el 700 y 260 055 de ~1,4 M hasta el 1500. Por eso el FM va en la CPU por defecto (pendiente para el carril C, 4).

Con compresión, logo y reinicio del FM del carril C, `build/kof98_run24.z64` (`kof98-check.z64`, `KOF_FM_RSP=1 KOF_FM_CHECK=1 KOF_END_FRAME=1200`; el logo va antes del encendido y no cambia nada de lo que se compara):

| Comprobación | Resultado |
|---|---|
| Imágenes | 8/8 iguales |
| IRQ (ciclos) / RAM | 792/792 / 14/14 |
| Latch | 9/9 iguales (los que hay hasta el 1200) |
| Respuestas del Z80 / puertos | 1097/0 mal / 738 307/0 mal |
| E/S del Z80 | 17 242/0 mal |
| `calendar_diff` (contra `ext_w` mientras dura la captura) | 0 |
| FM en la RSP contra el chip en la CPU, con el reinicio del perro guardián (~fotograma 289) | **1 126 203 muestras iguales, 0 distintas** (`rsp_vs_c_engine_differ=0`, `c_engine_vs_cpu_differ=0`) |

`kof98.z64` de juego (`build/kof98_prod27.z64`, mapa con `tr_live7400`, FM en la RSP), en ares sin entradas: logo (541 fotogramas, 0 tarde) y luego el juego en vivo hasta el **fotograma 10 166**, donde el 68000 llega a código de cartucho sin recompilar (PC 0x0925ee, más allá de las trazas: carril A). 404 superposiciones y 341 páginas cargadas, 9 185 720 muestras al AI.

Con el intérprete 68000 de respaldo del carril A (ningún PC sin traducir para el juego), el Z80 perezoso y el YM2610 por bloques del carril C (6a6d4a6), pasadas de 20 min de ares (`tools/test_kof98_ares.py --timeout 1190`, sin entradas):

| ROM | SHA-256 (inicio) | Estático | Huecos de la caché | Fotograma alcanzado | Paradas | Muestras perdidas | Instrucciones interpretadas |
|---|---|---|---|---|---|---|---|
| n.º 2 (`build/kof98_prod33.z64`, dev 4ea494e) | ace6ebe6… | 4 645 104 | 688 | 10 860 (pasa el 10 166) | ninguna | 0 | (sin contador) |
| n.º 3 (`build/kof98_prod36.z64`, dev 6e43b9a, sin `recomp_insn_pc/len`) | 095252ed… | 4 491 632 | 834 | 15 120 | ninguna | 0 | 517 038 en 38 748 entradas, todas entre los fotogramas ~10 140 y 12 480 |
| pasada 37 (búfer de pantalla tardío y estadísticas de 32 bits) | — | 4 528 512 | 799 | 21 420 | ninguna | 0 | 659 453 en 58 719 |

`kof98-check.z64` del n.º 3 (769 huecos) y de la pasada 38 (742 huecos, con el salto de imágenes, que en la comprobación no salta): hasta el 1200, todo igual que en la 24. En concreto: 8/8 imágenes, 792 IRQ, 14 RAM, respuestas 1097/0, puertos 738 307/0, E/S del Z80 17 242/0, `calendar_diff=0` y FM 1 126 203 iguales/0 distintas. Pasa la prueba de VRAM de la BIOS (fotograma 130, 634 bloques).

Por eso el FM en la RSP va **por defecto** (`KOF_FM_RSP ?= 1` en el Makefile; `make KOF_FM_RSP=` lo deja en la CPU).

Muestras de audio contra MAME: no hay captura de muestras de `chain_live`; pendiente.

## 3. Coste por fotograma (ares)

### 3.1 Memoria (8 MB con Expansion Pak)

Pasada `build/kof98_run21.z64` (sonido en vivo; `p.bin` no se carga, `rom_resident = 0`, 128 páginas):

| Qué | Bytes |
|---|---|
| Estático (texto, datos, bss) | 4 372 416 (antes 3 464 600: +Z80 recompilado de `m1`+`sm1`, YM2610, planificador) |
| Montón antes de la caché de sprites | 2 418 664 (antes 2 789 664). Páginas del 68000 524 296 (128 × 4 KB; antes, `p.bin` entero), ROM de sonido 294 960 (`m1` 256 KB + `sm1` 32 KB), `vrom.bin` por DMA con caché de 32 KB |
| Caché de sprites | 967 bloques: 1 397 208. La prueba de VRAM de la BIOS necesita 634 |
| Libre | 133 760 de 3 949 632 de montón |

ROM n.º 3 sin las tablas `recomp_insn_pc/len`: estático 4 491 632 y 834 huecos (`kof98-check`: 4 559 744 y 769). Con las estadísticas de 32 bits (+24 KB) y el búfer tardío: 4 528 512 y 799 (`kof98-check`: 4 588 432 y 742).

Desde la compresión y el logo (`build/kof98_run24.z64`): estático 4 589 024 (+216 608: logo 3D, mezclador y `wav64` de libdragon, descompresores, `blk_pack.c`), montón 3 733 024, antes de la caché 2 424 456, **caché de sprites 741 huecos** de 1024 + 16 + 12 bytes (1 174 928). Sigue por encima de los 634 de la prueba de VRAM de la BIOS.

### 3.2c ROM n.º 3 y siguientes (medianas de ventanas de 60, µs; pasadas de 20 min sin entradas)

| Tramo | ROM n.º 3 (36) | búfer tardío (37) |
|---|---|---|
| Combates de demostración (4860-5460): 68000+Z80+YM / vídeo CPU / espera / fotograma | 45 585 / 10 904 / 8 937 / > 65 535 | 43 451 / 10 601 / 21 / 57 131 |
| 600-10 860: 68000+Z80+YM / vídeo CPU / espera / fotograma | 33 445 / 8 297 / 9 635 / > 51 240 | 31 393 / 8 287 / 20 / 42 856 |
| Fotograma alcanzado | 15 120 | 21 420 |

En la 36, `frame` se recortaba a 65 535. ROM n.º 4 (39): salto simple, a lo sumo una imagen seguida. En combate da `multi=30`, una imagen cada dos fotogramas. En 20 min llegó al 17 940, con la máquina cargada por dos compilaciones. Mediana del fotograma en 600-10 860: 42,4 ms.

**Frameskip progresivo (pasada 40, `KOF_MAX_SKIP=3`).**

- Regla: una deuda en ticks de COUNT (`TICKS_PER_SECOND`, la mitad del reloj de la CPU) frente a los 16 896 µs del fotograma de la Neo Geo. Se salta la imagen mientras haya deuda, como mucho 3 seguidas. La deuda se guarda hasta lo que paga una tanda así (4 fotogramas).
- Datos nuevos en la línea: `skips=` (imágenes según los fotogramas saltados antes de cada una) y `speed=` (fotogramas emulados por segundo y tanto por mil de 59,185606).
- Resultado en ares, con el lado de sonido exacto: el 68000 sigue siendo más lento que la Neo Geo y sale `skips=0/0/0/15` (15 imágenes por segundo).
  - Combates de demostración (4800-5520): `cpu68k` 40-44 ms, `speed` 19,2-21,6 fps (324-364 ‰).
  - Attract (6480-7260): `cpu68k` 28-30 ms, `speed` 28,5-32,4 fps (481-546 ‰).
- ROM n.º 5 candidata (`build/kof98_prod41.z64`, sonido WAV64 sin Z80 ni YM2610, músicas 21, 22, 23, 28 y 32), 7 min de ares sin entradas:
  - estático 3 512 072, 2 031 huecos;
  - llega al fotograma 24 360, sin errores;
  - combates de demostración: `cpu68k` 28,7-30,8 ms, `speed` 25,8-27,7 fps (436-468 ‰);
  - attract: 42-56 fps (722-943 ‰).
  - `kof98-check` (`KOF_SOUND_EXACT=1`, 740 huecos) da lo mismo que la 24.
- **Ni saltando todas las imágenes llega a velocidad completa.** La lógica (68000 recompilado, hardware y sonido) más el audio pasan de 30 ms en el attract y de 45 ms en combate; con mando, 60-77 ms. El techo sin imagen es 1/(`cpu68k` + `audio`): 35-55 % de la velocidad. Para el resto hace falta el plan nativo (`PLAN_NATIVO.md`).

### 3.2 Tiempo con sonido en vivo (pasada 17; µs por fotograma, medias de ventanas de 60)

`cpu68k` incluye ahora el Z80 y el YM2610, que el planificador corre dentro de `recomp_step`.

| Tramo | 68000+Z80+YM | Z80+YM | YM2610 | vídeo CPU | RSP+RDP | audio CPU |
|---|---|---|---|---|---|---|
| Título (1260) | > 65 000 | 47 075 | 28 981 | 3 452 | 3 247 | 2 767 |
| Attract (3240) | 61 750 | 29 361 | 11 667 | 10 503 | 3 248 | 2 631 |
| Combates (5160) | > 65 000 | 50 161 | 32 487 | 12 138 | 3 250 | 2 592 |
| Final (5760) | 63 907 | 28 313 | 10 973 | 6 656 | 3 248 | 2 576 |
| Sin captura (6300) | > 65 000 | 49 907 | 32 635 | 3 165 | 3 246 | 2 705 |

- El Z80 cuesta unos 17 ms por fotograma, frente a ~2,4 ms medidos aislados por el carril C (pendiente, 4).
- FM en la RSP (`KOF_FM_RSP=1`): ventanas de 1500 fotogramas, pasada 20 (RSP) frente a la 21 (CPU).
  - YM2610 en la CPU: baja de 21 189 / 29 775 / 24 418 µs a 14 673 / 19 852 / 13 550 µs (fotogramas 660 / 1260 / 1500).
  - A cambio, el audio sube de ~2 600 a ~7 800 µs: la espera a la RSP es de unos 3 500 µs por fotograma, en 3-4 lotes de 256 muestras.
  - Ahorro neto: de 1,3 a 5,6 ms por fotograma.
  - Memoria: +73 KB de estático (4 445 568) y la caché baja a 897 bloques.
  - No es exacto (sección 2), así que queda fuera por defecto.

### 3.2b Tiempo sin sonido en vivo (pasadas 10/14, ronda anterior; mediana/máximo de ventanas de 60 fotogramas)

El fotograma del Neo Geo dura 16 896 µs. Los contadores son de 16 bits: 65 535 quiere decir «65 ms o más».

| Tramo | 68000 | vídeo CPU (antes) | vídeo CPU | espera de pantalla | RSP+RDP | audio CPU | total |
|---|---|---|---|---|---|---|---|
| Arranque de la BIOS (240-480) | 49 800 | 56 000 | 49 100 | 8 600-9 100 | 11 000-11 300 | 12 300 | > 65 000 |
| Título y presentación (660-1260) | 13 000-16 000 | 8 800-11 000 | 3 000-3 150 | 10 600-13 500 | 3 241 | 3 819 | 33 760 (2 campos VI) |
| Attract (2160-4260) | 20 200-33 200 | 14 000-16 500 | 8 000-10 300 | 7 100-16 000 | 3 242 | 3 823 | 50 680-51 370 (3 campos) |
| Combates de demostración (4860-5460) | 51 100-63 100 | 16 800-17 400 | 10 600-11 150 | 4 800-7 800 | 3 242-3 360 | 4 430-5 040 | > 65 000 |
| Final (5760) | 23 600 | 12 400 | 5 720 | 1 920 | 4 564 | 3 820 | 35 536 |

- 68000: el tiempo dentro de `recomp_step`, sin el de la llamada de vídeo.
- Vídeo CPU: preparación del fotograma, `lspc_build`, color, descompresión de bloques nuevos y encolado.
- Espera de pantalla: espera a N-1 más `display_get`.
- RSP+RDP: lo que queda tras encolar, medido en serie en 1 de cada 8 fotogramas.
- Audio: `kof_audio_update` más el mezclador.

**Vídeo CPU por etapas.** Medias por fotograma, líneas `KOF VIDEO`:

| Etapa | Título (1320) | Attract (3240) | Combate (5160) |
|---|---|---|---|
| preparación (mandos, recorrido de escrituras, registro para deshacer); antes, copia de 68 KB | 297 (antes 7 053) | 451 (antes 7 281) | 647 (antes 7 355) |
| `lspc_build` (con `rdp_lspc_run`) | 2 607 | 9 358 | 8 972 |
| `colour_prepare` | 70 | 123 | 1 180 |
| descompresión de bloques | 4 | 4 | 140 |
| encolar RDP y color | 188 | 185 | 191 |
| rectángulos (piezas) por fotograma | 167 | 905 | 1 075 |

- **Por qué subía de unos 8 a 14-17 ms.** Unos 7 ms eran la copia de 68 KB de la VRAM en cada fotograma. En ares cada línea de la caché de datos que falla cuesta mucho, y la copia falla en todas: 4352 de lectura y otras tantas de escritura. Ya no existe.
- **Lo que queda en `lspc_build` viene del contenido, no de la contención con el 68000.** Para medirlo, con `-DKOF_MEASURE_WARM` se construye otra vez 1 fotograma de cada 60, enseguida y con las cachés calientes:

  | Tramo | En frío, tras el 68000 | En caliente |
  |---|---|---|
  | Título | 3 758 | 3 511 |
  | Attract | 9 367 | 9 086 |
  | Combates | 9 227 | 9 099 |

  Las cachés explican entre el 1 % y el 7 %. Los fotogramas en vivo de los combates de demostración llevan 900-1 100 piezas, frente a las 539 + 73 del banco de combate.
- Etapas de `lspc` en el attract (3240): preparación 345, SCB3 573, items 2 214, sprites 5 475, fix 689.
- **Arranque de la BIOS.** El vídeo no gasta en descomprimir (2 fallos por fotograma). Gasta en `lspc`: la prueba de VRAM usa el camino por líneas (5417 runs) y unos 3 700 rectángulos por fotograma.
- **Combates de demostración.** El 68000 es 2-2,5 veces más lento que el banco de combate de `docs/CPU.md` (26,6 ms). Falta medir por qué: superposiciones con el mapa nuevo o páginas de banco (21 827 cargas de página en la pasada).
- **Audio.** 3,8-5 ms por fotograma, porque el mezclador llena todos los búferes libres del AI.

### 3.3 Cartucho: juego y validación, compresión de libdragon

Dos cartuchos (`tools/build_kof98.sh`, `tools/build_kof98_romfs.py`):

- `kof98.z64` (juego): sin datos de validación. Lleva el logo NEOGEO (`docs/LOGO_NEOGEO.md`).
- `kof98-check.z64` (validación, `-DKOF_CHECK`): lo mismo más `ext.bin`, `irq.bin`, `expect.bin`, `z80io.bin` (las lecturas y E/S de la captura con las que se compara) y `KOF_END_FRAME`. Se construye en `build/kof98/romfs-check`, con enlaces a los ficheros del juego.

**Compresión.** Sistema de assets de libdragon (`/workspace/toolchains/libdragon`, commit f02965588: `mkasset -c 1|2|3`, `asset_load`, `asset_init_compression(2)`, descompresores MIPS en ensamblador que corren detrás de la DMA del PI). Sin pérdida: los datos que salen son los mismos bytes.

Tamaños (bytes) por nivel: 1 = LZ4, 2 = aPLib, 3 = Shrinkler. Tiempos en ares (`asset-bench.z64`, `src/asset_bench.c`; cada resultado comparado byte a byte con el original, 0 distintos):

| Fichero | Acceso | Crudo | L1 | L2 | L3 | Tiempo L1 / L2 / L3 | Elegido |
|---|---|---|---|---|---|---|---|
| sprites (C ROM decodificada) | bloques de 1 KB al fallar la caché | 67 108 864 (antes `sprites.pak` con LZ4 propio: 36 198 258) | 56,6 % | 26 050 814 (38,8 %) | 37,1 % | 134 / **197** / 1 362 µs por bloque (máx. 279 / 364 / 3 083) | L2 por bloques (`sprites.blk`) |
| `p.bin` (P ROM, 5 MB) | páginas de 4 KB | 5 242 880 | 2 897 614 | 2 062 302 | 1 665 101 | 527 / **777** / 5 370 µs por página | L2 por bloques (`p.blk`) |
| `fix.bin` | banco de 128 KB al cambiar de banco | 262 144 | 68 801 | 38 270 | 32 462 | 36 / **46** / 152 ms el fichero entero | L2 por bancos (`fix.blk`) |
| `bios.bin` | entero al arrancar | 131 072 | 33 258 | 24 179 | 21 840 | 19 / **23** / 90 ms | L2 (`asset_load`) |
| `m1.bin` | entero | 262 144 | 115 498 | 80 967 | 75 228 | 36 / **57** / 279 ms | L2 |
| `sm1.bin` (32 KB) | entero | 32 768 | 13 498 | 10 394 | 9 649 | — | L2 |
| `zoomy.bin` (64 KB) | entero | 65 536 | 2 209 | 1 797 | 950 | 11 / **17** / 22 ms (128 KB) | L2 |
| `ovl.bin` (111 grupos) | grupo al entrar | 2 152 496 | — | 697 172 | — | — | L2 por grupo, en su ventana |
| `vrom.bin` (ADPCM) | líneas de 512 B | 16 777 216 | 97,4 % | — | — | — | crudo |

Decisión, por las cifras:

- **Nivel 2 (aPLib) en todo.** L3 ahorra un 5-20 % más pero es 7 veces más lento: 1,36 ms por bloque de sprites, por encima del ≈ 0,2 ms por fallo que se pedía. L1 ocupa un 45 % más que L2 y gana poco en tiempo.
- **Acceso aleatorio: opción (a), compresión por bloque con el índice propio**, no grupos como assets sueltos (b). Formato `KBLK` (`src/blk_pack.h`): cabecera de 32 bytes, desplazamientos de cada bloque, cada bloque desde un múltiplo de 4. Lectura (`src/blk_pack.c`): DMA del bloque comprimido y descompresión enseguida con la rutina de libdragon (`decompress_aplib_full_inplace`), que va detrás de la DMA. Un fallo de sprites cuesta 197 µs de media (antes, con LZ4 propio, ≈ 0,2 ms). Con (b) cada grupo sería un fichero de DFS: búsqueda en el directorio y la cabecera de asset en cada fallo, y no ahorra nada.
- **Superposiciones (`KOVZ`):** cada grupo comprimido aparte; se lee al final de su ventana de 28 KB y se descomprime en el sitio (`recomp_ovl_call`). Un grupo que no deja el margen se guarda crudo (ninguno).
- **`vrom.bin` crudo:** se queda en 97 %.
- Los huecos de la caché de sprites ocupan 1024 + 16 bytes: el descompresor puede escribir hasta 8 bytes de más.

Tamaños: `kof98.z64` pasa de 62 849 024 bytes (sin compresión, ya sin los datos de validación) a **48 693 248 bytes (46,4 MiB)**, con el logo y el jingle (0,9 MB). `kof98-check.z64`: 49 987 584 bytes.

Comprobación: en ares, la pasada de validación (`build/kof98_run24.z64`) da lo mismo que sin compresión (2).

Fallo corregido por el camino: `dfs_rom_addr` da la dirección en KSEG1 (0xB0…), que `dma_read_async` no reconoce como cartucho y manda tal cual a la DMA. Las lecturas de bloques ya usaban la dirección del PI (`& 0x1FFFFFFF`) y palabras enteras de 8 bytes; las superposiciones no, y el grupo 16 salía mal (pasada 23). Ahora usan lo mismo.

## 4. Pendiente

**N4, renderer nativo, al estilo de MSX64: pendiente de una decisión.**

- El renderer de ahora ya dibuja tiles CI4 con TLUT en rectángulos del RDP. En lugar de colores escribe plumas: una superficie de 16 bits con `(pluma << 1) | opaco`. Después, una pasada de color en el RSP las convierte en los colores de MAME, en un búfer de 32 bpp y línea a línea, porque la paleta puede cambiar a mitad del fotograma.
- MSX64 hace otra cosa: escribe el color directamente desde la TLUT a un búfer de 16 bits.
- Los colores del Neo Geo tienen 6 bits por canal más el bit oscuro, y no caben en RGBA5551. Por eso el camino de MSX64 no puede dar la misma imagen que MAME, que es lo que compara kof98-check con el CRC de 32 bits.
- Opciones:
  - (a) dejar el CI4/TLUT de plumas y quitar la pasada de color solo en los fotogramas sin cambios de paleta, lo que sigue siendo exacto;
  - (b) aceptar 16 bits, lo que obliga a cambiar el contrato de imagen.
  
  Lo decide el coordinador.

**Sonido en vivo:**

- **Muestras perdidas:** cerrado. Las 355 737 se perdían en el anillo de 4096 de `snd_cpu` porque `kof_main.c` solo lo vaciaba al entregar un fotograma, y hay tramos en que el 68000 no entrega ninguno. Ahora también se vacía en cada actualización de 20 ms del stream (`z_run_timed`: cuando el Z80 pasa un múltiplo de 240 000 ciclos del 68000, el tick de `snd_run_slice` ya ha generado sus muestras), y el búfer del AI espera al AI en lugar de tirar muestras. Pasada 28 hasta el 1200: **0 perdidas**, 1 126 203 muestras al AI (todas las generadas, las mismas que compara `KOF_FM_CHECK`), como mucho 2030 por vaciado (fotograma 130); el resto de comprobaciones iguales. Sin tocar `snd_cpu.c`.
- **Calendario:** cerrado. El 184 era un artefacto de la comprobación (comparaba con `neo_hw_port_word`, con los bits 7-6 a 0); ahora compara con los bits de la captura (`ext_w`) mientras dura: 0.
- **Cobertura hasta el 7300:** cerrada en el host. Con el mapa de código de `tr_live7400` (traza del carril A, copiada a `build/cap/tr_live7400`; `check_chain.sh` la usa si está) y las variantes en RAM de dev (0x10045a), hwchain con el Z80 en vivo y el uPD4990A da **IDÉNTICO hasta la IRQ 6888** de `chain_live7300` (fotograma 7300), 0 bits del calendario distintos (`build/build_kof98_r27.log`). Sin `tr_live7400` el código recompilado para en el PC C11432 de la BIOS (IRQ 5955).
- **Remuestreo.** El AI va a 55 555 Hz, la frecuencia del YM2610; el remuestreador de MAME no está traducido. Las rutas son las de `neogeo.cpp`: SSG × 3,0 × 0,28 y FM × 0,98.
- **Coste.** Z80 ~17 ms y YM2610 11-33 ms por fotograma, frente a ~2,4 ms del Z80 aislado del carril C. Falta medir por qué (cachés con el 68000, porciones del planificador).
- Comparar las muestras de audio contra MAME (falta la captura).

**Para el carril A:**

- **Combates de demostración:** 52-65 ms de 68000 por fotograma, frente a 26,6 ms en el banco.

**Para el carril B (esta integración):**

- Vídeo CPU en combate ≤ 7 ms: **anulado**. Lo sustituye el renderer nativo (N4, `PLAN_NATIVO.md`). Medida del ROM n.º 2: mediana de 10,7 ms, con construcción 8 799 µs y color 946 µs. Etapas de `lspc`: `sprites` hasta 7 ms, SCB3 hasta 1,9, items hasta 2,2 y fix 0,5-1,0.
- Tiempo real. Antes hay que bajar el 68000 (y ahora el Z80 y el YM2610).
- Un fotograma que use más bloques que la caché para con error. La prueba de VRAM de la BIOS necesita 634; los huecos que quedan están en 3.1.
- Cambios de banco de paleta, sombra o fuente del fix a mitad de fotograma: igual que en el juego de capturas, no se tratan. Se cuentan en `unhandled` (13 en la pasada; ninguna imagen comprobada sale distinta).
- Mandos: la asignación definitiva la decide el usuario. Con entradas no hay referencia de MAME en esta prueba.
