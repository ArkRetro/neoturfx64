# Siguientes pasos (6-12-2026)

Por carril; cada uno en su worktree (`/home/user/kof-a`, `kof-b`, `kof-c`).

## Carril A — CPU 68000

0. Hecho: Z80 perezoso (`sched_lazy`, activo por omisión, CPU.md §8): exacto en todas las capturas; en `kof98.z64` el Z80 baja de 14,67 a 3,32 ms por fotograma. El carril B lo recibe al integrar `neo_sched.c`.

1. Combate a tiempo real: 18,50 ms de mediana por fotograma (objetivo ≤ 12 ms). Perfil en `CPU.md` §7: código de los trozos 45 %, capa de memoria 32 % (esperas de caché de instrucciones al entrar), `snapshot` 3,6 %, grupo de superposición 21 en cada fotograma.
2. Hecho: intérprete de respaldo (CPU.md §9), ningún PC sin traducir para el juego. Cobertura hecha en parte (CPU.md §9): `--static` (+28 927 instrucciones), `tr_live14000` (attract hasta 14 000, incluye 0x0925ee), `tr_kyo_iori` como traza caliente; 0 instrucciones interpretadas en todas las capturas. Falta: tablas de saltos de palabra, más combates como traza caliente, y que `kof_main.c` (carril B) imprima `m68k_interp_insns` en ares.

3. Modo nativo, NAT ≤ 5 ms por fotograma en combate (`kof98-native.z64` en modo bench; CPU.md §10, «Velocidad del código nativo»). Hecho: accesos relativos a A5 directos (combate 15,2 → 14,8 ms), lecturas relativas al PC como MAME, cobertura arc9, attr, arcj, arck2, vs10 y los finales, lecturas de BIOS/SRAM/P ROM sin glue, caché de `nat_find`, salto del bucle de espera, d0/d1/a0/a5/a7 y la cuenta de ciclos en s0-s5, la cuenta sincronizada dentro del bus, `nat_w16_hot` en línea y el orden del código caliente en `.text` por perfil (`tools/hot_layout.sh`; con él el combate no baila con cada cambio). Bench largo de 12300 fotogramas (combates 4860-5400 y 9780-12300). Probado y descartado: la base de los accesos a RAM comprobada una vez por tramo con MOVEM fusionado (combate 0,1-0,8 ms más lento en las tres variantes; CPU.md §10). Hecho sin cambio medible: LSL/LSR/ASR inmediatos con banderas en locales. Regresión de 3831ab3 en ares (chain_playv, IRQ 523) corregida: `-fipa-ra` de GCC quitaba escrituras de la cuenta de ciclos en s5 alrededor de llamadas a funciones del mismo archivo; el código generado se compila siempre con `-fno-ipa-ra` (`NAT_GREG_CFLAGS`, CPU.md §10). Cada cambio pasa también `make test-native-ares` (chain_playv hasta 2700 en ares) y, antes del push, los 4 chequeos completos en ares (INTEGRATION.md §1.6.1). Siguiente: `nhw_vram_data_w` en línea (pedido al carril B).

4. Pulstar, superposiciones del código nativo (CPU.md, «Superposiciones del código nativo de Pulstar»). Hecho: 1407 funciones, 406 residentes, 449 grupos en 32 ventanas colocados por el orden real de uso. Con el sonido exacto: `cache_slots` 955 y comprobación exacta sobre `chain_play_s1`. Pendiente:
   - En el arranque (IRQ < 300) hay una IRQ con 19 cargas, 16,7 ms en ares. Cuenta como presupuesto de cuadro en la fase de velocidad.
   - Hecho con `chain_2p` y `chain_best`: 1456 funciones, 11 capturas EQUAL BY FRAME, 4935 cargas (CPU.md). Con las capturas de las fases 5-9 y el final: sacar sus trazas y sus órdenes (`NATHOST_OVLSEQ`), volver a correr `tools/ovl_place.py` con todas y dar las cargas por fase, también las de las fases que no estén en el perfil.
   - Medido al comprobar las imágenes por bandas (TEST_RESULTS.md): con el mismo código, mover 0xe60 bytes el texto de después de `kof_main.o` y crecer 16 KB el `.bss` cambia el tiempo de `nhw` un 19 % y el del cuadro un 4,4 % en `chain_play_s1`. El orden del código y de los datos (como `tools/hot_layout.sh` en KOF98) es una de las cosas a medir en la fase de velocidad.
   - Los fotogramas de la BIOS con el registro partido (277 y 527) tardan más de 0,5 s en ares (TEST_RESULTS.md): cada armado de banda rehace el registro entero.

