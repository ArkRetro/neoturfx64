# Mando de N64 (decisión del port, no traducida)

La asignación es una decisión del port, una por juego: las macros `PAD_NEO_A`…`PAD_NEO_D` y `PAD_COIN` de
`src/kof_main.c` (`read_pads`), elegidas con `GAME_<JUEGO>` (Makefile `GAME_DEFS`: `-DGAME_PULSTAR`,
`-DGAME_KOF98`). Los bits llegan a los puertos del 68000 sin búfer ni latencia añadida.

## Neo Turf Masters (`turfmast.z64`): propuesta, carril C (pendiente de que corra el cartucho)

### Qué hace cada botón (pantalla «HOW TO PLAY» del juego en MAME 0.264 y código de 200-p1)

La pantalla de instrucciones (PLAY MANUAL = ON, tras START: captura en el cuadro 1620-3060 de la sesión
`w1400 $ w100 S`) dice, en este orden:

| Neo Geo | Texto del juego | Lectura en el código |
|---|---|---|
| Palanca izquierda / derecha | «Lever left/right to direct shot.» | |
| Palanca arriba / abajo | «Lever up/down to club selection.» | |
| B / C | «Button B/C for hook/slice.» (B gancho, C efecto cortado) | |
| A | «Push button A twice for shot.» «First push for power.» «Second push for height.» «Shot in the Redzone becomes miss stroke.» | |
| D | (la pantalla no lo nombra) | bit 7 de 0x10D514 (copia del 0x10FD96 de la BIOS, 0x601B6 ← 0x85092). Tres lecturas: **0xE76E** salta la pantalla HOW TO PLAY, igual que A/B/C (0xE760: A/B/C de los jugadores o D de P1 → 0xE790; leída en los cuadros 1540-1722 de `basic_1credit`); **0x6B874** solo en la demo de atracción, donde 0x10D514 sale de la grabación de la demo (0x8500E pone 0x10EF3C = 1 y 0x8533E reproduce) y el bit 7 marca su final: no es el mando; **0xF4CC** (si 0x102EBA = 2, match play) no se ejecuta en partida: ni con D mantenido de P1 y de P2 apuntando en match play (`d_button_match`) se lee, y 0x10D4BC no cambia. En partida normal D no hace nada |
| START | empezar; P2 con crédito durante la partida de P1: «P2: FOR MATCH VS. P1» (match play) | la BIOS; el juego no lee START en partida |
| SELECT | pausa del juego solo en modo doméstico | 0xD8EA (llamada en 0xD5C2 por cuadro): si 0x10FD82 = 0 (AES), 0x102EA6 ≠ 0 y el flanco de 0x10FDAD & 0x0A (SELECT de P1 / P2) es de un jugador con estado 1 (0x10FDB6 / 0x10FDB7), conmuta 0x102EA4 y el sonido 0x102E; en el MVS (0x10FD82 ≠ 0) nunca se ejecuta |

En MAME, D y START a mitad de hoyo con un solo jugador (cuadros 4790-5100 de la misma sesión) no cambian la imagen.

### Mapa propuesto (mismo patrón que Pulstar)

| N64 | Neo Geo | En Neo Turf Masters |
|---|---|---|
| Cruceta | palanca | dirección del golpe (izq./der.), palo (arriba/abajo) |
| A | A | golpe: potencia y altura (dos pulsaciones) |
| B | B | gancho (hook) |
| C izquierdo | C | efecto cortado (slice) |
| C abajo | D | saltar HOW TO PLAY (como A/B/C); en partida, nada (se deja asignado) |
| C derecho | moneda | |
| START | START | empezar; P2: unirse para match play; en partida, pausa del port (abajo) |
| L+R | — | panel del port |

Dos jugadores: mando 1 → P1, mando 2 → P2, como en Pulstar. En **alternate play** (los dos empiezan juntos) cada
uno golpea con su mando en su turno: el juego elige el jugador en turno, el port no. En **match play** P2 entra con
START (y crédito) a mitad de la partida de P1.

### Pausa con START (port): condición «jugando un hoyo»

La pausa es la congelación propia del port, no la pausa doméstica del juego (0xD8EA, SELECT, solo AES). Condición,
leída cada cuadro sin escribir en la RAM del juego:

* `hoyo` = bit 4 de **0x10EBBE**. El juego lo pone (0x15) al empezar el hoyo, en 0x582F0 y 0x5847A, y lo quita (0x05)
  al pasar a la pantalla de resultado del hoyo y en todas las demás escenas (0xE590, 0xE698, 0xE7C6, 0xE822, 0xE914,
  0xE9AC, 0xEA2C, 0xEA72, 0xEB40, 0xEC10, 0xECCA, 0xEDBE, 0xEE82, 0xEF86, 0x6B894, 0x6CFF6, 0x6D4B2; 0x0A en 0x7FB54).
  Los demás bits los leen 0x6A14C-0x6A396 (máscara de control).
* `apuntado`: un cerrojo del port. Se pone cuando 0x102EA6 pasa de 0 a distinto de 0 con `hoyo` activo (primer
  «apuntando» del hoyo) y se quita cuando `hoyo` se apaga. Sirve para dejar fuera la presentación del hoyo (el
  rótulo «PLAYER 1 TEE SHOT» ya tiene `hoyo` activo).
* START del jugador p pausa si `hoyo && apuntado && estado[p] == 1` (0x10FDB6 / 0x10FDB7). Si no, el START pasa a la
  BIOS sin tocar.

Corrección de lo anterior: 0x102EA6 no se borra al golpear. Sigue a 0xFF durante el vuelo y los mensajes, y solo baja
unos 110 cuadros en el cambio al golpe siguiente (rótulo «PLAYER 1 nTH SHOT» o cambio de jugador). Por eso no vale
solo, y el cerrojo cubre esos huecos.

Comprobado con los guiones de `build/cap/turf_inputs` (watch de 0x10EBBE, 0x102EA6, estados y 0x107006 en cada
cuadro; evaluación fuera de línea de la condición):

