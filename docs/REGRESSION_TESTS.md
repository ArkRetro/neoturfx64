# Pruebas de regresión de Pulstar

Todas comparan con MAME 0.264 sobre la ROM del usuario. Las capturas, los estados y las tablas son datos derivados:
están en `build/` y nunca en git.

## 1. Cadencia de la lógica (`tools/pul_cadence.sh`)

Comprueba la fidelidad temporal además de la imagen: en qué VBlank avanza la lógica del juego y en cuál no
(las ralentizaciones del original).

**De dónde sale (ROM).** El bucle principal está en 0x202e:
`clr.w 0x101000; addq.w #1,0x101008; jsr 0x15c8; jsr 0x14b8; jsr 0x1da6`. Después espera a que la rutina de la
IRQ1 (0x1ef6, llamada desde 0x594) ponga 0x101000 = 0xffff. La IRQ1 corre en todos los VBlank y suma 1 a 0x101004
haga lo que haga el bucle. Por eso la palabra 0x101008 cuenta las pasadas de la lógica. La única otra escritura es
0x2a3c (`move.w 0x101ac6,0x101008`, al empezar una fase), que se ve como un salto grande.

Entre dos IRQ1 consecutivas:

| Δ 0x101008 | Significado |
|---|---|
| 1 | La lógica avanzó un paso: un fotograma normal. |
| 0 | La lógica no terminó dentro del fotograma: ralentización, se repite la imagen del paso anterior. |
| >1 | Solo en los arranques y en la escritura de 0x2a3c. |

**Uso.**
- `tools/pul_cadence.sh [CAP...]` construye una vez `build/cad/CAP.mame` a partir de los `e{n}_ram.bin` de la
  captura. Cada línea es `n contador delta palabra_de_fase contador_de_fases`. `CAP.mame.sum` resume los tramos sin
  paso, con su IRQ y su fase.
- `NFD_DIR=DIR` compara IRQ a IRQ con el volcado NFD1 de nathost `DIR/CAP.nfd` (`tools/check_native.sh` con
  `NATIVE_KEEP=1`). Da EQUAL, o DIFF con la primera IRQ distinta.
- `ARES_DIR=DIR` lee el log de ares `DIR/CAP.log` del cartucho de comprobación (`KOF_LIVE=1 KOF_NSCHED=1`). Ese
  cartucho compara en cada IRQ el CRC32 de toda la RAM de trabajo, 0x101008 incluido (`src/kof_main.c`,
  «RAM differs»). Da EQUAL, o DIFF con la primera IRQ distinta.
- Por pasos sueltos: `tools/pul_cadence.py mame|nfd|compare|ares` (ver su docstring).

**El original en MAME (las 16 capturas).** Por cada IRQ, la columna dice cuántas veces el paso fue de 1, de 0 o de
otro valor:

| Captura | IRQ | Paso 1 | Sin paso (ralentización) | Otro |
|---|---|---|---|---|
| chain_boot | 2587 | 1957 | 625 | 4 |
| chain_boot_vid | 597 | 2 | 591 | 3 |
| chain_warm | 2815 | 2207 | 605 | 2 |
| chain_attract | 19672 | 16858 | 2803 | 10 |
| chain_opts_s1 | 8810 | 8162 | 638 | 9 |
| chain_play_s1 | 23970 | 20435 | 3524 | 10 |
| chain_play_s2 | 4585 | 3937 | 641 | 6 |
| chain_2p | 9182 | 8356 | 813 | 12 |
| chain_irq2 | 15749 | 13089 | 2652 | 7 |
| chain_best | 26308 | 21109 | 5190 | 8 |
| chain_easy_s2 (fase 2, LEVEL 1) | 16187 | 13143 | 3042 | 1 |
| chain_game_s2 | 20605 | 14994 | 5609 | 1 |
| chain_game_s3 | 26151 | 18556 | 7593 | 1 |
| chain_game_s4 | 22205 | 13524 | 8679 | 1 |
| chain_game_s5 | 18601 | 12301 | 6298 | 1 |
| chain_game_s6a (fase 6 hasta el jefe) | 37652 | 19312 | 18338 | 1 |

Los primeros 60 IRQ de cada arranque no tienen paso: el bucle aún no ha empezado. Con carga hay tramos de paso
alterno (`1010…`, la lógica a 30 Hz), como en chain_game_s6a a partir de la IRQ ~90. La lista completa de cada
captura, con su número de IRQ, está en `build/cad/CAP.mame` y `CAP.mame.sum`.

**El port.** Debe dar EQUAL en todas: el mismo paso de lógica en cada VBlank, las mismas ralentizaciones y ningún
cuadro único perdido ni repetido de más. Mientras la RAM sea igual en cada IRQ (`ram_bad=0` en ares, o framediff
sin diferencias en nathost), la cadencia es igual por construcción. La herramienta lo hace explícito y da el
primer cuadro distinto.

