# Cobertura del código 68000 (fase N5)

Objetivo: capturas de MAME 0.264 con entradas (y fecha fija) que recorran todo
KOF '98, para que el código nativo del carril A (`tools/native68k.py`) no caiga
al intérprete ni a superposiciones en ningún modo. Dueño: carril C.

## Cadena de herramientas

1. **Escenarios** (`tools/mame/cov_drive.lua` + `tools/mame/cov_scen.lua`,
   lanzados con `tools/cov_run.sh DIR ESCENARIO [FIN]`). MAME sin depurador
   (~650 fps), nvram nueva y la fecha de `tools/mame/fixtime.c`. Un escenario
   es una corrutina que lee la RAM del juego y las tablas de la ROM y decide
   las entradas; cada cambio se graba en `DIR/inputs.txt` con el formato de
   `KOF_INPUTS` (`fotograma puerto campo valor`), así que la pasada se
   reproduce bit a bit con `trace_pcs.lua`, `capture_chain.lua`,
   `cov_tracewin.lua` o `cov_sum.lua`. El escenario es solo el estímulo: lo
   que cuenta son las trazas que se sacan después al reproducir.
2. **Buscador rápido** (`tools/recomp/covhost.c`, `tools/cov_host.sh DIR`).
   El código nativo del carril A sobre `nhw` desde el encendido, como
   `nathost`, con las entradas de la pasada; un gancho en la lectura del
   código del intérprete de reserva anota cada PC que ejecuta el intérprete
   (la primera vez, con su fotograma) y cada entrada de una llamada de
   reserva (`C` en `interp.txt`). 400 000 fotogramas en ~10 s.
   `NAT_ROOT=/home/user/kof-a` mide el código nativo vigente del carril A.
3. **Ventanas** (`tools/cov_windows.py DIR`): los fotogramas con PCs que no
   tiene ninguna traza base, y los de la primera llamada de reserva a cada PC
   ya trazado (un destino de salto indirecto o de RTS que faltaba).
4. **Traza de MAME por ventanas** (`tools/cov_trace.sh DIR`, con
   `DIR/frames.txt`: `tools/mame/cov_tracewin.lua` y `tools/cov_pcs.py
   --reopen`). La traza del depurador cuesta ~10 fps, así que solo se traza
   cada fotograma marcado con uno de margen a cada lado; el resto se emula sin
   traza. Sale `pcs.jsonl` con el formato de `trace_coverage.py` en modo
   cobertura (cada PC en el primer fotograma que lo ejecuta, más las aristas
   de los saltos indirectos), que leen `native68k.py` / `native_funcs.py`
   con `--trace`.
5. **Informe** (`tools/cov_report.py --base ... NUEVAS`): PCs nuevos frente a
   la base por región y por fase.

## Comprobaciones

- **Reproducción en MAME**: `cov_sum.lua` reproduce `va1` (30 000
  fotogramas) y da el mismo `ramsum` que la pasada original (32a1f1e2).
- **covhost frente a MAME**: firma en la entrada de cada IRQ1 (0x00a3da:
  X, acción y vida de los dos luchadores, reloj, objetos 0x100d00/0x100f00,
  mandos) con `cov_sum.lua KOF_SUM_IRQ` (punto de parada del depurador) y
  `covhost COV_IRQSIG`. En `va3` (400 000 fotogramas de versus a dos
  jugadores) son iguales en 4980-5200, 9900-10000, 26300-26500,
  99900-100000 y 399800-399900, también después de los 5 sucesos que `nhw`
  no modela (camino de IRQ dentro de la instrucción de 0x0062d8, desde el
  fotograma 26375). Comparar la RAM en `frame_done` no vale: ese instante no
  es la entrada de la IRQ y 1 de cada 6 fotogramas sale distinto sin que el
  juego diverja.

## Escenarios

### `vsall`: todos los personajes en versus

Versus a dos jugadores humanos (moneda y START en los dos lados). Cada
«elemento» es un personaje en un modo: los 38 (0x00-0x25) en Advanced, los Ex
(0x00, 0x03-0x08, 0x10, 0x15-0x17, 0x1a: START pulsado al elegir, 0x0287be; 0x24
solo en AES, no se pide) y los `KOF_COV_EXTRA` primeros (6 por defecto) en Extra.
Para cada elemento, sus tareas:

- **Comandos**: cada comando activo de su tabla (0x0b14a2 + 16·char + 8·Ex: la
  lista viva del juego para el lado y la orientación) con cada botón de sus
  pasos. La secuencia sale de los pasos del comando (op y valor del
  comparador 0x01720e, ventana y carga). La tarea vale cuando se enciende su
  bit en 0x10da4a / 0x10da62 (0x017342).
- **Básicos**: normales de pie, agachado y en salto, salto neutro y atrás,
  salto corto, CD, rodadas AB (delante y atrás), andar atrás y agachado.
  En Ex solo los que cambian.
- **Agarres, provocación, MAX y SDM**: las DM solo con barra (Advanced) o
  cargando A+B+C (Extra); las SDM con 2 barras (Advanced) o con la vida baja
  (Extra).

Actúa un lado cada vez (los dos turnan) mientras el otro se cubre; cuando
ninguno tiene trabajo, el que terminó antes cae. La selección mueve el cursor
leyendo +356/+360 del objeto 0x0284c0 contra la rejilla 0x0b4452 (la fila 4,
0x24 0x26 0x25, solo existe en las columnas 3-5), y comprueba que el número
de elegidos del equipo (+3) sube.

`vsall2` (586 340 fotogramas, 56 elementos) los termina todos («all done»).

- `KOF_COV_ONLY` (claves `cc/ex/modo` separadas por comas, con
  `KOF_COV_EXTRA=38` para cualquiera en Extra): solo esos elementos.
- `KOF_COV_WAITPOWER=N`: en Advanced, una DM sin barra o una SDM sin dos
  barras no se salta. Durante hasta N turnos el personaje repite sus
  especiales, que llenan la barra.

`vs10` (equipo 10, 0x1e-0x20, y 0x25 en Advanced y Extra, `WAITPOWER=400`):
los 8 elementos terminan sin ninguna tarea saltada, en 182 617 fotogramas.
En `vsall2` estos personajes se habían saltado 1-9 tareas cada uno, sobre
todo DM y SDM sin barra.

### `arcade`: un jugador contra la CPU

P1 solo; `KOF_COV_TEAM` (hex, `+` = Ex) en `KOF_COV_MODE`.
- `KOF_COV_SCRIPT` va antes (`S.script`). Con `build/cov/lvl1.txt` entra en
  el modo de test con el botón TEST, va a SETTING UP THE SOFT DIP → SLOT1
  K.O.F.'98 y pone DIFFICULTY en LEVEL 1 (A sube, B baja, C sale). Después
  sale por EXIT y el sistema se reinicia. También cubre el menú de la BIOS.
- `KOF_COV_NOTASKS`: solo pelea. Patrón `KOF_COV_ATTACK=jump`: salto adelante
  con D y dos B agachado. Si va por delante en vida, se cubre hasta que se
  acaba el tiempo.
- La pantalla de continuar sale con los luchadores aún en memoria. P1 lleva
  más de 240 fotogramas con la vida a 0 y P2 no: moneda, START y A. La A
  para la ruleta de bonificación: siguiente fase, poder, energía de la CPU a
  1/3, dificultad, etc. Cualquier botón antes del START acelera la cuenta y
  lleva al GAME OVER.
- `KOF_COV_GAMEOVER`: la primera vez no se toca nada hasta el GAME OVER y la
  vuelta al título.