| Guion | Verdadera (cuadros) | Qué hay al empezar y al acabar |
|---|---|---|
| `basic_1credit` | 2597-6795, 7458-11025 | Primer apuntado del hoyo 1. Fin tras «You must give up» (6740-6780), al entrar la reacción. Hoyo 2 igual. Falsa en la cuenta atrás 11349-12254 y el game over |
| `putt_holein` | 2597-6162 | Fin tras «DOUBLE BOGEY» en el green, al entrar la reacción (6180) |
| `water_japan`, `course_japan` | desde 3166 | Primer apuntado. Verdadera durante el agua, O.B. y penalización |
| `round_18` | 18 tramos: 2772-7510 … 78742-81860 | Cada hoyo desde su primer apuntado hasta su resultado. Falsa en clasificación, presentación, las 8 cuentas atrás, «You have finished the final round» (81900), tarjeta, puesto, BEST SCORE y GAME OVER |
| `match_2p`, `stroke_2p` | desde 2486 / 2711 sin cortes, P1 y P2 | El turno del rival y el cambio de jugador quedan dentro |
| `match_join` | 2597-3415; desde 4570, P1 y P2 | Al unirse P2 (3416) el juego quita `hoyo` y empiezan las pantallas de match: falsa hasta el primer apuntado del match |

Selecciones, título del campo, FINAL DAY START, mapa del hoyo y atracción: falsa (`hoyo` apagado o sin apuntado).
El START de P2 para unirse (`match_join`, 3416) llega a la BIOS: P2 tiene estado 0, así que no se intercepta aunque
P1 esté en pleno hoyo.

En el cartucho (`src/native/p1hw.c`, rama `GAME_TURFMAST`; la congelación es la de Pulstar: `p1_n64.c` play_vblank y
`kof_main.c` kof_p1_pause) la condición se evalúa en cada VBlank de paso, antes del manejador de la BIOS. Las dos
pulsaciones de START no llegan a la BIOS hasta soltarlas. El texto es el de la pausa propia del juego (0xD8EA, la de
SELECT en modo doméstico):
- dice «PAUSE»: los bytes de 0xD9F4, E9 DA EE EC DE, con 0xB500;
- usa los tiles 0x5xx con la paleta 11;
- va en la fila de fix 5, columnas 18-22 (0x7245);
- parpadea como el contador 0x102EA5: visible 24 cuadros de cada 32.

Se dibuja sobre la imagen mostrada, sin escribir en la VRAM ni en la RAM del juego. La pausa del juego manda además el
efecto 0x102E al entrar y al salir. La del port también lo hace: `tf_sound_effect` de `src/audio/turf_sound.c` lo
reproduce con las reglas del driver, sin el byte de modo, para no cambiar el modo con el que cuenta la API de sonido
del juego (0x10ECDE).

**Probado en ares** con teclas reales (xdotool, mando 1):

| Tecla N64 | Llegó al Neo Geo |
|---|---|
| A | A (p1 = 10) |
| B | B (20) |
| C izquierdo | C (40) |
| C abajo | D (80) |
| C derecho | moneda |
| START | START |
| cruceta izquierda / arriba | 04 / 01 |

La pausa:
- **Al apuntar:** pausa en el VBlank 2398 con «PAUSE» en pantalla; A pulsado durante la pausa no hace nada; un
  segundo START reanuda.
- **Durante el swing:** pausa y reanudación en el VBlank 2540.

En la captura del swing, las letras salen oscuras: es la paleta 11 que el juego tiene en ese momento, congelada como
todo lo demás. No hay referencia del juego en ese punto, porque su pausa solo existe en modo doméstico.

El START de P2 para unirse también se probó en ares: moneda y START del mando 2 mientras P1 apunta (VBlank 2226). No
hubo pausa y el juego pasó a «HERE WE GO INTO THE MATCH PLAY FINALS WITH NEW COMER».

### Backup RAM de este juego

Cabecera: 0x10E = 0x00100000 y 0x112 = 0x00D4, de modo que la BIOS guarda en la backup RAM 0xD4 bytes de la RAM de
trabajo desde 0x100000 (récords del juego) en el área de su ranura; la contabilidad (monedas, partidas) es de la BIOS.
El diario de FlashRAM guarda los 64 KB enteros, así que no hace falta nada propio del juego. Las opciones (soft DIP)
quedan en 0xD00220-0xD0022F (abajo).

## Pulstar (`pulstar.z64`)

### Qué entradas lee el juego (089-p1, comprobado en MAME 0.264)

Lecturas de los puertos, con taps de lectura de MAME 0.264 (`tools/mame/probe_inputs.lua` con
`tools/mame/run_probe.sh`: BIOS euro, DSW 0xbf, partida de 1 y de 2 jugadores, 7500 fotogramas):

| Puerto | Quién lo lee | Uso |
|---|---|---|
| 0x300000 (P1) | el juego en **0x0014C2** (rutina 0x14B8), una vez por fotograma desde el 1005, si 0x101736 = 0 | byte del mando invertido a 0x1017DA (pulsado) y 0x1017DB (flanco); 0x1017DC el anterior |
| 0x340000 (P2) | el juego en **0x0014E8** (la misma rutina), si 0x101736 ≠ 0 (turno de P2) | igual |
| 0x300001 (DSW), 0x380000 (START), 0x320000 (moneda) y también 0x300000/0x340000 | solo la BIOS (0xC18526-0xC18550, 0xC1270C, 0xC1179A, 0xC1293C…) | la BIOS deja el estado en 0x10FD96/97/98 (P1), 0x10FD9C/9D/9E (P2) y 0x10FDAC/AD (START/SELECT) |

0x101736 es el jugador en turno: **Pulstar es de dos jugadores alternos**, no simultáneos. Con START de P2 en
el título (Free Play) empieza una partida de dos (0x10FDB4 = 3, 3 vidas en 0x10132A y 0x10132B); al perder una
vida pasa el turno (0x101736 cambia en los fotogramas 5282, 5896, 6508 y 7120) y el juego lee 0x340000 en el turno
de P2 (1222 lecturas en 0x14E8). START de P2 a mitad de una partida de un jugador no hace nada.

Uso de cada entrada (código del juego; el byte de 0x1017DA/DB se copia a 0x1016A8/A9, y el anterior a 0x1016AA, en
0xC92E):