## Carril B — vídeo, integración y cartucho

Hechos: compresión con libdragon, logo NEOGEO 3D, FM en la RSP por defecto, mandos de `CONTROLES.md` y `calendar_diff` contra la captura. Esta ronda:

- muestras perdidas a 0;
- pantalla del final sin la aserción;
- intérprete del carril A integrado: ROM n.º 2 y n.º 3, y su contador en la línea periódica;
- modo DEBUG del carril C enganchado;
- búfer de pantalla tardío (espera de 9,6 a 0,02 ms);
- imagen y simulación aparte (`steps`/`multi`, 30 fps de imagen como mínimo);
- estadísticas de 32 bits;
- prueba con el mando (`tools/playtest_kof98_ares.py`).

1. N2 (`PLAN_NATIVO.md`): `nhw.c` y `KOF_NATIVE` hechos. Validado en la N64 (ares) con `kof98-native-check.z64` (INTEGRATION.md §1.6.1): chain_live, chain_play, chain_kyo_iori y chain_vsall (8000 fotogramas de `tr_cov_vsall1`) con 0 diferencias en ciclos y RAM de cada IRQ, imágenes, lecturas del exterior y latch, con el código de `HOT=1 tools/gen_native.sh` (dev dcaf503). Falta:
   - el vídeo por IRQ: hecho en `chain_playv`, `chain_livev`, `chain_kyo_ioriv` y `chain_vsallv` (VRAM, paleta y latch iguales en todas las IRQ: 10 588, 5590, 4088 y 7588);
   - el código interpretado en combate con el mando (carril A): 178 548 instrucciones en la prueba con el mando de dev dcaf503 (51 376 con cadf98d, otro rival), código que no está en las trazas. Las cargas de superposición en combate ya están resueltas: máximo 8 en una IRQ tras el arranque, antes unas 5 por IRQ (INTEGRATION.md §1.6.1).