KOF '98 no tiene jefe Orochi: el jefe final es Rugal, personaje 0x24 en P2
(0x108370) en `arc9` y `arcj`, con RUGAL en el marcador. Tampoco hay jefes
intermedios. Las fases las anuncia la pantalla «NTH BATTLE».

Orden de equipos de la CPU (equipo = personaje / 3) en las pasadas:

| Pasada | Equipo de P1 | Fases 1-5 | Fase 6 | Fase 7 |
|---|---|---|---|---|
| `arc9` | 0x25/0x24/0x23 | 0, 4, 8, 6, 7 | 11 (0x21-0x23) | Rugal |
| `arcj` | 0x00/0x01/0x02 (Japón) | 2, 3, 0, 4, 1 | 11 | Rugal |
| `arck2` | 0x0f/0x10/0x11 (Kim), Extra | 2, 7, 4, 5, 6 | 9 (0x1b-0x1d) | Rugal |

Las fases 1-5 salen de los equipos 0-8, incluido el del jugador (`arcj`
pelea contra Japón, `arck2` contra Kim). La fase 6 fue el equipo 11 o el
9. El equipo 10 (0x1e-0x20) sale en la fase 6 de `fin1`; 0x25 solo en el
modo 7 (sección «Orden de equipos de la CPU»).

### `attract`: la demo, CPU contra CPU

Sin entradas, la demo del attract es un combate de la CPU contra la CPU con
personajes al azar. Se repite cada unos 6 500 fotogramas. En 2 000 000
fotogramas (covhost, P1 0x108170 y P2 0x108370 cada 500) salen los 27
personajes 0x00-0x1a, los dos lados, todos al menos 3 veces. Nunca salen
0x1b-0x25. Es la cobertura más barata del código de rival (la IA de la
CPU): no hay bot ni entradas, y la pasada de MAME es la de siempre
(`cov_trace.sh DIR 2000000` con un `inputs.txt` vacío).

### Final de un equipo oficial (`arcj`)

Japón (0x00/0x01/0x02), nivel 1, `jump`, sin tareas. Gana a Rugal entre
los fotogramas 579 132 y 582 139 (capturas `st_*.png`). Después vienen el
final del equipo y los créditos (582 139: reparto; 588 153: «AND»), y en el
589 387 la selección de una partida nueva. La pasada se paró en el
970 149 (seguía perdiendo contra el equipo 4) y se cortó en el 600 000.

Kim (0x0f/0x10/0x11) en Extra (`arck2`, mismo nivel y patrón): gana a Rugal
entre el 1 010 924 y el 1 013 931 (en esta captura ya salen los créditos).
El final y los créditos llegan hasta el
1 021 349, y en el 1 021 538 empieza la selección de una partida nueva. Se
cortó en el 1 025 000. La misma pasada hasta 900 000 (`arck`) dio las
mismas entradas línea a línea: el bot es determinista.

### `vs2p`: dos jugadores, «here comes a challenger»

Escenario `vs2p` (`cov_scen.lua`), con los DIP de siempre (los de MAME por
defecto, sin Free Play ni guion de soft DIP). P1 (`KOF_COV_TEAM`, Japón) mete
moneda y START y juega contra la CPU. A los 600 fotogramas del primer combate,
P2 mete moneda y START (HERE COMES A CHALLENGER, 1696), elige
`KOF_COV_TEAM2` (equipo 10, 0x1e-0x20) y empieza el versus.
- En los versus impares, P2 hace sus tareas de vsall: los comandos de su
  tabla (especiales y DM con A-D), los básicos, los agarres y la provocación.
  P1 ataca con el patrón `jump`. En los pares es al revés.
- Cada versus acaba por K.O. del equipo entero. El que gana sigue contra la
  CPU, y a los 600 fotogramas de ese combate el que perdió vuelve a entrar con
  moneda y START.
- `KOF_COV_VERSUS` versus (3 por defecto). Después, 1200 fotogramas contra la
  CPU y fin.
- Un lado humano que pierde contra la CPU continúa (moneda, START, A).

En la pasada `vs2p` (36 549 fotogramas):
- 1094: P1 contra la CPU (0x19);
- 1696: entra P2;
- 2252-11223, versus 1: gana P1, P2 completa sus 53 tareas con 0x20;
- 12057: P2 vuelve a entrar;
- 12613-23013, versus 2: gana P2, que sigue contra la CPU (0x18, la CPU a la izquierda);
- 23822: P1 vuelve a entrar;
- 24302-35128, versus 3: gana P1;
- 35317: P1 contra la CPU.

El versus a dos jugadores ya estaba cubierto por vsall. La pasada solo
añade 74 PCs nuevos: 55 en el versus 1 y 19 en el versus 3.

La captura `build/cap/chain_vs2p` cubría las IRQ de los fotogramas 1600 a
11300: la entrada del retador y el primer versus. La tenían `run.sh` e
`inputs.txt`. A2 la pasó por última vez con el código final de lane-a,
d42c329 (en dev como 89a9e08): partía de dev 52885cb y tenía `vs2p` y
`vs2p_fp` en TRACES. Resultado: EQUAL, 9700 de 9700. Después se borró para liberar disco
(1,8 GB). Se rehace con el `run.sh` de esta pasada: `KOF_FIRST=1600`,
`KOF_COUNT=9800`, `KOF_END_FRAME=11300` y `capture_chain_video.lua`, sobre
`build/cov/vs2p/inputs.txt`, sha256 86dad97092e04e402871d8540a828eafb622107eadc9eccecd21683cf495b63c.

**Free Play** (MAME 0.264, `neogeo.cpp` y `-listxml`):
- Es el DIP de placa SW:7, bit 6 (0x40) del puerto `DSW`, que se lee en
  REG_DIPSW (0x300001). Está activo a 0 y por defecto apagado (bit a 1).
- La BIOS euro lo mira en 0xc1179a y 0xc117e0 (con Free Play no compara los
  créditos de 0xd00034) y en 0xc1293c (con Free Play no descuenta el crédito
  del START).
- No está activado en ninguna pasada ni captura.

### `vs2p_fp`: `vs2p` con Free Play (la configuración de la release)

`KOF_DSW=bf KOF_COV_FREEPLAY=1 KOF_COV_ATTRACT=3000`.
- DSW: el puerto `DSW` de MAME vale 0xbf, el byte que se lee en 0x300001. Solo
  está activo SW:7 (Free Play, bit 6 a 0). SW:1 (Setting Mode), SW:2 (Cabinet
  Normal), SW:3 (Joystick), SW:4-5 (COMM, cabinet 1), SW:6 (link) y SW:8
  (Freeze) están apagados, es decir, a 1.
- `cov_run.sh` lo pone con `cfg/kof98.cfg` y lo guarda en `DIR/dsw`.
  `cov_trace.sh` y `cov_host.sh` (`covhost COV_DSW`) lo leen de ahí.
- No hay monedas: el escenario solo pulsa START, tanto para empezar como para
  retar y continuar. Sin entradas hasta el fotograma 3000: es el attract.

Pasada `vs2p_fp`, 38 456 fotogramas:
- 3000: START de P1;
- 4364: START de P2 (retador);
- 4905-13767: versus 1, gana P1;
- 14639: P2 vuelve a entrar;
- 15180-24616: versus 2, gana P2, que sigue contra la CPU;
- 25452: P1 vuelve a entrar;
- 25917-36944: versus 3, gana P1.

En la traza de MAME, la BIOS toma el camino de Free Play:
- 0xc117b8 en el 3072, 0xc11814 en el 2988 y 0xc12958 en el 3072;
- 0xc117a8, 0xc117ec y 0xc12948, que comparan y descuentan créditos, no se
  ejecutan.