## 2. Fase 6: estados de desarrollo de la búsqueda (`tools/mame/pul_search.lua`)

Son solo herramientas de desarrollo. La prueba final siempre es una réplica desde el encendido, sin cambios en la
ROM ni escrituras en la RAM.

| Estado (`build/cov/game`) | Entradas desde el encendido | Fotograma | Situación |
|---|---|---|---|
| st140400.sta | pre6_140400.txt | después del frame_done 140400 | fase 6 (palabra 6), 3 vidas, nave en (154,117), jefe sin aparecer |
| st145000.sta | pre6_145990.txt (= s5_try15) | 145000 | 4 vidas; jefe 0x0607 con vida 5072; nave en la esquina (32,296), a la derecha del núcleo |
| st145990.sta | pre6_145990.txt | 145990 | vida 5040; el golpe de 146004 no se puede evitar |

Uso: `PUL_STATE=ESTADO`, con `tools/pul_stages.sh … ENTRADAS F+1`. La predicción de peligros de la búsqueda está
traducida de la ROM: 0x0604 en 0x2a0ae, 0x0605 en 0x2a236, 0x0606 en 0x2a4d4, el ángulo con 0xb456 y la tabla
0x171c, y 0xbafe. `PUL_PREDCHECK=1` la contrasta fotograma a fotograma: es exacta en los fotogramas en que el objeto
se mueve.

## 3. Partida completa desde el encendido (MAME 0.264)

Prueba permanente: una sola partida, de la fase 1 al final, reproducida desde el encendido y sin estados
guardados (`tools/pul_replay.sh INPUTS 197008`). Las entradas no van en git: quedan en
`build/cov/game/full_197008.txt` del worktree.

| Tramo | Cuadro | ramsum (repetición = búsqueda) |
|---|---|---|
| Fase 6 (jefe 0x0607) superada | 142662 (palabra 6), comprobado en 143262 | f584da40 |
| Fase 7 | 159126 (palabra 7), comprobado en 159726 | 4865829f |
| Fase 8 (penúltima) | 176760 (palabra 8), comprobado en 177360 | d1be633c |
| Última fase y final | 193008 (estado del jugador de la BIOS 0x10fdb6 = 0), sin pulsar nada | 21e13963 en 197008 |
| Final entero, récords y attract (captura `chain_ending`) | 201000 | 13e5231f (solo repetición) |

Jefe de la fase 6: desde la esquina (32,296), los eslabones 0605 p2 y p3 cierran todas las salidas salvo la de
arriba, y p1 llega a y=32 hasta que la cadena baja (y entre 42 y 73, ciclo de unos 620 cuadros). La ruta es
`PUL_PLAN="-150 L150"` y después seguir el núcleo sin bajar de y=148 (`tools/pul_obs.sh` "T", y la búsqueda
con `PUL_TRACK_YMAX=148`).

Final sin pulsar nada (docs/COVERAGE.md, «Pulstar: el final tras el último jefe»): pantalla en blanco, vuelo y
créditos del equipo, contador a 10, ENTER YOUR INITIALS, GAME OVER, BEST PILOTS y attract. La reproducción de este
documento se comprobó en el 197008, a mitad de los créditos. La captura `chain_ending` llega hasta el 201000 con las
mismas entradas, porque después del 193008 no cambian.

### El port frente a esas capturas (nathost desde el encendido)

`NATIVE_FD_C=1 tools/check_native.sh CAPTURA` (sin estados guardados; las ventanas empiezan a compararse en su IRQ 0,
el mismo ciclo de MAME tras el reinicio del watchdog del cuadro 290). Todas en `tools/native_traces_pulstar.txt`.

| Captura | Cuadros | Resultado | Tiempo |
|---|---|---|---|
| chain_game_s6a | ventana hasta el 145998 | EQUAL BY FRAME | 1 min 45 s (con traza) |
| chain_game_s6b | 140000-143262 | EQUAL BY FRAME | 50 s |
| chain_game_s7 | 142662-159726 | EQUAL BY FRAME | 72 s |
| chain_game_s8 | 159126-177360 | EQUAL BY FRAME | 76 s |
| chain_game_s9 | 176760-193100 | EQUAL BY FRAME | 75 s |
| chain_ending | 193008-201000 | EQUAL BY FRAME | 65 s |

El `init_sram.bin` de una captura de ventana es la RAM de respaldo en la IRQ 0 de la ventana
(`tools/mame/capture_chain.lua`), no la del encendido: nathost no la carga con `NATHOST_FIRST_CYC`. Cargada,
la BIOS arranca con la RAM de la fase 7, no hay reinicio del watchdog y la ventana no se encuentra nunca.
