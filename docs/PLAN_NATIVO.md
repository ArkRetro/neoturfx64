# Plan: KOF98 en C nativo (decisión del usuario, 6-12-2026)

Igual que Metal Slug X64: la lógica corre como C nativo MIPS y no se emula una CPU 68000. Todo sale del código de la ROM del usuario, traducido rutina a rutina y verificado contra MAME 0.264. Nada se inventa.

## Por qué

| | Ahora | MSX64 |
|---|---|---|
| Lógica por fotograma | 35–40 ms en demo, 60–77 ms jugando (68K recompilado ciclo a ciclo) | 0,5–1 ms (C nativo) |
| Sonido | WAV64, ≈1,5 ms | WAV64 |
| Presupuesto | 16,9 ms (59,19 Hz) | 16,7 ms |

## Qué cambia respecto al recompilador

1. **Contrato de verificación.** Se pasa de «idéntico en cada ciclo» a «idéntico en cada fotograma»: RAM de trabajo, VRAM, paletas, latch de sonido y entradas, comparados en cada VBlank contra MAME (tick_diff y RAM completa). Ya no hacen falta el recuento de ciclos ni el planificador por timeslices.
2. **Funciones de verdad.** Las subrutinas 68K (JSR/BSR…RTS) pasan a funciones C con llamadas nativas. Desaparecen el despacho por PC, los trozos y el RET_DYN. Las tablas de saltos se convierten en `switch` o en tablas de punteros a función, sacadas de la ROM.
3. **Registros y flags como variables locales.** Se eliminan los flags muertos con análisis de flujo, y los registros que no cruzan llamadas se quedan en registros MIPS.
4. **Memoria directa.** Los accesos a RAM con dirección conocida (estática o base+desplazamiento a 0x10xxxx) van a un puntero C. Solo el hardware (LSPC, latch, E/S, calendario) pasa por funciones.
5. **Rutinas calientes a mano.** El bucle de objetos, la lista de sprites, las colisiones, las copias a VRAM y la IA se escriben en C legible sobre las estructuras de RAM documentadas en SYMBOLS.md. Se verifican fotograma a fotograma.
6. **Hardware por fotograma.** El VBlank dispara la IRQ. El temporizador del LSPC solo se modela si la ROM lo usa, y eso se comprueba en el código. El vídeo se construye desde VRAM y SCB, como ahora, o directamente desde las tablas de objetos, cuando se demuestre que equivale.

## Riesgos (se registran, no se tapan)

- **Ralentizaciones del original.** Si en MAME un fotograma no termina antes del VBlank, el juego se ralentiza. En nativo eso no ocurre solo. Se detecta en las capturas (contador de fotogramas del juego frente a VBlanks) y, si existe, se modela a partir del ciclo medido en MAME, sin valores a ojo.
- **Código que mira el contador de rayo o depende de tiempos.** Se localiza con la cobertura de las capturas y se traduce aparte.

## Fases

| Fase | Contenido | Carril |
|---|---|---|
| N1 | Modo `--native` del recompilador: funciones, sin ciclos, flags muertos fuera, RAM directa. Verificación por fotograma en el host (hwchain por VBlank) | A |
| N2 | Hardware por fotograma: sin planificador, IRQ en VBlank, latch con snd_proto, entradas | B |
| N3 | Rutinas calientes a mano (perfil de juego con mando), verificadas con tick_diff | C (cuando cierre WAV64) y A |
| N4 | Renderer nativo (CI4/TLUT/rects, como MSX64), igual a MAME por imagen | B |
| N5 | Cobertura total: todas las trazas (attract, menús, los 38 personajes, finales), cero interpretación | todos |

Objetivo: lógica ≤3 ms, vídeo ≤6 ms, sonido ≤1,5 ms por fotograma, con 60 fps estables y frameskip solo como red de seguridad.

## Coordinación (ingeniero jefe)

**Tareas anuladas porque no encajan con el plan nativo:**
- Optimizar el 68K recompilado ciclo a ciclo y buscar el 2× entre el banco y la producción (carril A).
- Las mejoras del planificador por timeslices (`neo_sched`, líneas enteras dentro del Z80 perezoso).
- Pasar a la RSP la construcción de la lista de sprites del LSPC emulado (carril B). Lo sustituye N4.
- ADPCM en la RSP y la localidad de caché del Z80 (carril C). Lo sustituye el WAV64.

**Interfaces, cada una con un único dueño:**