Todos esos PCs ya estaban en la base. covhost interpreta los mismos 126 PCs
de la BIOS que en `vs2p`: Free Play no añade código de la BIOS. El juego lee
los créditos (0xd00034) en 0x0a08, 0x21b4, 0x9896 y 0xf63c6; con Free Play
siguen a 0. Por eso las pasadas que quedan van con Free Play.

Capturas por ventanas, con `inputs.txt`. Cada `run.sh` pone el mismo DSW en
`cfg/kof98.cfg`:
- `build/cap/chain_vs2p_fp_boot`: del encendido al 3400 (BIOS, attract y
  START de P1);
- `build/cap/chain_vs2p_fp_vs`: las IRQ del 4300 al 13900 (entrada del
  retador y versus 1 completo);
- `build/cap/chain_vs2p_fp_ko`: la misma ventana, del 4300 al 13 900, con las
  entradas movidas un fotograma (`build/cov/vs2p_fpe`, «Numeración de
  fotogramas»). Para el lote de R2. Contiene el versus 1 entero hasta el
  K.O.: P2 pierde su tercer personaje (0x20) hacia el 12 900; la tarea del
  combate (0x84b74) pasa a 0x8d6b0 en el 13 100 y vuelve a 0x2d22a en el
  13 800. 1,6 GB.

### `sdip`: los soft DIP distintos del valor por defecto

`KOF_DSW=bf KOF_COV_FREEPLAY=1`, guion `build/cov/dipall.txt` y 8000
fotogramas de attract. En el modo de test, SLOT1 K.O.F.'98 pone cada soft DIP
en el valor siguiente al de defecto:
- PLAY TIME LITTLE FAST, CONTINUE OFF, DEMO SOUND OFF, PLAY MANUAL OFF;
- DIFFICULTY LEVEL 1, CREDIT/LEVEL, GAME MODE SINGLE 1PT, CONT. GAME OFF;
- BLOOD/FLASH ON, LANGUAGE SPANISH.

En la pasada, P1 elige un solo personaje (`side 0 pick 00`) y cada derrota
acaba en GAME OVER sin pantalla de continuar; con Free Play, START empieza la
partida siguiente. 120 000 fotogramas, 24 partidas cortas.

### `opts`: capturas para la pantalla de opciones (carril B, r1d)

Completan `chain_sdip_fp` del carril B con los soft DIP que esa captura no
tiene. La nvram se construye como la de B: su base
`chain_sdip_fp/base/nvram/kof98/saveram` (sha256 8523c69e…) con los bytes
0xD00226-0xD0022F cambiados a `02 00 01 00 03 01 05 00 00 02`:
CONTINUE OFF, DEMO SOUND OFF, CONT. GAME OFF, BLOOD/FLASH OFF/OFF y
LANGUAGE PORTUGUESE; el resto en su valor por defecto. El fichero de MAME
tiene las palabras al revés: el byte de la dirección X está en el
desplazamiento X^1. Resultado: `build/cov/opts/saveram_pt.bin`, sha256
acd12acc6b58fe2f9d6df441b80d270214cc669a7885e9dba84294acda7c5a3b. La BIOS lo
copia a 0x10FD84 (`cov_sum`: `…02000100030105000002`).

Pasada `build/cov/opts`: `KOF_SAVERAM=<ruta absoluta> KOF_DSW=bf
KOF_COV_FREEPLAY=1 KOF_COV_SCRIPT=w3000 KOF_COV_TEAM=00,01,02
KOF_COV_NOTASKS=1 KOF_COV_ATTACK=none KOF_COV_GAMEOVER=all`, 30 000
fotogramas (`KOF_SAVERAM` es nuevo en `cov_run.sh`; el ataque `none` en
`cov_scen.lua`). Combate desde el 3582; P1 pierde los tres personajes hacia el
13 126 y sale GAME OVER sin pantalla de continuar.

Capturas (`build/cap`, cada una con `run.sh`, `inputs.txt`, `saveram0` y
`cfg/kof98.cfg.src`; `run.sh` copia `saveram0` a la nvram):
- `chain_opts_attract`: del 1500 al 3000 (attract en portugués, sin sonido);
- `chain_opts_fight`: del 3400 al 4900 (entrada al combate, BLOOD/FLASH OFF);
- `chain_opts_gameover`: del 12 500 al 14 100 (última derrota y GAME OVER
  sin continuar). En e1500 la tarea es 0x8a74a, como en el `cov_sum` sin
  depurador del 14 000.

### `aes7` y `aesv`: modo AES, Survivor (modo 7) con el Ex de 0x24

**Fuera del alcance de la release (requiere BIOS AES).** La release es la BIOS
euro MVS con DSW 0xbf: ahí 0x10FD82 vale 1 y el modo 7 no se alcanza. Estas
pasadas no van a TRACES del carril A ni a la base de N5: `cov_windows.py`
no toma como base las pasadas con `DIR/bios`. Las listas se quedan en
`build/cov/aes7` y `build/cov/aesv` (`new_pcs.txt`) para cuando se quiera.

La release de MVS no llega al menú AES: la BIOS euro deja 0x10FD82 a 1 (MVS).
Para la traza se usa la Universe BIOS 4.0 del `neogeo.zip` del usuario
(`KOF_BIOS=unibios40`, `DIR/bios`). Al encender, con A+B+C pulsados, sale
REGION SETUP: A, C (EURO), B (CONSOLE-AES) y C para salir. Es el guion
`+A +B +C w200 -A -B -C w120 A w104 C w104 B w124 C w600 S`.

- El menú del juego es la tarea 0x011ee4. El cursor es el byte 0x1085d2: 0
  TEAM PLAY … 4 SURVIVOR, 5 PRACTICE, 6 OPTION. Con SURVIVOR el modo
  (0x10a849) vale 7 (tabla 0x11fac).
- `KOF_COV_AESMODE=N` baja el cursor hasta N y pulsa A. Con `N+`, mantiene
  A+C y pulsa A y START en el mismo fotograma: es la variante de 0x139ae, que
  pone el bit 0 de (27634,a5). Se vuelve a aplicar cada vez que reaparece el
  menú.
- En Survivor, P1 elige un solo personaje (0x24, el Ex de Rugal) contra
  equipos de 3. Al perder, la continuación usa los créditos AES. Con
  `KOF_COV_GAMEOVER=all` se esperan todas; luego GAME OVER y vuelta al menú.
- covhost no vale con la unibios: nhw no tiene tiempos de acceso para su
  código (`UNMODELLED 0x10C18520` …) y la firma de IRQ se separa. Las
  ventanas se eligen por fases y la traza es solo de MAME.
- Comprobación de que la pasada se reproduce: volcados de `cov_sum` en la
  reproducción. En el 1676, P1/P2 0x24/0x21 y modo 07. En el 420 774, P1
  vida 30, P2 vida 103, 0x24/0x25 y modo 07. Coincide con `drive.log`.

Pasada `aes7` (modo 7, sin la variante), cortada en el 423 000:
- 1-5362: el elemento 24/1/0 (Ex de Rugal, 27 tareas);
- 38 partidas de Survivor, cada una hasta perder;
- en la 39.ª, 420 532-422 793: la CPU saca a 0x25 (equipo 12) en la fase 2,
  después del equipo 8 (0x18-0x1a). Es lo que dice 0x2935e para el modo 7:
  rand(13) en cualquier fase.