| Neo Geo | En la partida | En los menús |
|---|---|---|
| Palanca (bits 0-3) | movimiento (tablas de 0xD5FE y 0xFF58) | arriba/abajo (0x10FD97 bits 0-1) y repetición izquierda/derecha (0x10FD98 bits 2-3) en la entrada del nombre; cursor de START STAGE SELECT |
| A (bit 4) | disparo; mantenida carga (0x101696 sube 3, 5 o 7 por fotograma según 0x1017E1, hasta 0xFF) y al soltarla sale el disparo cargado de nivel 1, 2 o 3 (0x10169B: carga ≥ 0x30, ≥ 0x90, ≥ 0xE0; 0xD016) | confirma (0x3BCA2, 0x3EBA8) |
| B (bit 5) | con módulos (bits 1-2 de 0x1017DE) alterna 0x10169C (0/1) con el sonido 0xE0 (0xCE42) | «cualquier botón» |
| C, D (bits 6-7) | ninguna lectura en el código de partida | solo «cualquier botón» (`andi.b #$f0`: 0x37988, 0x3A178, 0x3D07E…) |
| START | empieza la partida (BIOS) y continúa en la cuenta atrás (0x369A0: START del jugador en turno, 0xC00450/0xC00456) | — |
| SELECT | pausa (0x2A8C, 0x3602A) | inalcanzable en el MVS: los bits de SELECT de 0x380000 valen siempre 1 (`neo_hw_port_word`) y la BIOS los enmascara (0xC185B2); el port no la usa (su pausa propia con START, ver «Pausa con START») |

Comprobación del suceso conocido (PLAN §4): con la entrada cambiada en el `frame_done` N, 0x1017DA cambia en el N+1
(A en 5000 → 0x10 en 5001; B 5100 → 0x20 en 5101; C 5200 → 0x40; D 5300 → 0x80). A mantenida del 3000 al 3100 en la
fase 1: 0x101696 de 0x03 (3002) a 0xFF (3086) y 0x10169B = 3 en el 3101.

### Mapa (decidido por el usuario)

| N64 | Neo Geo | En Pulstar |
|---|---|---|
| Cruceta | palanca | movimiento |
| A | A | disparo / carga (mantener) |
| Z | A repetido | disparo automático (mantener; ver abajo) |
| B | B | modo de los módulos |
| C izquierdo | C | (solo menús) |
| C abajo | D | (solo menús) |
| C derecho | moneda | no hace falta con Free Play |
| START | START | empezar, continuar; en partida, pausa del port (ver «Pausa con START») |

L, R y C arriba no llegan al Neo Geo (modo DEBUG). Sin menú de reasignación.

**Stick analógico (decidido por el usuario).** Mueve la nave igual que la cruceta, como las 8 direcciones de la
palanca original. **La zona muerta y las diagonales son decisión del port.** Criterio: las de libdragon,
`joypad_get_direction(port, JOYPAD_2D_STICK)` (`src/joybus/joypad.c`, `joypad_get_stick_direction`):
- cada eje cuenta pasado `JOYPAD_RANGE_N64_STICK_MAX / 2`, es decir, ±45 de ±90;
- diagonal cuando pasan los dos ejes;
- dentro de ±45 en un eje, ese eje no cuenta.

En `read_pads` (`src/kof_main.c`, `PAD_ANALOG_STICK`) esos bits se suman (OR) a los de la cruceta. Al 68000 no
le llega nada más del stick que los bits 0-3 de 0x300000/0x340000.

### Disparo automático con Z (función del port, no del arcade)

Z mantenido pulsa y suelta A en lecturas alternas **del propio juego**: `joy_read` en `src/native/p1hw.c` solo
actúa cuando el 68000 lee 0x300000 en PC 0x14C2 (P1) o 0x340000 en PC 0x14E8 (P2), la lectura por paso de 0x14B8.
Cualquier otra lectura (BIOS, menús, 0x10FD97/9D) ve A sin tocar, así que Z no repite nada en los menús.

- Cadencia: la más rápida que acepta el juego sin cargar. 0xD24A dispara en el flanco de bit 4 de 0x1016A9
  (pulsado ahora, suelto el paso anterior), y 0xCFB4 solo carga 0x101696 con A pulsado dos pasos seguidos.
  Alternando pulsado/suelto cada paso hay un flanco cada dos pasos y la carga no sube nunca.
- Medido en el host (`p1boot`, pasos 6100-6300, `P1_ENLOG`):

  | Entrada | Flancos de disparo | Carga máxima |
  |---|---|---|
  | Z mantenido | 101 | 0 |
  | A mantenido | 1 | 255 |
  | A + Z | 1 (gana A) | — |
  | A a mano, 1/1 | 100 | 0 |

  Z da lo mismo que el pulsado manual más rápido posible. El número de disparos en pantalla sigue limitado por el
  juego (0x101699: 3 o 6).
- A y Z a la vez: gana A (carga normal), y la fase vuelve a empezar al soltar A.
- Ambos mandos, siempre disponible (sin opción). Con Z suelto la entrada es la de antes, bit a bit.

### Barra de energía (opción del port `ENERGY BAR`, apagada por defecto)

Opción del port, no del arcade: es la última fila de la pantalla de opciones (`src/kof_options.c`, «ENERGY BAR
OFF/ON»). Se guarda en la FlashRAM, sector 4, página «KPRT» (`kof_save_port_read/write`), aparte de la soft DIP.
**Apagada, el juego es el de siempre**: el código generado lleva los ganchos, pero `nat_port_hook` vuelve sin hacer
nada (comprobado: 12000 pasos desde el encendido con START, RAM de trabajo por VBlank idéntica a la base 2db0f1b, y
`tools/check_native.sh chain_boot` EQUAL BY FRAME).

Encendida:
- Cada impacto que mataría quita 15 %: 100, 85, 70, 55, 40, 25, 10; el 7.º vacía la barra y sigue la muerte
  normal del juego (0xCCA4). Sin recuperación en una vida; cada nave nueva empieza llena.
- Dónde se decide (089-p1 desensamblado): en el estado «viva» de la nave (0xCAF4) los dos únicos caminos a la
  muerte 0xCCA4 son 0xCB6E (bit 0 de (3,a0), choque) y 0xCB78 (`jsr 0x53D4`, terreno). `tools/native68k.py`
  (`PORT_HOOKS`) pone en `L_00CCA4` un gancho que, si la barra absorbe el impacto, salta a 0xCB7C (el camino de
  «sin impacto»), igual en el código nativo y en el intérprete exacto (`nat_exact_r`).
- Invulnerabilidad de 3 s = 178 pasos: el gancho escribe 178 en 0x1016AD, el contador del propio juego (el de la
  reaparición, 0xE0). Así parpadea con el código del juego (0xCAF4: (35,a0) = paridad de 0x101009), no comprueba
  choques mientras dura y limpia el bit 0 de (3,a0). Medido: 0x1016AD = 178 en el VBlank 6328 y 0 en el 6506.
  La pausa del port (ver «Pausa con START») también funciona en estos 3 s: probado en el host, pausa en el paso 330,
  12 pasos después del impacto; 0x1016AD queda congelado y la invulnerabilidad acaba 178 pasos de juego después.