2. N4: renderer nativo al estilo MSX64 (CI4 + TLUT, rectángulos, modo solo cuando cambia), igual a MAME imagen a imagen. Sustituye a la optimización del LSPC emulado (anulada). Hecho: un registro por run (CPU 8,19 → 7,35 ms), el zoom completo sin tablas (→ 7,03 ms) y la caché de color por paleta (→ 6,19 ms; ya no hay fotogramas de 1,85 ms de color). `item_lines` en la RSP medido y apagado (`KOF_RECTS_JOBS`, VIDEO.md). Pendiente: CPU ≤ 5 ms. Por lo medido (VIDEO.md, paso 3), lo que queda son fallos de la caché de datos al recorrer los tramos (≈ 280 ciclos por vuelta), el sumidero de registros (≈ 0,86 ms, sin tocar) y la capa fix (caché por filas: bench 0,69 → 0,37 ms, nativo 1,10 → 0,95 ms; VIDEO.md). Combate de demostración nativo (4860-5400): VID 9,0 ms y RSP+RDP 6,9 ms, con ≈ 1,7 veces los registros del bench; sin `vundo` VID 8,8 ms. Lo que más pesa es la etapa de sprites (≈ 4 ms, ≈ 1000 registros). En ares no la bajan ni los registros compactos ni los registros con caché (VIDEO.md); hay que medir en hardware. Objetivo ≤ 6 ms pendiente. Parones del arranque (entrega de fotogramas con IRQ1 enmascarada, lecturas del TP) resueltos (INTEGRATION.md §1.6); los fallos de sprites con aPLib de los fotogramas 133-135 se aceptan; la precarga en tiempo libre está hecha pero no encuentra tiempo libre mientras el nativo no llegue a tiempo real.
   - Comprobado imagen a imagen en la N64: 4400 fotogramas seguidos de combate (3600-7999 de `chain_play`) iguales a MAME con CRC exacto (`KOF_CHECK_PICTURES`, INTEGRATION.md §1.6.1). Falta lo mismo en otras entradas (otros personajes y escenarios: `chain_vsall`).
   - Velocidad de `nhw` (PERFORMANCE.md): de 45-258 ms a 4,4-5,5 ms por fotograma en combate, con ≈1,2 ms de instrumentación. Falta para ≤2 ms: cada acceso de E/S cuesta ≈2,5 µs, casi todo en fallos de caché entre el código nativo y `nhw` (envoltorios `mr*/mw*` del carril A con `acc_take`, `access_time` y `rearm` por acceso, más la propia ruta de `nhw`); publicadas en `nhw.h` las escrituras calientes en línea (`nhw_vram_addr_w`, `nhw_vram_data_w`, `nhw_vram_mod_w`, `nhw_pal_w`, `nhw_watchdog_w`, con el ciclo exacto como argumento y la ruta lenta solo en un cambio de línea o fotograma); falta que el código generado del carril A las llame en lugar de `mw16`/`mw8`.
   - Ahora (lane-b, bench corto del combate de demostración): `nhw` en 0,24 ms por fotograma. Las escrituras de VRAM y paleta en línea sin ruta lenta por línea; sin copia de VRAM por fotograma (la imagen se arma sobre `NEO.vram` deshaciendo solo las escrituras de líneas visibles y las del mapa fix); el calendario sin divisiones por vuelta; `line_run` sin cortes por el RTC. Bench largo (12 300 fotogramas, orden fijo de dev): `nhw` 484 → 236 µs, `cpu68k` 13 901 → 13 772, `video_cpu` 7073 → 7146. Las lecturas por `nhw_r16`/`read16` en combate son ≈900 por fotograma de P ROM y banco (que el código nativo ya resuelve con `nhw_rom_ptr`), 1 de 0x320000 y 3 de VRAM: no hay más que ganar ahí.