- Ventanas: 1-11 200, 13 000-16 500 y 418 300-423 000.
- 32 431 PCs. 3 612 nuevos frente a la base euro de entonces: BIOS 1 304,
  todos de la unibios; P1 2 300 (0x07 799, 0x02 456, 0x03 430, 0x08 349,
  0x01 167, 0x00 74, 0x09 14, 0x05 10, 0x0f 1); RAM 8.

Pasada `aesv` (modo 7 con la variante, `KOF_COV_AESMODE=4+`), cortada en el
29 800:
- 1427: `aes mode 07 flags 01`, el bit 0 de (27634,a5) puesto;
- la CPU toma los equipos de 0x2958e (rand(16), tablas 0x28c6e y 0x28ca4).
  En la segunda partida salen equipos que no son oficiales: 0x0e, 0x13,
  0x14, 0x13, 0x23.
- Ventanas: 1-5400, 12 700-13 300, 20 600-21 200, 23 600-24 100,
  26 500-26 800 y 29 500-29 800.
- Nuevos 94, todos de P1: 0x0139ae-0x0139e2 (la variante) y
  0x02958e-0x0295e0 (el orden de la variante), más el menú (0x011fe6,
  0x0120ca-0x0120ce) y los combates.

## Numeración de fotogramas: lo que hay de verdad en cada traza

Hasta el arreglo de `cov_drive.lua`/`cov_sum.lua` (BUGS, «Las pasadas de
cobertura N5 … desfasadas un fotograma»), `cov_run.sh` grababa sin depurador.
En esa numeración, cada fotograma va un `frame_done` por detrás de MAME con
`-debug`, que es lo que usan `cov_trace.sh` y las capturas `chain_*`, y de
covhost. Desde la primera entrada, la partida reproducida no es la del
`drive.log`.

Las trazas, las capturas y covhost coinciden entre sí (de ahí los «N de N»).
Son ejecuciones reales de MAME de su `inputs.txt`, así que sus PCs valen.
Lo que no vale son las fases del `drive.log` ni lo que se describe arriba
de cada pasada.

Lo que juega de verdad cada `inputs.txt`: covhost, que numera como MAME con
depurador, leyendo cada 300 fotogramas la tarea principal (0x108500), los
personajes y las marcas de CPU:

| Pasada / traza | Contenido real |
|---|---|
| `vsall`, `vsall2`, `vs10` | versus 2P (modo VS) como se describe: no hay CPU de por medio |
| `vs2p` | P2 entra contra la CPU; versus 2P 4500-14 100, 14 700-20 100 y 24 600-36 549; entre medias, P1 contra 0x13 |
| `vs2p_fp` | versus 2P 5400-12 900, 13 500-18 000, 26 400-31 800 y 32 400-36 000; P1 contra la CPU en 3900, 20 400 y 37 500 |
| `arc9`, `arc9end`, `arcj`, `arcjend`, `arck2`, `fin1`, `fin2`, `fin3` | arcade contra los equipos 0-8 con continuaciones; ninguna llega a la fase 6, a Rugal (0x24) ni al final. Los combates contra los equipos 9-11, Rugal, «Rugal y final» y las «trazas enteras de los finales» no están en ellas |
| `sdip` | como se describe (soft DIP, selección de un personaje, partidas cortas) |
| `attr` | la demo, sin entradas: no le afecta |

Capturas:
- `chain_vs2p_fp_boot`: el attract y el START de P1, como se describe.
- `chain_vs2p_fp_vs`: entrada del retador, selección de P2 y versus 2P desde
  el 5400. Hasta el 13 900 el combate no acaba: P1 ha perdido dos personajes y
  P2 uno. No contiene el K.O. del versus 1 (está en `chain_vs2p_fp_ko`).
- `chain_fin1` (707 279), `chain_fin2` (464 975), `chain_fin3` (177 278) y
  `chain_sdip` (12 187) contenían combates contra 0x0c, 0x0c/0x0e, 0x13 y
  0x11, no las escenas esperadas. Se han borrado para liberar disco (1,2 GB) y
  se rehacen con las entradas movidas para el lote de R2.

El código del final (0x87f18, después de Rugal; su guion, 0x88xxx; los
créditos, 0x8958a-0x8a422) y la escena antes de Rugal (0x868e8) no están en
ninguna traza.

## Finales: despachador, tabla por equipo y PCs sin cubrir

Trazado en MAME desde el último combate con Rugal, con las entradas de cada
pasada movidas +1 fotograma (numeración arreglada, «Numeración de
fotogramas»). En las seis el final se reproduce de verdad: la tarea pasa por
0x87f18. Trazas `tr_cov_<pasada>e`:

| Equipo de P1 | Pasada | 0x87f18 en | PCs de la traza | Nuevos |
|---|---|---|---|---|
| 0 Japón | `arcje` | 580 530 | 15 507 | 2 278 |
| 1 | `fin1e` | 711 983 | 15 640 | 485 |
| 2 | `fin2e` | 469 615 | 14 556 | 61 |
| 3 (Free Play) | `fin3e` | 318 552 | 17 012 | 47 |
| 5 Kim (Extra) | `arck2e` | 1 012 681 | 15 034 | 3 |
| 0x25/0x24/0x23 | `arc9e` | 456 865 | 17 306 | 120 |

La escena antes de Rugal está trazada en `fin3q` (311 150-312 010, 273
nuevos) y `fin3p` (312 001-314 669, 1 010 nuevos). Con estas ocho, la base
pasa de 76 381 a 80 658 PCs.

Capturas del final para el lote de R2 (`build/cap`, entradas de `arcje`,
DSW 0xff como `arcj`):
- `chain_end_rugal`: IRQ del 580 500 al 582 000. La tarea principal es
  0x8e1bc, 0x8e1ca en el 580 530 y 0x88ada desde el 580 600: la muerte de
  Rugal y su guion (0x88400 en el 581 814). 293 MB.
- `chain_end_credits`: IRQ del 587 700 al 589 200. El final de los créditos
  con el dibujo del equipo 0 (0x10a84b = 0, palabra 0x0180 de 0xbaca8;
  0x89cca en el 588 817) y la tabla de récords (tarea 0x89f60 desde el
  588 900; 0x8a086 en el 589 188). 289 MB.

El resto del final (582 000-587 700, el grueso de los créditos) no se ha
capturado por disco: queda pendiente si B lo pide.

Cómo se llega al final (desensamblado):
- 0x2b5e4: al ganar un combate, 0x2da20 cuenta los equipos vencidos. Con 6,
  menos de 3 en (10226,a5), modo < 2 y el bit 5 de (27622,a5) a 0 (una vez
  por partida), la tarea principal (0x108500) pasa a 0x868e8: la escena antes
  de Rugal.
- 0x331cc: al ganar a un equipo con índice ≥ 0x0d (Rugal) y modo ≠ 7, la
  tarea pasa a 0x87f18: la escena de la muerte de Rugal, con su guion en
  0x88xxx.
- 0x88980: de ahí a 0x8958a, los créditos (0x8958a-0x8a422), y en 0x8a086,
  la tabla de récords (0x8b644).
- Tabla de prueba de la BIOS 0x10fd96 (0x115a0): con el bit 5 a 1 va a
  0x868e8, con el 6 a 0x87f18 y con el 7 a 0x8fb20 (modo 7).

Lo único que depende del equipo es un dato: en 0x89cca se lee el equipo
de P1, (10315,a5) = 0x10a84b, o el de P2, (10332,a5), si el bit 1 de
(10226,a5) está puesto. Con él se indexa la tabla de palabras 0xbaca8 y el
resultado va a (114,a1) del objeto: el dibujo del equipo en los créditos.