- Terreno: también lo absorbe. Si la nave sigue dentro de una pared al acabar los 3 s, el siguiente paso es otro
  impacto (otro 15 %), sin bloqueo; probado.
- Muertes por guion: solo se absorben los impactos que pasan por 0xCCA4 desde el estado vivo; los finales de fase
  y demás estados (0x18, 0x28, …) no pasan por ahí y no gastan energía.
- Nave nueva: la barra se rellena en el siguiente 0xCA26 (inicio de nave) tras una muerte o tras 0x974 (vidas de
  inicio, llamada por cada START y continuación). Cambio de fase: la energía se conserva (0xCA26 sin muerte previa
  no rellena).
- 2P: una barra para la nave en juego (los turnos son alternos, nunca hay dos naves); al morir se rellena para la
  siguiente nave, sea del jugador que sea.
- Demo / vuelo automático (0x101AB0 ≠ 0): el gancho no actúa y la barra no se dibuja.
- Dibujo: aparte de la RAM y la VRAM del juego (`energy_bar_runs` en `src/kof_main.c`, celdas del fix añadidas a la
  lista del RDP). Usa los tiles y la paleta 1 de la barra de carga de la ROM: el nivel `energía·63/100` elige la
  entrada de la tabla 0x10E60 (la misma que 0xCE7C usa para la carga) y el marco 0x1611/0x1613/0x1612/0x1614.
  Sitio: columnas 1-10, filas 28-29 (abajo a la izquierda, junto a «CANNON»). Solo se dibuja con la nave en
  juego (0x10FDB6+turno = 1) y el HUD de juego en la VRAM (0x1611 en la columna 11, fila 28).
- Comprobación del sitio en MAME 0.264 (escaneo del fix map por fotograma): partida completa hasta el final
  (`chain_ending`, 201000 fotogramas) y 2P (START de P2): las filas 26-29, columnas 0-10 están vacías siempre que
  hay HUD de juego; solo se ocupan en pantallas de fix completo (títulos, continuación, transición), donde la barra
  no se dibuja. 1UP/2UP, vidas, LEVEL y CREDIT quedan en otras celdas.
- También en los fotogramas por bandas (cada banda recibe las filas de la barra que caen en ella, `lspc_win_run`).

### Pausa con START (función añadida del port)

Es una función del port, como la barra de energía, no del arcade. El juego trae su propia pausa con SELECT, que el
MVS no deja usar (la BIOS enmascara SELECT, 0xC185B2), y que además solo se comprueba en el bucle de fase 0x2A26:
esa tarea (0x101054, que pone 0x363DE) no corre en la primera vida de la fase 1. Por eso el port no usa la pausa del
juego: para la máquina entera.
- Dónde (`p1_pause_begin`/`p1_pause_end` en `src/native/p1hw.c`, llamadas desde `play_vblank` de
  `src/native/p1_n64.c`; el bucle en `kof_p1_pause` de `src/kof_main.c`): en el VBlank de cada paso, antes del
  manejador de la BIOS. Si START del jugador en turno acaba de pulsarse y se está jugando, no corre ningún paso del
  68000 hasta la siguiente pulsación de ese START. Durante la pausa siguen el VI, los mandos (con el sondeo de RESET),
  la mezcla de sonido (`p3_sound_update`, sin avanzar el fotograma del arcade de los tiempos de ranura) y el vigilante
  de la pantalla de error.
- Cuándo se está jugando (estado del juego desensamblado): el estado de la BIOS de ese jugador, 0x10FDB6 + jugador
  = 1 (2 continuación, 3 fin de partida, 0 título y demo), y libres las guardas de la pausa del propio juego en su
  bucle de fase (0x2A46-0x2A7E): 0x101AB3 = 0 (fin de fase, lo ponen 0xD7AE y 0x2E1C6), 0x101A11 = 0 (lo ponen
  0x2B14 y 0x1030E; la espera de 0x2AC2), 0x101AB0 = 0 (vuelo automático: la demo 0x81E, la demo de cómo jugar
  0x3B5A4 y 0x3E4AA; la selección de fase y las entradas de fase corren con él) y 0x101A12 = 0 (muerte de la nave,
  la pone 0xCCAA y la quita la nave siguiente en 0x36404). De las guardas del juego no se usan dos: que la tarea del
  bucle corra (0x101054, que falta en la primera vida de la fase 1) y 0x1016AD = 0 (0x2A82, el parpadeo de
  reaparición). Jugador en turno: 0x101736. Se cumple desde el primer paso de la primera vida, en el parpadeo de
  reaparición, con jefes y en las fases 2-9 (ventanas s1-s9 de `build/p1/win`: los pasos de juego de cada una);
  no en la demo, el título, cómo jugar, la selección de fase, la explosión de la nave, el fin de fase, la
  continuación ni el final (0x101AB3 se pone en el paso 11896 de s1, 18118 de s3 y 8900 de s9).
- Ninguna de las dos pulsaciones llega a la BIOS ni al juego: el bit de START queda enmascarado en 0x380000
  (`p1_pause_mask`) hasta soltarlo. Así los pasos de después son exactamente los que habría sin pausa. Cualquier
  otra pulsación, o una mantenida desde antes, es START tal cual. El START del otro jugador no hace nada en la pausa.
- Imagen: queda la última imagen del juego y encima el «PAUSED» del propio juego tal como lo dibuja su tarea de pausa
  (089-p1 0x36048-0x36086): la cadena de 0x3610A («PAUSED») por 0x1610 en el mapa del fix 0x722E (fila 14,
  columnas 17-22), palabras 0x2400 | carácter (paleta 2, teselas 0x450 0x441 0x455 0x453 0x445 0x444 del S ROM);
  mientras su contador (0,a6) es menor que 12 la cadena de 0x36112 (seis espacios, tesela 0x420); el contador suma 1
  y se queda en 0-63 por fotograma. O sea: 12 fotogramas sin texto y 52 con él, ciclo de 64, empezando sin texto. El
  port copia la imagen mostrada al otro búfer de pantalla y, en cada fotograma de la pausa, compone con la CPU esas
  seis celdas (teselas del S ROM, colores de la paleta 2 de la imagen mostrada, pen 0 deja el píxel de la imagen)
  sobre los píxeles guardados de la imagen, las copia con el RDP al búfer que no se ve y lo muestra
  (`display_get`/`display_show`, como una imagen del juego). No escribe la RAM ni la VRAM del juego; al reanudar
  pone los píxeles de la imagen. (Escribir con la CPU directamente en el búfer mostrado no se veía en ares en la
  reaparición; con el RDP y el cambio de búfer se ve siempre.)