2b. Velocidad tras nativa3 (encargo del ingeniero jefe, 2026-12-07; el usuario la ve lenta en consola real). Perfil del bench corto de 783efef (`KOF_PROF=4920,5400`, `build/ares-nprof_base.full.log`):
   - nativo 68000 ≈28 %, con `nat_w16_bus_c` en 10,7 % (carril A);
   - Opus ≈17 % (carril C);
   - vídeo ≈11 %: `decompress_aplib_full_fast` 4,8 % (bloques de sprites y páginas de la P ROM), `lspc_build_path` 3,7 %, `rdp_lspc_run` 1,8 %, `log_lines` 0,5 %, `nhw_frame_state` 0,4 %, `fix_emit_rows` 0,4 %, `spr_cache_pinned` 0,3 % (la medida de `pinned_max`).
   Partes del vídeo en el bench largo Ln3 (por imagen construida): build 5,67 ms (prep 0,28, scb3 0,70, items 0,91, sprites 3,06, fix 0,65), copy 0,84, colour 0,35, decode 0,22.
   Pendiente, en este orden:
   - (1) fix sin comparar filas: hecho (4d599a6, `video_cpu` −543 µs en el bench largo; probado con las 4 capturas y con `KOF_CHECK_SKIP=3`).
   - aPLib: lo gordo son las superposiciones nativas (1,55 % de media, ráfagas del 4-5 %; carril A), no los sprites (0,63 %); PERFORMANCE.
   - (2) runs de item_lines directamente en el registro de 32 B: el coste de `rdp_lspc_run` son las 7 escrituras no cacheadas por run; escribir por la caché de datos (0x0D + 0x15, o write-back al final) sale más lento en ares y se descarta. Queda probar a escribir el run en su sitio desde item_lines (el run se alarga con items posteriores del mismo sprite).
   - (3) log_lines y el deshacer de `nhw_frame_state`.
   - (4) build_sprites.
   - (5) P ROM: hecho (cee5166): reloj, `p.blk` en LZ4 y 156 páginas en la release con 701 huecos de sprites (PERFORMANCE, «Caché de páginas»). La caché única de sprites y páginas se valoró y no se hace.
   - (6) Que la lista highpri del mezclador entre siempre en la RSP (hallazgo de C2: el mezclador esperaba a `rsp_rects` y al fence del pase de color). Esperar al RDP con un comando del overlay de color que se vuelve a ejecutar no cambió nada en ares y se descarta. Hecho: `rsp_rects` se para en cada envío al RDP cuando la lista highpri lo pide o cuando el envío tendría que esperar al RDP, y RSPQ_Loop lo vuelve a ejecutar desde ahí (todo su estado pasa al estado guardado del overlay). Los comandos al RDP son los mismos; PERFORMANCE, «Audio en los fotogramas sin imagen».
   - (7) Imágenes con muchas escrituras de VRAM (cambios de escena): una pasada por el registro en vez de tres antes de construir y sin el recuento de `build_sprites`, unos 28 → 21 ms (PERFORMANCE, «Imágenes con muchas escrituras»). Queda: `build_sprites` reconstruye todo en cada imagen (39 ms en las imágenes del arranque sin escrituras) y su reparto de las escrituras en listas.
   - (8) Escrituras de VRAM del 68000 (`nat_w16_bus`, 9,4 % del combate, unos 170 ciclos por escritura; PERFORMANCE, «Reparto de ciclos por instrucción»). Hecho (P1): sin entrada en el registro las anteriores a la primera línea fuera del mapa fix. Siguiente (P2, con el carril A): llamada directa `nat_vram_w` para las escrituras con dirección constante, sin el despacho genérico (unos 40 ciclos por escritura). Lo más grande que mide el reparto es del carril A: el relleno de la caché de instrucciones es el 37,8 % de la CPU del combate.
   - (9) Arranque (fotogramas 120-540, 32-50 fps). Hecho: imágenes quietas, que no se construyen cuando nada ha cambiado (PERFORMANCE, «Arranque e imágenes quietas»); pasa a 42-66 fps. Queda:
     - la CPU del 68000, unos 20 ms por fotograma de E/S de la BIOS (`nat_w8_bus_c` y `read16`): carril A, después del layout;
     - las dos imágenes con unos 640 bloques nuevos (170-190 ms): adelantar su decodificación al tiempo libre del logo NEOGEO (unos 9 ms por fotograma durante 9 s, como en MSX64), con la lista de bloques sacada de una captura de MAME. Pendiente de proponer.
     - Contar aparte la decodificación de arranque de canción: hecho por el carril C (`music_starts`, b6b2b93).
   - (10) Criterio de 60 fps con réplicas exactas de playtests (`make KOF_REPLAY=<ares.log>`, PERFORMANCE, «Color en la CPU en el playtest»): las entradas en tiempo real dan un combate distinto en cada ejecución. Hecho: la tabla de color de 3 bytes (853 ids; el playtest 1 llegaba a 744 y caía a la CPU). Réplica de m1: mínimo 59,32 fps en la ventana 4260, la única por debajo de 59,5. Esa ventana es CPU del 68000 (carril A2). Queda:
     - grabar 2-3 playtests completos con `KOF_PAD_LOG_MAX` grande (el de m1 se corta en el fotograma 6284) y dejarlos como juego de réplicas del criterio;
     - por encima de 853 colores o de 8 bandas, el color sigue yendo a la CPU;
     - hecho `chain_vsall` (mandos de la captura, latch igual a MAME): combate mínimo 62,47-62,64 fps, 0 ventanas por debajo de 59,5. El «underrun» de la ventana 1620 era una espera al empezar la canción del asalto; ahora se cuenta aparte (`music_start_waits`), con `ai_dry` y `music_underruns` a 0 (PLAN_NATIVO, criterio revisado). Faltan los demás personajes: la pasada entera `tr_cov_vsall1` (492 707 fotogramas, unas 4 h y media en ares a 32 fotogramas por segundo) con un lanzador sin el final de `playtest_kof98_ares.py`. Su contenido, más allá del fotograma 8000, no está comprobado contra MAME.
   Reglas: ni un byte más de heap ni de estáticos, `cache_slots` ≥ 854 en la release, `check_nhw`/`check_chain`, `make test-native-ares`, CRC de imagen de las 4 capturas y un bench.