| Índice | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 0xbaca8 | 0180 | 0181 | 0182 | 0183 | 0184 | 0185 | 0186 | 0187 | 0188 | 0189 | 018a | 018b | 018e | 018e | 018e | 018d |

En el código del final no hay ningún otro acceso al equipo ni a los
personajes, salvo el byte +7 de cada bloque: (10321,a5) para P1 y
(10338,a5) para P2. Es el color del primer personaje, que se copia a
(170,a4) del luchador en 0x2be30/0x2be42. Si vale 1, (1496,a5) = 1 y la
escena usa otro dibujo (0x8739c, 0x873c0).

Comparadas las seis trazas desde 0x87f18, ningún equipo ejecuta código
propio. Solo `fin3e` tiene 129 PCs que no están en las otras: 0x19aa-0x1ac8,
0x9f30-0x9f9a, 0xc056-0xc1de y 0xa80a6-0xa812a, que dependen de Free Play
y no del equipo. Por eso los equipos 4 y 6-11 corren el mismo código con
otro índice en 0xbaca8, y no hace falta trazarlos.

PCs de final que siguen sin cubrir (descenso recursivo desde 0x868e8,
0x87f18 y 0x8958a contra las ocho trazas; se han quitado las tablas que el
descenso tomó por código):

| PCs | Condición |
|---|---|
| 0x08695a, 0x087fb2, 0x08832e, 0x088380-0x088384, 0x0883ea | color 1 del primer personaje: (10321,a5) o (10338,a5) = 1 |
| 0x087fce-0x087fd4, 0x0881fc-0x088202, 0x088296-0x08829c, 0x088490-0x088496, y sus objetos 0x088f1c-0x088f34, 0x08907a-0x0890b2, 0x08918e-0x0891ac, 0x089494-0x0894da | (10312,a5) = 0x10fd83 = 0: región Japón de la BIOS. Con la BIOS euro de la release no se alcanza |
| 0x089cd6, 0x08a092 | final de P2: gana P2 (bit 1 / bit 0 de (10226,a5)) |
| 0x088c1a-0x088c54, 0x088d14-0x088d1e, 0x088e0a-0x088e1a, 0x088ed4-0x088ede | saltarse la escena (bit 1 de (1482,a5), botón) |
| 0x08a0c6-0x08a0ca, 0x08a0e6-0x08a0f6 | tabla de récords: sin nombre nuevo / con el bit 7 de (23270,a5) a 0 |
| 0x087466-0x08748a, 0x08797e, 0x087c22-0x087c26, 0x087c48 | ramas de la escena antes de Rugal, sin identificar |
| 0x0895fc-0x089610, 0x08963c-0x089646, 0x089676-0x08967a, 0x08a42e | ramas de los créditos (sonido 0x2a ya puesto; vuelta de 0x1b3 a 0x1a4 del aleatorio) |

## Resultados (trazas entregadas al carril A)

Base: las trazas del carril A (tr_attract, tr_combat, tr_live14000,
tr_kyo_iori, tr_play, tr_play2), 32 930 PCs. Cada lote se mide frente a la
base más los lotes anteriores. Están en `build/cap/tr_cov_*` (no van a git; se
regeneran con su `run.sh`). Llevan `pcs.jsonl`, `inputs.txt`, `frames.txt`,
`drive.log` y `new_pcs.txt` (PC, traza, fotograma).

| Traza | Pasada | Fotogramas | PCs | Nuevos | Por modo |
|---|---|---|---|---|---|
| `tr_cov_vsall1` | vsall hasta 0x21 y los Ex | 492 000 | 40 636 | 22 449 (BIOS 39) | versus Advanced, 46 elementos |
| `tr_cov_vsall2` | vsall completo | 586 340 | 15 552 (solo ventanas nuevas) | 2 474 | Extra (6 personajes) ~1 474; Advanced 0x22-0x25 ~1 000 |
| `tr_cov_arc9` | arcade (equipo 0x25/0x24/0x23) | 843 000 | 24 296 | 8 140 (BIOS 588) | test/soft DIP 587; 1.ª partida y GAME OVER 734; fases 1-7 con continuaciones 4 987; jefe 79; 3.ª partida 1 753 |
| `tr_cov_attr` | demo del attract sin entradas (CPU contra CPU, 0x00-0x1a) | 2 000 000 | 22 040 | 3 141 | combates de la demo 3 114 (`by_char.txt`: por personaje en pantalla); resto del attract 27 |
| `tr_cov_arcj` | arcade con Japón hasta su final | 600 000 | 23 926 | 1 717 | continuar 383; vs 05 321; equipo 11 (fase 6) 579; vs 07 128; vs 00 128; resto < 80 |
| `tr_cov_arc9end` | `arc9`, todos los fotogramas 455 500-466 700 (jefe, final, créditos) | 466 700 | 20 512 | 51 (BIOS 4) | final |
| `tr_cov_arcjend` | `arcj`, todos los fotogramas 579 000-589 400 (final de Japón) | 589 500 | 20 237 | 10 | final |
| `tr_cov_arck2` | arcade con Kim en Extra hasta su final (ventanas y todo el final, 1 009 000-1 021 400) | 1 025 000 | 20 547 | 277 | vs 10 67; vs 14 66; vs 08 53; vs 07 32; vs 0f 30; Rugal y final 9 (3 después del combate); equipo 9 (fase 6) 2 |
| `tr_cov_vs10` | versus: equipo 10 (0x1e-0x20) y 0x25 en Advanced y Extra, con DM y SDM | 182 617 | 12 895 | 2 341 | 8 elementos, ninguna tarea saltada |
| `tr_cov_vs2p` | dos jugadores: P2 entra a mitad del combate de P1 contra la CPU, 3 versus hasta el K.O., el que pierde vuelve a entrar (ventanas) | 36 549 | 4 721 | 74 | versus 1 55; versus 3 19 |
| `tr_cov_vs2p_fp` | `vs2p` con Free Play (DSW 0xbf), sin monedas, attract hasta el 3000 (ventanas y los START) | 38 456 | 12 434 | 466 | versus 3 299; versus 1 146; versus 2 12; P1 contra 0x07 9 |
| `tr_cov_fin1` | arcade con el equipo 1 (0x03-0x05) hasta su final, equipo 10 en la fase 6 (ventanas y el final entero, 708 163-721 800) | 722 000 | 25 098 | 1 013 | vs 0x10 261; Rugal y final 230; vs 0x0e 204; vs 0x0f 129; vs 0x19 95; resto < 70 |
| `tr_cov_fin2` | arcade con el equipo 2 (0x06-0x08) hasta su final, equipo 11 en la fase 6 (ventanas y el final entero, 465 703-478 472) | 478 500 | 23 390 | 528 | Rugal y final 239; vs 0x02 197; vs 0x14 59; vs 0x10 14; selección 10; vs 0x21 8 |
| `tr_cov_fin3` | arcade con el equipo 3 (0x09-0x0b) con Free Play (DSW 0xbf) hasta su final, equipo 10 en la fase 6 (ventanas y el final entero, 314 666-327 394) | 327 500 | 26 692 | 519 | vs 0x12 265; continuar 114; vs 0x03 109; vs 0x13 25; Rugal y final 1 |
| `tr_cov_sdip` | soft DIP: todos distintos del valor por defecto (`build/cov/dipall.txt`), Free Play, Japón (ventanas) | 120 000 | 7 408 | 251 | selección de un solo personaje (GAME MODE SINGLE) y combates sin continuación |

En total hay 43 451 PCs nuevos: la base pasa de 32 930 a 76 381 (unión de
la base y todas las `tr_cov_*`, solo con la BIOS euro).