| Interfaz | Dueño | Quién la usa | Contenido |
|---|---|---|---|
| `src/native/nhw.h` | B | A, C | Escrituras y lecturas de VRAM/LSPC, paletas, latch de sonido (`snd_proto`), entradas, calendario y watchdog. Una llamada por acceso de hardware, sin ciclos |
| `src/native/nram.h` | A | B, C | `NEO.ram` como `uint8_t[64K]` big-endian, macros `RD8/16/32` y `WR8/16/32`, y nombres de SYMBOLS.md |
| `tools/framediff.py` | A | todos | Comparación por VBlank contra MAME: RAM, VRAM, paletas, latch y entradas, con la primera diferencia legible |
| `kof_audio` (WAV64) | C | B | `kof_audio_latch(byte)` y `kof_audio_frame()` |

**Prioridad (usuario, 6-12-2026):** transcribir el código de KOF98 a C nativo como herramienta base del port. El generador para Windows (`tools/winbuilder`) queda aplazado hasta que el juego nativo vaya fluido a 60 fps, con sonido, animaciones y sprites correctos. Las ROM de prueba se entregan solo como `.z64`, sin el generador.

**Entregas de ROM:**
- ROM 4: prod39 (búfer tardío, 30 fps, primera partida con mando).
- ROM 5: sonido WAV64 completo (49 músicas) y frameskip progresivo. Prioridad baja: no retrasa N1 ni N2.
- ROM 6: primer arranque con lógica nativa, de la demo al título, idéntico a MAME por fotograma.
- ROM 7: combate nativo con mando a 60 fps.

**Reglas de trabajo:**
- Cada carril fusiona dev al empezar una tarea y empuja a su rama al cerrarla. El ingeniero jefe fusiona en dev con cada informe.
- Las pasadas largas de ares van en segundo plano. Para iterar se usan ventanas de 3 minutos o menos.
- Nadie toca la interfaz de otro dueño. Los cambios se piden por mensaje.

## Decisión: ciclos en modo nativo (ingeniero jefe, tras el informe del carril A, lane-a 9c612bb)

- El juego lee el contador de líneas del LSPC (`0x3C0006`) en tres puntos: `0x0A83BC` (rutina `0x0A836C`, unas 22 veces por fotograma, escribe `0x380001`), el generador de números aleatorios `0x0033A8` y `0x009E96`. Además, la IRQ1 cae a mitad del trabajo en las transiciones (546 de 6889 en chain_live7300, 464 de ellas en código de RAM `0x1008ac`).
- Por eso el modo nativo **cuenta ciclos**, con un coste bajo: una suma constante por bloque básico, sacada de las tablas de `m68k_cycles.py`, y una comparación con el próximo evento (VBlank/IRQ1) en los saltos hacia atrás y en las llamadas. Lo que sí desaparece: el despacho por PC, los flags perezosos que nadie lee, el bus genérico para la RAM y los timeslices.
- `nhw` recibe el ciclo actual del fotograma en cada lectura que dependa del tiempo (el contador de líneas). La firma la decide el carril B.
- Sin uso, según las capturas: el timer IRQ2 del LSPC (0 escrituras en `0x3C0008/A`) y, fuera del arranque de la BIOS, el pulso TP del uPD4990A y la respuesta del sonido.

## Política de pruebas (ingeniero jefe, 2026-12-07)

Cada prueba se hace una sola vez por cambio y la hace quien toca el subsistema. Un resultado se identifica por el sha (o el md5 de la `.z64`) y la captura; si ya consta, se reutiliza y no se repite.

| Qué cambia | Qué se prueba (y nada más) | Quién |
|---|---|---|
| Generador o runtime nativo (`native68k.py`, `native_rt.h`, `nat_nhw.c`, layout, flags de compilación del nativo) | 7 `check_native` en el host + `make test-native-ares` (humo, 2700 IRQ) | A |
| `nhw`, `kof_main`, `lspc`, `colour`, vídeo | `check_nhw`/`check_chain` en el host + `make test-native-ares`; las imágenes de `chain_playv` solo si toca el renderer | B |
| Audio (`kof_audio`, Opus, RSP de audio, romfs de audio) | FNV de canción completa y `kof-music-test`; ningún check de CPU ni de vídeo | C |
| Solo docs, herramientas de host o scripts | nada | — |
| Fusión de dev sin cambios en tu subsistema | nada: el dueño del cambio ya lo probó | — |