3. ROM n.º 5: WAV64 + frameskip progresivo (`build/kof98_prod41.z64`), con las músicas que caben (la selección del carril C).
4. Captura de `chain_kyo_iori_sp` con las cajas del modo DEBUG: hace falta reproducir entradas, pendiente.
5. Moneda: el botón lo fija el usuario (`CONTROLES.md`; hoy Z).
   Free Play: la release lleva `KOF_DSW` 0xbf (CONTROLES.md). `chain_vs2p` ya la pasó el carril A con su código final (EQUAL 9700/9700). Falta, con el commit del carril A: `check_native` de `chain_vs2p_fp_boot` y `chain_vs2p_fp_vs` y la réplica en ares de `chain_vs2p_fp_vs` con los dos mandos (latch igual a MAME, fps del versus). Esas dos capturas están enlazadas en `build/cap` desde el árbol del carril C.
6. Medida en consola real: el panel DEBUG (L + R) de `kof98.z64` y `kof98-native.z64` muestra los ms por fotograma cada 30 fotogramas y el modo bench deja una pantalla fija con medianas y máximos (`CONTROLES.md`, «Modo bench»). Falta la foto del usuario (flashcart o MiSTer).
7. r1e (`downloads/kof98x64-r1e-freeplay.z64`, md5 `4c1a2f81`) es r1d más lane-a a610850 (dev 003ce35). Lleva:
   - el salto de como mucho una imagen seguida (`KOF_MAX_SKIP=1`);
   - el +1 de fase de 0x3c0006;
   - la pantalla de opciones y la FlashRAM.

   Comprobado: los 10 `check_native` dan EQUAL BY FRAME. Las réplicas de m1 y de `chain_vsall` no tienen ninguna ventana de combate por debajo de 59,19 Hz (PERFORMANCE).

   Coste en memoria: `static` 4 763 896, `page_slots` 141 y `cache_slots` 701. El coordinador aceptó el coste de la FlashRAM el 2026-12-11.

## Carril C — audio

- Validación por tick (SPEC §13):
  - ya están las cajas, los proyectiles, la parada y el aturdimiento por
    golpe, y la entrada de la IA (`SYMBOLS.md`);
  - queda separar en +0x125 si es aturdimiento por golpe o por bloqueo (hace
    falta una captura con bloqueos), y +0x1d4;
  - queda comprobar con una imagen renderizada dónde caen en pantalla las
    cajas que dibuja el panel;
  - después, `tick_diff` sobre `kof98.z64` en ares, volcando las zonas en
    cada IRQ.
- Modo DEBUG:
  - el carril B tiene que enganchar `src/kof_debug.c` en `kof_main.c` (API
    en `kof_debug.h`);
  - pendiente del SPEC §14: el registro de errores y la detección de
    desbordamientos y bloqueos.
- `tools/check_chain.sh`, para el carril A: pasa a `recomp68k.py` dos
  `--cover` seguidos, y el segundo sustituye al primero (`nargs='*'`). Se
  pierde `tr_live` si está `tr_live7400`. `tick_diff.py` los pasa en un solo
  `--cover`.