Las dos trazas enteras de los finales solo añaden 61 PCs: el código
compilado en nativo que las ventanas no trazan es casi nada.

En cada lote, todos los PCs que covhost vio ejecutar al intérprete de reserva
(con el código nativo del carril A de ese momento) están en la traza de
MAME:

| Lote | PCs de covhost en la traza |
|---|---|
| vsall1 | 20 941 de 20 941 |
| vsall2 | 2 288 de 2 288 |
| arc9 | 7 501 de 7 501 |
| attr | 2 769 de 2 769 |
| arcj | 1 586 de 1 586 |
| arck2 | 206 de 206 |
| vs10 | 2 142 de 2 142 |
| vs2p | 13 de 13 |
| vs2p_fp | 432 de 432 |
| fin1 | 828 de 828 |
| fin2 | 460 de 460 |
| fin3 | 451 de 451 |
| sdip | 93 de 93 |

Con el código nativo que ya incluía vsall1 (kof-a, 19:29), vsall entero
interpreta 3 977 PCs y 0 sucesos sin modelar.

### Sucesos que `nhw` no modela (para el carril B)

- `0x400062D8`: camino de IRQ dentro de la instrucción de 0x0062d8. Hay 5
  en `va3`, desde el fotograma 26 375. Ya no aparece con el `nhw` de las
  19:29.
- `0x10C190C8`: desfase de acceso desconocido en la BIOS (0xc190c8, modo de
  test), en los fotogramas 1203 y 2380 de `arc2`/`arc9`. Con el código de
  kof-a 996c2ed ya no aparece (BUGS.md).

Ninguno rompe la sincronía con MAME: las firmas de IRQ siguen iguales.

## Orden de equipos de la CPU

Rutina 0x2935e (estado de un objeto de la pantalla de orden). Las direcciones
son de la ROM P fija; `(n,a5)` con a5 = 0x108000.

- Entrada: si el bit 2 de (10120,a5) está puesto (demo), va directo a la
  elección; si no, necesita (3,a0) == 3 en el bloque de equipo. Si el bit 3 de
  (27932,a5) está puesto (lo pone 0x8c5d6), pasa antes por 0x29516, que
  guarda el equipo anterior en la palabra 0x100080 + 2·(fase − 1). Si
  (27622,a5) es negativo (0x294c4 le pone 0xc0 tras elegir), salta a 0x29412
  y reescribe el equipo ya elegido: una continuación no sortea de nuevo. Con
  el modo (10313,a5) = 6 va a 0x29654 (otra rama, sin sorteo).
- Fase: 0x2da20 cuenta los bits de la máscara de equipos vencidos (10134,a5)
  = 0x10a796, sin contar el bit 12. La máscara la escribe 0x331dc al ganar.
- Modo 0/1 (MVS): fase 5 (sexto combate) → equipo 9 + rand(3), es decir el
  9, el 10 o el 11 (0x294f6); fase 6 → equipo 13 (0x24, Rugal), (10224,a5) =
  7 (0x29504); fases 0-4 → rand(9) saltando los equipos vencidos (equipos 0-8).
- Modo 7 (0x29544): menos de 12 equipos vencidos → rand(13) saltando los
  vencidos, así que el equipo 12 (0x25 0x25 0x25) puede salir en cualquier
  fase; con 12 vencidos → equipo 12 si su bit 12 no está, si no Rugal. Con el
  bit 0 de (27634,a5) (lo ponen 0x115f2 y 0x139dc, este si (23170,a5) & 0xf0
  = 0x50 y (23171,a5) & 0xf0 = 0x10) va a 0x2958e: rand(16) y los equipos
  0x12-0x14 de la tabla 0x28ca4. El modo 7 solo lo escribe el menú de modos
  AES (0x12040, tabla 0x11fac = 01 03 00 02 07 06) y el menú de depuración
  (0x115xx); en MVS 0x9dd8/0x9de6 escriben 0 o 1.
- Equipo → personajes: tabla 0xb4c5e (equipo 10 = 0x1e 0x1f 0x20, equipo 12 =
  0x25 ×3, equipo 13 = 0x24 ×3). Con el bit 0 del modo a 0 (un jugador),
  0x294d2 toma uno de los tres con rand(3).
- Escritura: 0x29422/0x29428/0x2942e copian los personajes al bloque de P2
  (+4..+6), 0x29416 el equipo (+1).
- rand(n) = 0x296a4: `jsr 0x33a8; rol.b #1,d0; mulu d1,d0; lsr.w #8,d0`.
  0x33a8 suma al d0 de entrada el contador de línea del LSPC (0x3c0006), lo
  desplaza 3, suma las palabras 0x100090 y 0x10008e, incrementa 0x100090 y
  devuelve el byte de la tabla de la BIOS 0xc04200. Es una permutación de 256
  valores; tras rol y ×3, 86/85/85 índices dan los equipos 9/10/11.

Depende, pues, del ciclo exacto de la llamada (línea del LSPC) y de cuántas
veces se ha llamado antes al RNG. Una pasada no se puede dirigir sin buscar
estados, pero cada pasada independiente tiene un tercio de probabilidad.

Comprobado con un toque de escritura de MAME en la repetición de `arck2`
(`watch_ram_pcs.lua` registrando cada escritura): en cada combate y cada
continuación 0x29320-0x2932c ponen 0xff en +4..+6 de P2 y 0x29422-0x2942e
escriben el equipo; la máscara pasa por 0x04, 0x84, 0x94, …, 0xf4 (0x331dc) y
en el fotograma 804 086 la rutina escribe 0x1b 0x1c 0x1d (fase 5, equipo 9).
El punto de vigilancia anterior que «no registró nada» era un fallo de la
herramienta: la escritura está en ese intervalo.

## Pendiente

- Finales: trazados de verdad en `arcje`, `fin1e`, `fin2e`, `fin3e`,
  `arck2e` y `arc9e`, y la escena antes de Rugal en `fin3q`/`fin3p`. Los
  equipos 4 y 6-11 no hacen falta: el final no tiene código propio por equipo
  (sección «Finales»). Quedan sin cubrir las ramas de esa sección: color 1,
  final de P2, saltarse la escena y récords. La de la BIOS en región Japón no
  se alcanza en la release. El bot no llega al final con el equipo 4 en un
  millón de fotogramas, pero no hace falta.
- La CPU con 0x25 (equipo 12): solo en el modo 7 (ver «Orden de equipos de
  la CPU»), que en MVS no se alcanza. Trazado con la unibios en `aes7`, fuera
  del alcance de la release. El equipo 10 sí sale en arcade MVS,
  en la fase 6 (`fin1`).
- Las ventanas solo trazan los fotogramas donde covhost ve código
  interpretado. Cuando hay código compilado en nativo que nunca se trazó, ese
  código no aparece si su fotograma no está en una ventana. En los dos
  finales trazados enteros eso son 61 PCs (`tr_cov_arc9end`,
  `tr_cov_arcjend`).
- Capturas `chain_*` de las pasadas nuevas: para R2 solo `chain_vs2p_fp_ko`,
  `chain_end_rugal` y `chain_end_credits`; las demás no se han hecho. Son 2,1 GB por
  cada 11 000 fotogramas, así que solo tienen sentido por ventanas
  (`KOF_FIRST`/`KOF_COUNT`) donde el carril A lo pida.
- Soft DIP: hechos en `sdip`. «Here comes a challenger» está en
  `vs2p`/`vs2p_fp`. El modo AES (`aes7`/`aesv`) queda fuera del alcance de la
  release.

## Pulstar: rutinas que ninguna traza alcanza