- Sonido: la tarea de pausa del juego (0x35FEC-0x36106) no manda ninguna orden de sonido (no llama a 0x1218), así que
  música y efectos siguen sonando, también en el port.
- 1P y 2P, barra de energía activada o no: igual. Con la barra, la pausa dentro de los 3 s de invulnerabilidad
  congela 0x1016AD con todo lo demás.
- Probado en el host (`P1_PAUSE=1 P1_PORTLOG=1 build/p1/p1boot`; las VBlanks de los eventos de entrada son de la
  consola y se desplazan lo que dura la pausa): la RAM por paso de las ejecuciones con pausa es idéntica a la de la
  misma partida sin esas pulsaciones: primera vida (5000-5150), reaparición (6100-6110, 6250-6400), 2P (P2,
  6880-6960) y barra activada con impacto (pausa 12 pasos tras el impacto). Sin pulsar START, idéntico a la base
  938962c (md5 965ad4cf…). START mantenido en el título, START en la continuación (7900) y la demo: sin cambios. En
  las ventanas s1-s9 (`P1_PAUSE_AT=V` con la tabla de lecturas de cada ventana) la pausa se acepta en los pasos de
  juego y la RAM por paso no cambia.
- Probado en ares: pausa y reanudación en la primera vida, en el parpadeo de reaparición (0x1016AD de 219 a 20), con
  la barra activada 4 pasos tras un impacto, en 2P con P2 en turno (el START de P1 no hace nada en su pausa y el de
  P2 tampoco en la de P1), START mantenido (pausa una vez, soltar no reanuda) y RESET de la consola en pausa (arranca
  normal al menú de DIP). Durante la pausa el VI sigue a 60 Hz y el «PAUSED» parpadea 12/64.

### Dos mandos y Free Play

Free Play: `KOF_DSW ?= 0xbf` (SW:7, bit 6 de 0x300001 a 0; ver más abajo). Comprobado en MAME 0.264 con DSW
0xbf: la BIOS lee 0x300001 en 0xC1179A y 0xC1293C al pulsar START y la partida empieza sin crédito (CREDIT 00).
Mando 1 = P1 (0x300000), mando 2 = P2 (0x340000), con el mismo mapa. Como el juego es de turnos alternos, el
mando 2 juega en el turno de P2 de una partida de dos (START de P2 en el título); no hay dos naves a la vez.

## KOF98 (`kof98.z64`, `kof98-native.z64`)
Asignación inicial fijada por el usuario en `docs/SPEC.md` §11:

| N64 | Neo Geo | Acción en KOF98 |
|---|---|---|
| Cruceta | palanca | movimiento |
| B | A | puñetazo débil |
| A | B | patada débil |
| C izquierdo | C | puñetazo fuerte |
| C abajo | D | patada fuerte |
| START | START | pausa y confirmación |

Aplicada en `src/kof_main.c` (`kof98.z64`). La moneda va de momento en **Z**
(provisional, pendiente de que el usuario la fije).

## Free Play y versus a dos mandos

Los cartuchos de juego (`kof98-native.z64`, `kof98.z64`) llevan **Free
Play**: el DIP SW:7 de MAME 0.264 (puerto DSW, bit 6, máscara 0x40 de
0x300001, activo a 0). Con él, la BIOS euro ni compara ni descuenta créditos
(0xc1179a, 0xc117e0, 0xc1293c). El valor que lee el 68000 sale de la
constante de compilación `KOF_DSW` (Makefile, por omisión 0xbf: Free Play y
el resto de interruptores apagados, como en las capturas). `neo_hw` y `nhw`
componen el puerto con él: no hay parche en la BIOS. Al arrancar, el log
dice `KOF DSW xx`.
- Los cartuchos de comprobación usan el DSW de su captura (`dsw.bin`,
  `tools/build_native_check_romfs.py`), nunca el de la release.
- Las réplicas usan el de su ejecución (`REPLAY_DSW`,
  `tools/replay_pads.py`).
- Los bench usan 0xff, el del attract de sus trazas y cifras.

Versus a dos mandos:
- El mando 1 es P1 y el mando 2 es P2, con la misma asignación de botones.
- START entra en la partida o reta al jugador que está jugando. Ya no hace
  falta moneda.
- Z sigue siendo la moneda de su mando: con Free Play no hace falta, pero
  tampoco estorba.

## Botón RESET de la consola (código común: `src/kof_reset.c`)

La N64 avisa con una interrupción (pre-NMI) y reinicia la CPU unos 500 ms después (200 ms en algunos modelos,
`RESET_TIME_LENGTH` de libdragon). Si en ese momento el RSP, el RDP o un DMA siguen trabajando, la consola puede
quedarse colgada hasta apagarla. Antes no había manejador (`register_RESET_handler` no aparecía).
- `kof_reset_init()` (en `kof_main.c` tras `kof_crash_init`) registra el manejador, que solo apunta la hora.
- `KOF_RESET_POLL(sitio)` en puntos sin comandos a medias: `read_pads` (cada fotograma de los dos juegos, antes de
  construir los del siguiente), el bucle del logo NEOGEO y el de la pantalla de opciones. Ahí `kof_reset_park` deja
  terminar lo que ya tiene el RSP (syncpoint, 60 ms como mucho), espera al RDP (40 ms) y al PI, y con las
  interrupciones cortadas para el RSP, vacía el RDP, apaga el DMA del AI y deja el VI en negro; la CPU espera el
  reinicio. Con las interrupciones cortadas no corren ni el vigilante de 10 s de `kof_crash.c` ni el despertador del
  RSP. La pantalla de error ya para todo con las interrupciones cortadas.
- Tras el reinicio (arranque en caliente, la RAM no se borra): libdragon vuelve a iniciar RSP/RDP (descongela el DP,
  `rspq.c`, `n64sys.c`) y `kof_save_read` pone la FlashRAM en modo lectura antes de leer.