1. Coste del sonido dentro de `kof98` (`AUDIO.md` §7.7).
   - Hecho (exacto):
     - YM en bloques entre accesos;
     - caché de V-ROM asociativa;
     - FM sin esperar a la RSP;
     - pares del AI hechos al completar el FM.
   - Coste por fotograma, en el attract:
     - YM: de 16,3 a 4,1 ms;
     - Z80 (perezoso): 2,9 ms;
     - espera a la RSP: de 4,0 ms a 0;
     - `audio_feed`: de 3,9 a 2,7 ms.
   - No se cumple siempre el objetivo de Z80 + YM ≤ 6 ms.
   - Siguientes palancas:
     - ADPCM-A/B en la RSP;
     - la ruta del AI en enteros, si se prueba exacta;
     - el bucle de la BIOS en el arranque.
2. Validar en ares el generador por bloques con `KOF_FM_CHECK`.
   - El cartucho de validación con el recomp nuevo cae en el fotograma 130:
     falta caché de sprites (`cache_slots` 624). Es del carril B.
   - En el host ya es idéntico (`ym_block_check.c`).
3. Captura de un reset con el YM sonando; prueba en ares de `FmeCmd_Reset` (con el carril B).
4. Muestras perdidas en el arranque: siguen 355 737 con el tick de 20 ms y el vaciado en cada fotograma (`INTEGRATION.md` §4).

## Después

- Perfil de 4 MB (SPEC §8): estudio de viabilidad.
- Modo DEBUG (SPEC §14).
- Validación diferencial por tick con variables del juego (SPEC §13).
- Sistema de compilación (SPEC §18, `docs/BUILD.md`): `build.sh`, `build.bat` y `tools/winbuilder` hechos (carril C). Falta:
  - generar el `.exe` con la `kof98.z64` final del carril B (`tools/winbuilder/build.sh`);
  - probar `build.bat` en un Windows real, con WSL2 y con Docker Desktop;
  - probar la imagen de `tools/docker/Dockerfile` con red.
- Hardware real: fotos de los cartuchos de medición en MiSTer.

## Para llevar a KOF98X64

Cambios en código compartido hechos al portar Pulstar. Son correctos según
MAME 0.264, pero cambian lo que hace la build de KOF98. Cuando se lleven a
KOF98X64 hay que pasar sus comprobaciones (`make check`, `check_chain.sh`,
`check_native.sh` con chain_live / chain_live7300 / chain_play,
`kof98-native-check.z64` en ares), porque aquí no se pueden correr:

* Reparto de las escrituras de VRAM en `nhw_frame_state` (`lspc_state_t.wsplit`, `lspc_wpool`) y SCB1 aplicado de
  una vez (PERFORMANCE.md, «Paso 4: armado `lspc`»). Es código compartido: cambia el armado de KOF98. Para llevarlo:
  `kof98-native-check.z64` con `chain_playv` y `chain_play_pic` en ares (imágenes, `lspc_check_wsplit`).

* Escrituras de SCB3 o del modo a mitad de imagen por el camino de sprites de `lspc.c` (`build_sprites` con `stop`,
  `item_t.aad`; PERFORMANCE.md, «Paso 5»). Código compartido: en KOF98 esas imágenes dejan de ir por `build_lines`.
  Para llevarlo: `make check` (compara el camino por líneas con el de sprites en todas las imágenes capturadas) y
  `kof98-native-check.z64` con `chain_playv` y `chain_play_pic`. `tools/test_lspc.c` tenía un inicializador sin
  `wsplit` que ya no compilaba con `-Werror`; arreglado aquí.