Lista de `tools/pul_cov.py` sobre las trazas de `build/cov/tr_*` (docs/PULSTAR_ROM.md 8). Para cada rutina: desde dónde
se llega, y si una captura de MAME 0.264 la puede alcanzar.

| Rutina | Qué es / desde dónde | ¿Alcanzable? |
|---|---|---|
| 0x000938 | Alta del jugador 2 (0x10fdb7 = 1, bit 1 de 0x10fdb4, vidas, cuenta de fases 0x101ade), desde PLAYER_START (0x8aa) en 0x8e2 (los dos START: 0x10fdb4 & 3 = 3) y 0x8f2 (solo P2) | Sí: partida a dos jugadores (`chain_2p`) |
| 0x000afe, 0x000b50, 0x000b92 (y 0xb2c) | Aviso de copia. 0xa42 (petición 0 de USER, 0x604) pone 0x10003a = 0 (0xaf4), guarda las soft DIP y espera en 0xa94-0xa9c 0x30d41 vueltas de `subq.l`/`bcc` sin tocar el perro guardián; solo si la espera acaba sin reinicio llama a 0xafe (0x10003a = 1) y el siguiente 0x6d0 salta a 0xb2c: paleta 0xb92, texto "WARNING … ORIGINAL SNK BOARDS ONLY" (0xbb0) con 0xb50 y bucle infinito en 0xb48 | No en MAME: el perro guardián reinicia la máquina en la espera (traza `tr_attract`: los PCs 0xa54-0xa9c son nuevos en el fotograma 282 y el siguiente PC nuevo es el vector de reinicio 0xc00402 en el 290; `chain_boot`: "RESET after_frame=290"). Solo en una placa sin perro guardián, o con una RAM de respaldo hecha a mano con 0x10003a ≠ 0 en la zona del juego (0x100000-0x100fff, que la BIOS guarda y restaura), que el juego no produce |
| 0x002d78 | Número de naves de reserva en cifras (BCD, tabla de caracteres 0x1d1c) cuando 0x10132a (P1, 0x2ce0) o 0x10132b (P2, 0x2d56) ≥ 0x10; con menos se dibuja un icono por nave (0x2ca8) | Sí, en teoría: hacen falta 10 naves de reserva. 0x974 pone el contador a la opción PLAYER (0x10fd8a, 0-3) + 2, es decir 2 a 5, y cada vida extra (0xb5ea, `abcd` de 1) llega con ONEUP (tabla 0x113c: primera y cada, p. ej. 300 000 / 200 000). Con PLAYER 6 y ONEUP 200k/200k, 5 vidas extra = 1 000 000 puntos sin perder naves; no capturado |
| 0x00b5ea | Vida extra: suma 1 (BCD) a las naves del jugador, desde 0x1070 cuando la puntuación pasa el umbral de ONEUP (0x108a) | Sí: la partida completa pasa de 300 000 puntos |
| 0x015e24, 0x01f9b2, 0x022d62, 0x022e2c | Partes de objetos (enemigos) de fases que las trazas de la fase 1 no recorrían | Sí: trazas de la partida completa (ver abajo) |
| 0x037d02 | Pantalla "CARD SAVE OK?" (YES/NO, 0x37d58…): tras la partida, solo si la llamada CARD de la BIOS (0xc00468 con 0x10fdc4 = 1, NGH 0x89 en 0x10fdce) deja en 0x10fdc6 algo distinto de 0 y de 0x81, es decir, con tarjeta de memoria | Con tarjeta: MAME la emula (`-memc FICHERO.neo`; un fichero nuevo se crea a la primera). Sin capturar |
| 0x03ad90 | Pantalla "CARD LOAD OK?" (0x3adc0…), la misma condición | Igual que la anterior |

## Pulstar: la búsqueda de entradas y la reproducción se separaban (fase 5)

Síntoma: la primera búsqueda de la fase 5 (`build/cov/game/s4_try2`, `tools/pul_stages.sh` con `PUL_ACCEPT=1
PUL_MAXDEPTH=24`, semilla 1) dejaba unas entradas que, reproducidas desde el encendido sin estados, seguían el log de
la búsqueda hasta ~108500 y luego no: la reproducción acababa en GAME OVER (~113650) y la partida volvía a la fase 1.

Cómo se localizó:

1. La búsqueda es determinista: repetida con los mismos parámetros (`build/cov/rerun`) da las mismas líneas de log,
   carga a carga. Con `PUL_DEBUG=A,B` escribe el ramsum (el de `cov_sum.lua`) de cada frame_done en cada pasada.
2. El último valor de cada frame (el de la rama que se quedó) contra la reproducción de sus entradas
   (`tools/mame/pul_detcheck.lua plain`): iguales hasta 108808 (fin de la recuperación tras la pérdida aceptada 6,
   ramsum 981331d6, el suelo: segmento 828); el primero distinto es 108809. La pasada que siguió en vivo desde 108808
   da 47feeeb6, igual que la reproducción; todas las pasadas cargadas desde el estado del segmento 828 dan e1a3c243.
3. Hipótesis descartadas:
   - Registro de entradas en el fotograma en que se acepta una pérdida o se restaura: desde el estado verdadero de
     108808 se probaron las 64 combinaciones de mandos (palanca, A, START) para el fotograma siguiente. La grabada
     (A) da 47feeeb6 y ninguna da e1a3c243, así que no es la entrada.
   - Estado de sonido / Z80 / RNG que no esté en el estado guardado: con `pul_detcheck.lua reload` (guardar, jugar el
     segmento, cargar y volver a jugarlo) cada 20 fotogramas de 108300 a 109300 y en 108808 con 42 fotogramas, la
     segunda pasada coincide con la reproducción fotograma a fotograma. Un estado guardado en cada fotograma de 89800
     a 120000 (`savecheck`) no cambia ninguna suma y ninguno se retrasa.
4. Causa: las ranuras de estado eran un anillo de 64 (`pul_seg` + segmento mod 64). Antes de volver al segmento 828,
   la búsqueda había llegado a 110740 (unos 90 segmentos más allá) y retrocedía a saltos de hasta 24 segmentos. Por
   eso la ranura 60 ya guardaba el segmento 892. Al «cargar el 828», la máquina se ponía unos 1300 fotogramas más
   adelante mientras el contador decía 108809, y las entradas grabadas para 108809-108850 eran las de ese otro
   estado. La ranura 60 que quedó al final tenía puntuación 1850 y 0 vidas, no el estado de 108808, que tiene
   puntuación 0. Por la misma razón, sin pérdidas aceptadas, cualquier retroceso de más de 64 segmentos desde el
   punto más lejano alcanzado habría fallado igual. Las capturas entregadas no se ven afectadas: cada una se comprobó
   reproduciéndola desde el encendido con el mismo ramsum.
5. Un segundo defecto, que no es la causa aquí: MAME 0.264 no ejecuta un guardado o una carga pedidos mientras haya
   temporizadores anónimos pendientes (`running_machine::handle_saveload`, `src/emu/machine.cpp`; espera hasta un
   segundo). La búsqueda instrumentada registró una carga ejecutada después del frame_done siguiente (LOADLATE, la
   del segmento 854 en 109691). Esa carga está en una rama que se abandonó, pero desplaza un fotograma la rama que
   empieza. En toda la reproducción desde el encendido no se retrasó ningún guardado.

Corrección (`tools/mame/pul_search.lua`):
- Una ranura por número de segmento; las anteriores al suelo se borran.
- Si una carga no se ha ejecutado al llegar el frame_done, ese frame_done no cuenta y los mandos siguen siendo los del
  punto guardado.