- FlashRAM: un guardado es una orden de FlashRAM por fin de fotograma, y el chip termina por sí solo un borrado o una
  escritura de página ya dada; lo que se puede quedar a medias es el sector. Ahora cada sector se guarda con un
  diario: primero la copia entera en el sector 5, luego la cabecera en el 6 («KJRN», sector, hash, «KJRN»), luego
  el sector de la RAM y al final se borra el 6. Si un encendido encuentra la cabecera, reescribe el sector desde la
  copia (si el hash cuadra). (Se borra en vez de marcar «hecho» en otra página porque la FlashRAM de ares 146 solo
  borra los primeros 128 bytes, `flash.cpp` 0xD2; la consola borra el sector entero. La cabecera cae en los dos.) La página de opciones del port (sector 4, «KPRT») ya se
  detectaba: a medias no tiene la marca y vale por defecto.
- Pruebas: `make … KOF_RESET_TEST=N` llama al manejador en la N-ésima llamada de `read_pads`, como haría la
  interrupción; `KOF_SAVE_CUT=k` corta el guardado de la pantalla de opciones tras la orden k del diario.

Pendiente de decidir y documentar: botón de moneda (SELECT/COIN; hoy Z), stick
analógico opcional, menú de reasignación, mandos arcade compatibles.

Reglas: los bits llegan al puerto de entrada del 68000 tal como los lee el
hardware (`src/neo/`), sin búfer ni latencia añadida; las ventanas de entrada
de los movimientos son las del programa original.

## Opciones del juego (soft DIP) y FlashRAM (cartuchos de juego: `pulstar.z64`, `kof98-native.z64`)

**Neo Turf Masters** (tabla 0xDF64): además de las 10 opciones, un tiempo (TIME, 0:30) y un contador (HOLE(1st), 3),
que la pantalla edita con los pasos y rangos de la BIOS (sp-s2.sp1 0xC1A3A4-0xC1A4BE): minutos 00-29 y segundos
00-59 en BCD, con vuelta, saltando 00:00; HOLE(1st) 1-99. Ocho filas por página como el menú de la BIOS (2 páginas). En
la fila del tiempo, izquierda/derecha cambian entre minutos y segundos y A/B suman/restan (como la BIOS); en el resto,
la cruceta y A/B como siempre. Los 16 bytes van a 0xD00220. Comprobado: los mismos cambios (TIME 1:32, HOLE(1st) 5,
HOLE(cont) 4, DIFFICULTY 5, LANGUAGE SPANISH) en el menú de la BIOS de MAME 0.264 dejan en la backup RAM
`01 32 ff ff 05 ff 03 00 01 01 04 00 00 00 00 01`, idéntico a lo que la pantalla del port guarda en ares.

La pantalla de opciones sale en cada encendido, después del logo NEOGEO y
antes de que arranque el 68000, como el menú de opciones de Metal Slug X64
antes de la partida (petición del usuario; antes había que mantener START
durante el logo). Muestra el soft DIP europeo con los textos de la ROM. Si se
sale sin cambiar nada, no se escribe nada y la partida es la misma que sin
pantalla. El juego solo entra por su ROM (`src/kof_options.c` es el mismo para
todos):
- La tabla es la de la región de la BIOS: la BIOS euro hace en 0xC1162E-0xC11638
  `move.b $c00401,d0; lsl.w #2,d0; lea $116,a0; move.l (a0,d0.w),d0`, y en
  sp-s2.sp1 el byte 0xC00401 vale 2: el puntero de 0x11E.
- En 0x10 y 0x14, dos tiempos y dos cuentas (0xFF: no hay). Valen 0xFF en
  KOF98 y en Pulstar, así que la pantalla no los ofrece.
- Byte de cada opción en 0x16 + k (nibble alto: valor por defecto; bajo:
  número de valores; 0 acaba la lista), y desde 0x20 los títulos y valores de
  12 caracteres.

**Pulstar**: cabecera 0x116 → 0x3B8 (Japón), 0x11A → 0x200 (EE. UU.), 0x11E →
**0x200** (Europa). Nombre «PULSTAR», tiempos y cuentas `ff ff ff ff ff ff`, 8
opciones (`04 02 02 02 38 02 02 14`):

| # | Opción (ROM) | Valores (ROM) | Por defecto | Dónde la lee el juego |
|---|---|---|---|---|
| 0 | PLAYER | 3, 4, 5, 6 | 3 | 0x10FD8A (0x994) |
| 1 | CONTINUE | WITH, WITH OUT | WITH | 0x10FD8B (0x367FC) |
| 2 | DEMO SOUND | WITH, WITH OUT | WITH | 0x10FD8C (0x1248, 0x36244) |
| 3 | HOW TO PLAY | WITH, WITH OUT | WITH | 0x10FD8D (0x3A932, 0x3D838) |
| 4 | DIFFICULTY | LEVEL 1 … LEVEL 8 | LEVEL 4 | 0x10FD8E (0x976, 0xF32, 0xB158…) |
| 5 | CREDIT INDI. | WITH, WITH OUT | WITH | 0x10FD8F (0x2362) |
| 6 | LEVEL INDI. | WITH, WITH OUT | WITH | 0x10FD90 (sin lectura absoluta; su efecto, el «LEVEL-n» del título, comprobado) |
| 7 | ONEUP TIMING | 200k / 200k, 300k / 200k, 300k / 300k, 400k / 300k | 300k / 200k | 0x10FD91 (sin lectura absoluta encontrada) |

Comprobado en MAME 0.264 (`tools/mame/run_probe.sh`, home limpio, BIOS euro, DSW
0xbf, fecha fija de `fixtime.c`):
- Con la nvram en blanco, la BIOS deja en el fotograma 1500 `ff ff ff ff ff ff
  00 00 00 00 03 00 00 01 00 00` en 0xD00220 y lo mismo en 0x10FD84. La nvram
  que escribe MAME al salir es determinista (dos ejecuciones: sha256
  a5e72479…).
- Con esa nvram y 0xD00226-0xD0022D = `03 01 01 01 07 01 01 03` (PLAYER 6,
  CONTINUE/DEMO SOUND/HOW TO PLAY WITH OUT, LEVEL 8, CREDIT/LEVEL INDI. WITH
  OUT, ONEUP 400k / 300k; sha256 7d972532…), 0x10FD8A-0x10FD91 valen esos
  bytes en los fotogramas 1500 y 2700, y el título del attract (2700) sale sin
  «LEVEL-4» ni «CREDIT 00».
- El propio juego copia los 16 bytes de 0x10FD84 de vuelta a 0xD00220 + 16 ·
  ranura en 0xA42-0xA70.