* **Error de corrección.** NMI del Z80 por el `input_merger` (`audionmi`) con los `synchronize()` de MAME
  (`src/audio/snd_cpu.c` `mg_in`/`mg_update`/`nmi_input`, `tools/recomp/hwz80.c`, `tools/recomp/hwsnd.c`
  `sync_cb`, `src/neo/neo_sched.c` `sched_zero_time`; docs/CPU.md, «NMI del Z80»).
  * El problema: el modelo daba la NMI con `latch_written && nmi_enabled` al instante. En MAME cada cambio del
    latch (`in_w<0>`), de `audio_cpu_enable_nmi_w` (`in_w<1>`) y la salida del merger (`set_input_line(NMI)`) pasan
    por temporizadores de retardo cero que vencen por orden de tiempo. Una lectura del puerto 0 del Z80 (hora Z80
    posterior) y una escritura del 68k (hora anterior) se aplican en el orden de sus horas: el merger queda con
    in0=0 y el latch escrito, y el Z80 ya no recibe NMI. En Pulstar pasa en el fotograma ~65400 y cambia la fase
    del temporizador del YM: `chain_game_s5` fallaba en el fotograma 15207 (IRQ2 tras `subq`).
  * Estado inicial: `m_initval` todo alto; `machine_reset` hace `in_w<1>(0)` y el `init_callback` del latch
    (`synchronize` en `device_start`) `in_w<0>(0)`: el merger empieza a 0.
  * `tools/recompz80.py`: las instrucciones IN también cierran las tiradas rápidas (aborto tras leer el puerto 0),
    para que el Z80 recompilado y el intérprete tomen el mismo camino. Hay que regenerar `kof98_z80.c`.
  * Para llevarlo: las comprobaciones de sonido de KOF98 (`KOF_SOUND_EXACT=1`, E/S del Z80, respuestas).

* **Error de corrección.** `tools/native68k.py` `localize()`: conjunto sucio en
  los `goto` a mitad de instrucción.
  * El problema: una instrucción cuyas líneas saltan (`goto L_...`, un `Bcc`) antes de un punto de sincronía de la
    misma instrucción (la llamada de cola de la siguiente, fuera del cuerpo) daba al destino el conjunto sucio del
    final de esas líneas, vacío tras la sincronía, y no el del salto.
  * Consecuencia: las llamadas, los check points y las vueltas de después no volcaban los registros escritos antes del
    salto. El gestor de la IRQ guardaba un valor viejo: en Pulstar, `d4` en `nf_00C39C` (0xC40A → 0xC5A0) dejaba
    pila muerta distinta, `ram_bad` 107 en `chain_play_s1`.
  * El arreglo: el destino toma el conjunto del salto (`dexit`).
  * En KOF98, `kof98_native.c` generado con las trazas `tr_*` de kof-b (6252 funciones), antes y después, difiere en
    una sola línea, que añade el volcado de `R.z`. Falta pasar sus comprobaciones.

* Colocación de las superposiciones por el orden real de uso (`tools/ovl_place.py`, `native68k.py --ovl-place`,
  `NATHOST_OVLSEQ` en la compilación `NAT_OVL_HOST`; docs/CPU.md, «Superposiciones del código nativo de Pulstar»).
  * Sin `--ovl-place`, `kof98_native.c` y los grupos salen iguales. Lo de `native_rt.h` es solo del host.
  * En Pulstar dejó las cargas en 4 427 frente a 52 612 con la colocación por perfil. Lo que KOF98 m1 5160 perdía en
    cargas repetidas (10 ms) puede ser lo mismo.
  * Para llevarlo: sacar los órdenes de las capturas de KOF98 con `NATIVE_OVL=1` y `NATHOST_OVLSEQ`, correr
    `ovl_place.py` y comparar las cargas con `KOF NATOVL` en ares.