- Un guardado que no se ha escrito al llegar el frame_done siguiente no se vuelve a cargar.
- La búsqueda para en GAME OVER.
- `tools/pul_stages.sh` reproduce cada fase desde el encendido y no sigue si el ramsum no coincide.

Prueba: una búsqueda corta con dos pérdidas aceptadas y una continuación (108000-109600) da 01d0def1 tanto en la
búsqueda como en la reproducción.

## Pulstar: partida LEVEL 1 / PLAYER 6 y guía de peligro desde la RAM

Con LEVEL 4, la fase 6 no salía. Por eso la partida se juega con las opciones de la ranura 0 de la RAM de
respaldo de `saveram0`: PLAYER 6 y LEVEL 1, y el resto por defecto (`03 00 00 00 00 00 00 01 00 00`, vista
del 68000). Son las opciones del menú del juego, guardadas en la saveram de arranque. No es un truco de memoria.
Cada captura lleva su `saveram0` y su `init_sram.bin`.

`PUL_DANGER=M,T` (`tools/mame/pul_search.lua`) solo cambia la elección de entradas, no la emulación. Lee de la
RAM lo mismo que comprueba el juego:

- Los objetos enemigos: los pools 0x105b14, 0x106514 y 0x106d14, de 64 bytes cada objeto (se configuran en
  0xbfac-0xc16a). Cada uno tiene una caja que se compara con la de la nave como en 0x46ec.
- El decorado: el mapa 0x10d000, que se lee como en 0x53d4, 0x540a y 0x5468.

M (16) y T (4) son parámetros de la búsqueda, no valores del juego. Cada fase se da por buena solo si la
reproducción desde el encendido da la misma suma de RAM.

Las dos muertes analizadas en la fase 2:

- 34845: una bala del pool 0x106d14.
- 32860: el muro superior derecho del mapa.

Resultado: la fase 2 (palabra 3) se pasó en el 34265, sin pérdidas. Pendiente: la fase 3 (palabra 2) se
atasca en 52000-53000.

## Pulstar: el final tras el último jefe (desensamblado de 089-p1)

Tareas: el planificador 0x1da6 recorre 30 huecos de 8 bytes en 0x10102c: (0) activo, (1) contador, (2) espera y (4) PC.
0x1e08 guarda la vuelta en (4) y espera d0 cuadros. La tabla de PC iniciales está en 0x1e24 (0x1d7a borra los huecos y
la vuelve a cargar). El hueco k se activa escribiendo 0xff en 0x10102c + 8k.

- **Tras cada fase, tarea 22 (0x3851e, se activa con 0x1010dc):** con el contador de fase 0x101adc (0x101ade para 2P,
  si 0x101736 ≠ 0) igual a 9, que es la última fase, activa la tarea 17 (0x1010b4 = 0xff), se apaga (borra 0x1010dc) y
  espera. Con el contador en 8 salta la pantalla de STAGE CLEAR y va directa a 0x388d2. Con cualquier otro valor
  muestra STAGE CLEAR. En los dos últimos casos, 0x388ee suma 1 al contador.
- **Final, tarea 17 (0x3899c):**
  1. Borra el estado de jugador de la BIOS (0x10fdb6, o 0x10fdb7 para 2P) y espera 4 × 60 cuadros.
  2. Funde la pantalla (0x5c32) y espera otros 3 × 60.
  3. Reinicia las tareas (0x1d7a) y vuelve a activar la 17, la 15 (0x1010a4) y la 19 (0x1010c4).
  4. Limpia la VRAM del LSPC y pone temporalmente la palabra de fase en 0x15 (0x4f24) para el escenario del final.
  5. Crea los objetos 0x090a y 0x090b; el desplazamiento sigue hasta que 0x101376 llega a 0x700.
  6. Con el bit 3 de 0x3c0006 puesto espera 9 × 60 cuadros más.
  7. Siguen el vuelo y los créditos del equipo. En 0x395d8 salta a 0x3a18e.
- **Saltar el final, tarea 19 (0x3a15e):** cada cuadro, si 0x10fd82 (indicador MVS de la BIOS) no es 0 y
  (0x10fd97 | 0x10fd9d) & 0xf0 no es 0 (un botón A-D recién pulsado por cualquiera de los dos jugadores), salta a
  0x3a18e. Sin pulsar nada, el final se ve entero.
- **0x3a18e:** reinicia las tareas y pone el contador a 10 (0x3a1dc). Si 0x115c lo pide, sigue la entrada de nombre
  (tarea 0x1010d4) y luego la tarea 0x1010fc: GAME OVER y BEST PILOTS.

No hay otra condición: ni continuaciones, ni dificultad, ni puntuación. Lo único que cambia lo que se ve es un botón
pulsado durante el final en una MVS. Esto está medido en MAME 0.264 desde el estado de la búsqueda del 192887, sin
pulsar nada:

| Suceso | Cuadro |
|---|---|
| Se activa la tarea 17 (0x1010b4) | 193018 |
| Estado de jugador de la BIOS a 0 | 193019 |
| Contador a 10 | 199096 |
| attract (palabra 0) | 200988 |

Con A pulsado (la observación con `tools/pul_obs.sh` sin la marca N) el final se corta hacia el 193560. La partida
completa (`build/cov/game/full_197008.txt`) no pulsa nada después del 193008, así que su final es el entero; la
captura `chain_ending` va del 193008 al 201000.

## Pulstar: cobertura de la partida entera (fases 6-9 y final)

Con `chain_game_s6a`, `chain_game_s6b`, `chain_game_s7`, `chain_game_s8`, `chain_game_s9` y `chain_ending`
(docs/REGRESSION_TESTS.md §3), las capturas de MAME 0.264 cubren la partida entera desde el encendido: fases 1 a 9,
el final sin pulsar nada (vuelo, créditos), ENTER YOUR INITIALS, GAME OVER, BEST PILOTS y attract, hasta el
cuadro 201000. Las seis dan EQUAL BY FRAME en nathost desde el encendido y `tools/gen_traces.sh` las acepta
(trazas en `build/trace/`, fuera de git).

Código que hoy va al intérprete (traza `NAT_TRACE`, con el `pulstar_native.c` de lane-b dfed763): las seis
capturas ejecutan 9571 PCs que ninguna traza anterior de `tools/native_traces_pulstar.txt` tenía, todos de la ROM
del juego (ninguno de la BIOS). 9517 no tienen código nativo; agrupados (huecos de 16 bytes como mucho) son 80
tramos, en `build/cov/interp_s6_ending.txt` (fuera de git). Los principales:

| Tramos | Qué es |
|---|---|
| 0x2980a-0x35fde | Partes de los objetos (enemigos, jefes y escenario) de las fases 6 a 9 |
| 0x3899c-0x38eca, 0x39490-0x39f50 | Tarea 17, el final (vuelo, escenario 0x15, objetos 0x090a/0x090b, créditos) |
| 0x3a15e-0x3a202 | Tarea 19 (salto a 0x3a18e con A-D en MVS) y 0x3a18e (contador a 10, entrada de nombre) |
| 0x3a21a-0x3a780 | Entrada de nombre, GAME OVER y BEST PILOTS tras el final |
| 0x2fba-0x2fc6, 0x3cea-0x3d74, 0xeb34-0xee48, 0xfa42-0xfc40 y otros pocos | Rutinas comunes que las fases 1-5 no recorrían |

Los pasa a código nativo la próxima regeneración del carril B (`tools/gen_traces.sh` y `tools/gen_native.sh`
con la lista nueva de capturas). La traza solo registra lo que corre el intérprete, así que no dice qué otras
rutinas de la tabla «rutinas que ninguna traza alcanza» corren ya en nativo.