- **Las 4 comprobaciones completas en ares** (live, play, kyo_iori, vsall, más playv con imágenes) se hacen solo antes de entregar una ROM o al cerrar un hito que cambie ciclos o RAM. Las hace una vez B, sobre dev, no cada carril.
- **Playtest con mando:** solo para entregas.
- **Los 7 `check_native`:** chain_live, chain_live7300, chain_play, chain_kyo_iori, chain_kyo_iori_sp, chain_vsall y chain_playv (todas EQUAL BY FRAME).
- **Bench largo** (`KOF_BENCH_FRAMES=12300`, layout fijo): solo para afirmar una mejora de velocidad. La base de un sha se mide una vez y queda anotada en `docs/PERFORMANCE.md` (sha, md5 y cifras); quien la necesite la lee de ahí. No se miden mejoras de menos de 0,5 ms aisladas: se agrupan.
- **Tras un reinicio del contenedor** solo se repite lo que estaba en marcha y no quedó anotado.
- Antes de lanzar una prueba larga, mira `docs/PERFORMANCE.md`, `docs/TEST_RESULTS.md` y el último mensaje del carril dueño.
- **Métrica única del bench largo:** se compara siempre la misma cifra, la media de las ventanas de combate de 4920 a 17100 del registro corto (`KOF LIVE`), con la mediana de fps al lado. Una cifra de otro recorte (registro completo, otro tramo) no se compara con esta.

## Criterio de entrega de la ROM de 60 fps (ingeniero jefe, 2026-12-10)

La ROM se entrega al usuario en cuanto cumpla esto, ni antes ni después:
- Playtest de la release con el guion de siempre (`tools/playtest_kof98_ares.py`: moneda, menús y un combate completo).
- En el ares estándar (criterio revisado el 2026-12-11):
  - **todas** las ventanas de 60 fotogramas del combate (`KOF LIVE ... speed=`) a 59,5 fps o más, no solo la mediana;
  - `KOF SOUND ... ai_dry=0` en el combate y en los menús: ningún feed encuentra el AI parado (hueco en el sonido). El `ai_dry` del arranque, antes de la primera canción (ventana 180 de las réplicas), no cuenta: no hay música que cortar;
  - `music_underruns=0` en el combate, es decir, ninguna espera con la canción ya en marcha.
  - Las esperas de los primeros feeds de cada canción (`music_start_waits`) no cuentan como underrun, pero salen siempre en el informe junto a `music_underruns`. Su coste ya está en los fps de su ventana. Son estructurales: un búfer del AI pide 636-650 muestras a 16 kHz, un frame Opus da 384, y el anillo empieza vacío (PERFORMANCE, «Esperas al empezar una canción»).
- El criterio se mide solo en el ares estándar. Al lado se da el reparto de ciclos del combate de la release (instrucción, relleno de icache, relleno de dcache, write-back, no cacheado) medido con el ares de reparto (`/home/user/int-tools/ares-cprof`, README.txt), que emula igual que el estándar (mismos costes de caché) y solo dice adónde va el tiempo.
- Por cada mejora que entre en dev, el carril B recompila la release y saca esas dos cifras (TEST_RESULTS). Cuando se cumpla, se copia a `downloads/kof98x64-60fps.z64` y se avisa al ingeniero jefe en el acto.

## Hoja de ruta hasta el port completo (ingeniero jefe, 2026-12-11)

Meta: SPEC §19 (todos los personajes, escenarios, movimientos y modos; audio sincronizado; fidelidad validada; rendimiento medido; sin bloqueos conocidos; arranca en N64 real). Dos hitos, en este orden. Cada carril tiene una sola tarea a la vez, con criterio de aceptación, y solo informa con resultados.

**R1. ROM candidata para hardware real** (en curso)
1. A: layout de icache y datos medido (`tools/icache_layout.sh`, varias ventanas) + 0xAD6C a mano. Acepta: `icache_layout.py same` en release/réplica/bench, réplica m1 con todas las ventanas de combate ≥59,5, bench no peor que 257a009.
2. B: criterio de audio `ai_dry 0` + `music_underruns 0` con la canción en marcha (las esperas de inicio de canción se informan aparte); manifiesto del romfs con `ovl.bin`.
3. B, una vez sobre el commit final: 7 `check_native`, tna, skip4, 4 capturas completas, vsallv desde el id 213, réplicas m1 y vsall (fps + hash). Release a `downloads/`.

**R2. Port completo**
- N5 cobertura (C): finales de los equipos que faltan; rutina del orden de equipos de la CPU (equipo 10, 0x25) desensamblada; modo AES, «here comes a challenger» y soft DIP; capturas `chain_*` por ventanas de lo nuevo; cero PCs interpretados en todas las pasadas.
- Arranque (A, tras R1): esperas activas de la BIOS e imágenes de 170-190 ms; precarga en el tiempo libre del logo con la lista de bloques sacada de una captura de MAME.
- Hardware real (usuario): pantalla del modo bench en consola; sin esa medida el rendimiento no se da por validado.
- Documentación: PROGRESS al día al cerrar cada hito.