* Imágenes por bandas cuando el latch del sistema cambia a mitad de fotograma (`src/kof_main.c` `band_build` y
  `band_colour`, `src/rdp_lspc.c` `rdp_lspc_draw_rows`; docs/CPU.md, «Imágenes con el latch del sistema cambiado a
  mitad de fotograma»). Es código compartido: en KOF98 cambia las imágenes de sus fotogramas `unhandled` (15-17).
  Con `nhw.c` `split_log` (solo en el código nativo), los fotogramas `lost` (4-5) también se arman enteros.
  * **Comprobación obligatoria al retomar KOF R2:** `kof98-native-check.z64` con `chain_playv` y con
    `chain_play_pic` (las 4406 imágenes), en ares. Aquí solo se pasó `kof98-check.z64` (TEST_RESULTS.md).
  * Al pasar `kof98-check.z64` con el árbol de Pulstar (`make BUILD_DIR=buildk98 GAME=kof98`, los datos de kof-c) salieron dos cosas de KOF98, sin tocar aquí:
    * `CPU_OVL_EXTERNS` del Makefile todavía nombra `__ctzdi2`. Desde 690fbc8 (`m68k_rt.h` sin `__builtin_ctz`) los grupos ya no lo usan y `link_cpu_overlays.py cfg` para. Para la prueba se pasó la lista sin él en la línea de `make`.
    * Con `KOF_FM_CHECK=1` el estático es 4 732 784 ya antes de las bandas. Quedan 564 huecos de caché de sprites y la prueba de VRAM de la BIOS (fotograma 130) necesita 634: «sprite cache or RDP command buffer full». Sin `KOF_FM_CHECK` quedan 652 huecos y pasa.
    * Un `BUILD_DIR` con guion no enlaza: `n64.mk` no cambia el `-` en el prefijo de los símbolos del microcódigo de la RSP.

* `tools/m68k_mame_irq.py`: el recorrido del microcódigo se salta la rama
  de violación de privilegio en `ori/andi/eori #,sr` y `move <ea>,sr`
  (fase 1); las tablas regeneradas tienen otro `IRQPOINTS_MD5`.
* Lectura de más de MOVEM de memoria a registros: el 68000 lee una palabra
  más tras la última (MAME 0.264 `m68000-sdf.cpp`, `movem_*_list`: N+1
  lecturas en .w y 2N+1 en .l). Está en `tools/recomp/m68k_interp.h` y en
  `tools/recomp68k.py`, así que cambia el código generado y el registro de
  accesos de E/S.
* `read_inputs` de `tools/recomp/nathost.c` y `tools/recomp/hwchain.c`:
  hasta 65 536 cambios de entrada, y error si hay más (antes se paraba en
  4096 sin avisar).
* Caché de filas del fix (`src/kof_main.c`, `st.follows`): un cuadro con
  escrituras perdidas para lspc ya no cuenta como continuación del
  anterior.
* IRQ2 (temporizador de posición de pantalla) en `src/neo/neo_sched.c`,
  `src/native/nhw.c` y `src/native/nat_nhw.c` (docs/CPU.md, «IRQ2»).
  KOF98 no la usa, pero pasa por el planificador.
* **Guardado al GAME OVER** (`src/kof_main.c` `frame_cb`, `NEO.slot_lo`, `slot_hi`
  y `sram_slot_w` en `src/neo/neo_hw.h`, `src/native/nhw.c` y `src/neo/neo_hw.c`;
  docs/CONTROLES.md).
  * El problema: pedir el guardado solo al entrar en 3 el byte de modo
    0x10FDB6/7 y al salir de 3 no recoge lo que el juego guarda. La BIOS copia
    la zona de trabajo a la ranura de la RAM de respaldo después, en
    SYSTEM_RETURN (`0xc112d2` → `0xc12322`, bucle `0xc1235e`-`0xc12368`). En
    Pulstar eso son la tabla de récords y los contadores de partidas.
  * **KOF98 puede tener el mismo hueco** con lo que guarde en su zona
    (cabecera 0x10e/0x112). La BIOS es la misma, así que la copia también.
  * Falta medirlo con una captura de KOF98 que pase por un GAME OVER: qué
    cambia en las `e*_sram.bin` y en qué interrupción. Después, llevar allí
    la tercera petición.