| Mando 1 | Efecto |
|---|---|
| Cruceta o C arriba / abajo | elige la opción |
| Cruceta derecha o A | siguiente valor |
| Cruceta izquierda o B | valor anterior |
| START (si se mantenía pulsado al salir la pantalla, tras soltarlo) | sale y arranca el juego |

Si algo cambió, al salir se escriben los valores en la RAM de respaldo, en
0xD00226 + opción (KOF98: 0xD00226-0xD0022F; Pulstar: 0xD00226-0xD0022D). Es donde los deja la BIOS tras su menú SETTING UP THE SOFT
DIP; al arrancar, la BIOS los copia a 0x10FD84. Después la RAM se guarda en
la FlashRAM.

La RAM de respaldo entera (64 KB, 0xD00000-0xD0FFFF) va en la FlashRAM de
128 KB del cartucho (`src/kof_save.c`; savetype en la cabecera ED64).

Cuándo se usa la copia de la FlashRAM:
- Al encender, se usa solo si lleva lo que escribe la BIOS al inicializar la
  RAM: "BACKUP RAM OK !" y 0x80 en 0xD00010. La BIOS no usa suma ni otra
  firma: compara esos 16 bytes con su ROM en 0xC125D0.
- Si no los lleva, la RAM empieza a cero, como hasta ahora y como MAME sin
  nvram. La BIOS la inicializa, y esa RAM inicializada es la que se guarda.
- Tras un arranque con la FlashRAM sin esa firma, el primer guardado escribe
  los cuatro sectores (la RAM entera, ceros incluidos), como guarda MAME su
  nvram. Si no, los sectores que el 68000 nunca toca volverían como 0xFF de la
  FlashRAM en el arranque siguiente.
- Con la FlashRAM en blanco también se puede cambiar todo (hasta 985be94 no: la
  pantalla salía en gris y no hacía nada, y en consola parecía colgada). Sin
  cambios, el arranque es el de siempre, con la RAM a cero. Con cambios, la RAM
  es `rom:/sram0.bin` con las opciones encima: la nvram que deja MAME 0.264
  tras un primer arranque (`init_sram.bin` de `chain_warm`), como en
  `chain_opts_s1`. Se escribe entera en la FlashRAM, y el 68000 arranca con ella
  aunque el cartucho no la guarde.
- El stick analógico también mueve el cursor.

Cuándo se guarda (**decidido por el usuario**). Solo en estos dos momentos;
nunca por tiempo ni al quedar quieta la RAM:
1. **Al salir de la pantalla de opciones**, si se cambió algo
   (`src/kof_options.c`): el sector 0 se escribe en el acto, antes de que
   arranque el 68000.
2. **En cada GAME OVER**, con lo que guarde el juego incluido. Sale de la ROM,
   del byte de modo del jugador de la BIOS (`0x10FDB6` para P1, `0x10FDB7`
   para P2; 1 jugando, 2 continuación, 3 fin de partida), que pone el juego
   (MAME 0.264, `tools/mame/probe_wpc.lua` con las entradas de
   `chain_opts_s1`):
   - **`0x036C92`**: `move.b #3,(a0)`, con a0 = 0x10FDB6, o 0x10FDB7 si
     `0x101736` (el jugador en turno) no es 0, según `0x036C78`-`0x036C8E`.
     Es el GAME OVER (fotograma de pantalla 7570).
   - **`0x037A70`**: `move.b #0,(a0)`, el mismo byte, tras GAME OVER y BEST
     PILOTS (fotograma 7984).

   - **La copia de la BIOS a la ranura del cartucho**, después de lo
     anterior. Ya con el byte a 0, el juego salta a SYSTEM_RETURN
     (`0x381fa`: `jmp $c00444`). La BIOS sigue por `0xc112d2` y llama a
     `0xc12322`, que copia la zona de trabajo a la RAM de respaldo en el
     bucle `0xc1235e`-`0xc12368`. La zona es la que dice la cabecera:
     0x100000 (`0x10e`), 0x1000 bytes (`0x112`). La ranura es 0xd00320 más
     la palabra de 0xd00126 + 4·ranura rotada 4 bits a la derecha; la ranura
     es el byte de 0xd00108, menor que 8 (`0xc12330`). En esa misma copia la
     BIOS sube sus contadores de partidas.

     **La tabla de BEST PILOTS solo llega a la RAM de respaldo con esa
     copia.** No llega al entrar en 3 ni al salir de 3. Antes este apartado
     decía «Pulstar no guarda récord en la RAM de respaldo», y era falso.

     Lo enseña la captura `chain_best` (MAME 0.264, `e*_sram.bin`):
     - 0x10FDB6 pasa de 3 a 0 en la interrupción 24913;
     - la tabla (0xd00320-0xd00359, con 102670 `02 42 42 42` en segundo
       puesto), los bytes 0xd0004a-0xd0004c y los contadores 0xd0832e,
       0xd095de, 0xd09b2e, 0xd09dee y 0xd0a19e cambian en la 25132;
     - entre medias y después solo cambian 0xd00020-0xd00021 y
       0xd0005a-0xd0005d, en cada fotograma.

   `src/kof_main.c` (`frame_cb`) pide un guardado (`kof_save_request`) en
   tres momentos:
   - cuando uno de los dos bytes entra en 3;
   - cuando sale de 3;
   - en el primer final de fotograma, tras esa salida, en que el 68000 ha
     escrito en la ranura. La ranura se calcula al salir de 3, igual que
     `0xc12322`. Los manejadores de escritura de la RAM de respaldo
     (`src/native/nhw.c`, `src/neo/neo_hw.c`) marcan `NEO.sram_slot_w`; no
     cambian nada de la emulación.
     En el cartucho P1 (Neo Turf Masters, Pulstar) la marca la pone
     `src/native/p1hw.c`; antes no la ponía y la copia de la ranura no
     llegaba a guardarse.
   - Neo Turf Masters termina una ronda jugada entera sin pasar por 3: el
     byte va de 1 a 0. `src/kof_save_watch.h` toma también el paso de 1 o 2
     a 0 como un GAME OVER.
   - Cada petición escribe en el log `KOF SAVE request: sectors s fnv1a h`.
     En el siguiente encendido, `KOF SAVE backup RAM from the FlashRAM,
     fnv1a h` debe dar el mismo h. Comprobado en ares con turfmast: game over
     de `basic_1credit` (última petición 60598478) → encendido siguiente
     60598478; cambio de HOLE(1st) de 3 a 2 en las opciones → 835fe339 →
     encendido siguiente 835fe339, con HOLE(1st) = 2 en la pantalla.

   El disparo es esa escritura, no un número de fotogramas. Se arma una sola
   vez por GAME OVER: se desarma al guardar y se rearma en el siguiente paso
   por 3. Así las copias que la BIOS hace en cada SYSTEM_RETURN del attract
   no escriben la FlashRAM.

Cómo se guarda: `kof_save_request` copia la RAM tal como está; se escriben
solo los sectores de 16 KB cuya copia es distinta de lo que tiene la FlashRAM
(un hash por sector). Va una orden de la FlashRAM por final de fotograma,
nunca a mitad de uno, y solo con la FlashRAM libre. Si llega otra petición
mientras se escribe una copia, se hace una copia nueva al acabar.

### Captura `chain_opts_*` de Pulstar (preparada por B, la hace C)

Para que `check_native` pase por un arranque con la RAM de respaldo ya
inicializada y opciones guardadas (PLAN §4):
- `build/opts/saveram_base.bin` (pul-b): la nvram de MAME 0.264 tras un primer
  arranque en blanco hasta el fotograma 1500 (`tools/mame/run_probe.sh`, DSW
  0xbf, `KOF_EPOCH=1796539434`), sha256 a5e72479…; determinista (dos
  ejecuciones iguales).
- `build/opts/saveram_opts.bin`: la misma con 0xD00226-0xD0022D = `03 01 01 01
  07 01 01 03` (formato de MAME: el byte de X en el desplazamiento X^1),
  sha256 7d972532…; `build/opts/init_sram_opts.bin` es esa RAM en el orden del
  68000 (lo que `capture_chain.lua` guarda como `init_sram.bin`), sha256
  201ff22a….
- Receta: home limpio, `nvram/pulstar/saveram` = `saveram_opts.bin`, DSW 0xbf,
  la fecha fija y, por ejemplo, attract hasta el 3000 (`chain_opts_attract`) y
  una partida con START en el 1150 (`chain_opts_play`). Comprobado en MAME: con
  esta nvram, tras START en el 1150, 0x10132A (vidas de reserva de P1) vale 5
  en el 1151 (con la nvram por defecto, PLAYER 3, vale 2) y no sale el tutorial
  HOW TO PLAY (fotograma 1200 en negro; con el valor por defecto, la pantalla
  del mando).

Los cartuchos de comprobación, réplica y bench no la llevan: arrancan con la
RAM de su captura (`init_sram.bin`) o a cero.

## Modo DEBUG (`src/kof_debug.c`, SPEC §14)

Se maneja con botones del mando 1 que no llegan al Neo Geo. `read_pads`, en
`src/kof_main.c`, solo pasa la cruceta, A, B, C izquierdo, C abajo, START y Z.
Por eso estas combinaciones nunca llegan a los puertos del 68000 y no cambian
la partida.

| Combinación (mando 1) | Efecto |
|---|---|
| L + R | muestra u oculta el panel (FPS, tiempos de 68K, vídeo, RSP+RDP y audio, RAM libre, fallos y aciertos de la caché de sprites, sprites, tiles, cambios de paleta, reloj, estado, acción, vida, poder y parada de P1 y P2, y últimos comandos de sonido) |
| L + C arriba | muestra u oculta las cajas de colisión (rojo: caja 0, de ataque; azul: cajas 1-3, del cuerpo; verde: caja de empuje; amarillo: proyectiles) |

Al pulsar la combinación, el panel cambia una sola vez; mantenerla pulsada no
lo vuelve a cambiar. Al arrancar está oculto.

Con el panel visible, abajo salen seis líneas de tiempos que se renuevan cada
30 fotogramas (mediana/máximo en ms de esos 30): `NAT` (código nativo; `68K`
en `kof98.z64`) y `NHW` (sondeos del hardware, solo en el nativo), `VID`
(parte de CPU del vídeo), `RSP+RDP` (medido un fotograma de cada 8), `AUD`,
`FRAME` (el fotograma entero), `SKIPS` (imágenes tras 0/1/2/3 fotogramas
saltados) y `SPEED` (velocidad emulada en % de los 59,185606 Hz del Neo Geo).

### Modo bench (cifras de consola real)

1. Encender con L + R pulsados y soltarlos antes de que pase el primer segundo
   (60 fotogramas).
2. No tocar el mando: corren 3600 fotogramas emulados de la demo (un minuto a
   velocidad completa; más si va lenta).
   Cualquier botón lo cancela.
3. Queda fija una pantalla `BENCH ms med/max` con las mismas líneas sobre todos
   esos fotogramas: máximos exactos y medianas en pasos de 0,1 ms (el número es
   el extremo inferior del paso; `>102.3` si la mediana pasa de 102,3 ms). Es la
   foto que hay que mandar.

El tiempo del 68000 en `kof98.z64` se reparte ahora por fotograma: cuando una
llamada a `recomp_step` entrega varios fotogramas, cada uno se queda con su
parte (antes iba todo al fotograma de después). En los primeros fotogramas de
la BIOS sale casi 0 (≈0,04-0,07 ms en ares, fotogramas 60-75) y el fotograma
lo ocupa el vídeo.

Para probarlo en ares: `make kof98-native.z64 KOF_BENCH_AUTO=1
KOF_BENCH_FRAMES=600` (arranca solo en el fotograma 60, o en el N con `KOF_BENCH_AUTO=N`, p. ej. 4860 para el combate de demostración; las líneas salen también en el log como
`KOF BENCHSUM`) y `tools/test_kof98_ares.py`, que para al ver el resumen.


Diagnóstico de parones (compilación aparte, solo en el log):
- `make … KOF_SLOW_US=120000`: cada fotograma de más de ese tiempo imprime
  `KOF SLOW` con su tiempo, el de CPU (el vídeo construido dentro de la
  entrega de fotogramas también entra ahí) y el número y tiempo de páginas de
  P ROM, cargas de superposiciones, latches de sonido, tramos del Z80,
  instrucciones interpretadas y fallos de la caché de sprites. Por omisión el
  umbral es 500 ms.
- `make … KOF_PROF=desde,hasta`: muestrea el PC de la CPU de la N64 cada
  50 µs en esos fotogramas e imprime los 60 bloques de 256 bytes con más
  muestras (`KOF PROF`); se traducen con `mips64-elf-nm -n` sobre el ELF. El
  temporizador perturba el tiempo: no vale para medir, solo para ver dónde va.
