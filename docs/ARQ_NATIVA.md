# Arquitectura nativa: sin planificador por tramos (diseño, carril A)

Estado: **diseño, sin implementar** (14-12-2026). Decisión del usuario: el criterio de exactitud pasa de ciclo a
ciclo a **por fotograma**. En cada fotograma tienen que salir iguales a MAME 0.264, en todas las capturas:

- la RAM del 68000 (la de trabajo y la de respaldo, pila incluida);
- la imagen y la paleta;
- las muestras de sonido.

Las demás reglas de `CLAUDE.md` no cambian: nada inventado ni aproximado, y todo sale de la ROM o de una captura.

Punto de partida (PERFORMANCE.md, «Paso 5», fase 1 de `chain_play_s1` en ares, medianas por ventana):

| Parte | ms por fotograma |
|---|---|
| Fotograma | 31,1 |
| `cpu68k` (68000 + `nhw` + sonido) | 20,5 |
| — `nhw` (planificador, Z80 y YM2610) | 8,5 |
| Vídeo en la CPU | 10,2 |

El objetivo es 16,9 ms. Según el muestreo de PC (fotogramas 12 000-12 060), el planificador (`head`, `slice`,
`execute_timers`, `sched_vbl`, `run_to`, `flush`) se lleva unos 9 ms antes del corte 3 y el 25 % del fotograma, más
que el propio 68000.

Las cuentas de este documento salen de las 15 capturas de `build/cap/`: las 14 de `check_native` más
`chain_easy_s2`, copiada de `pul-c` (fase 2 a LEVEL 1, con `saveram0`). El recuento de lecturas es de
`debug.log.xz` (líneas `IOR`, por dirección y PC). El reparto por líneas viene de las líneas `IOW` de
`chain_game_s2`: sus primeras 973 IRQ, con la línea contada desde la IRQ1 anterior. Esa cuenta es solo de
diagnóstico, no da ningún valor del port.

## 1. Qué observa de verdad el juego

### 1.1 Lecturas de hardware del 68000 (todas las capturas)

| Dirección | PC | Cuántas | Qué hace con ella | ¿Depende del ciclo? |
|---|---|---|---|---|
| 0x3c0006 (contador de líneas) | 0x00C966 | 231-5327 por captura (attract, título; 0 en las ventanas de partida) | `btst #3,d7`: elige 0x5c0 o 0x3e0. **d7 sigue vivo hasta el `rts`** | El bit 3 siempre es 0 en MAME (`get_video_control`: `(v_counter << 7) \| (anim & 7)`). La línea queda en d7 y puede llegar a la pila |
| 0x3c0006 | 0x02EC32 | 3 por captura | lo mismo (`btst #3`) | igual |
| 0x3c0006 | 0x001F20 y 0x001F72 (IRQ1, 0x1ef6) | 1 por fotograma con la IRQ2 activa (889 en `chain_irq2`, 8689 en `game_s2`, 5002 en `game_s5`, 5057 en `easy_s2`) | `btst #3`: contador 0xc713 (fase de palabra 3) o 0x9420 (palabra 5) | El valor no; d7 se pisa enseguida (`movem.l (a1),d0-d7`, 0x1f48 y 0x1f9a) |
| 0x3c0002 (lectura de VRAM) | 0x004880 | 4-253 por captura | lee, modifica y escribe una palabra | No del ciclo, pero la VRAM tiene que estar al día en ese momento |
| 0x320000, byte alto (respuesta del Z80) | 0xC12028, 0xC11FB2 (BIOS, arranque) | 549-1087 | espera la respuesta 1 de la orden 1 | **Sí**: cuántas vueltas da el bucle y en qué ciclo sale |
| 0x320000, byte alto | 0xC11FEA (BIOS, rutina 0xC11FC0) | 1742, solo en `chain_attract` (fotogramas 5084-19600) | lo mismo, con tope de tiempo por 0x10fe8a | **Sí** |
| 0x320001 bit 6 (TP del uPD4990A) | 0xC11D9C (BIOS, arranque) | 363 479-726 960 | espera un flanco | **Sí** |
| 0x320001 bit 7 | 0xC12CDA (BIOS, arranque) | 52-104 | lee la fecha en serie | Sí (cadencia de la BIOS) |
| 0x320001 | 0xC12768 (BIOS, una por IRQ1) | 1 por fotograma | monedas y servicio; **el byte entero (con TP) se guarda en 0xD00021-0xD00022 de la RAM de respaldo** | **Sí**: el TP en el ciclo de la lectura |
| 0x300000/1, 0x340000, 0x380000, 0x300081 | 0x14C2, 0x14E8 y la BIOS | por fotograma | mandos, DSW y sistema | No: solo del fotograma (`inputs.txt`) |
| 0x400000-0x401fff (paleta) | 0x1EB2, 0x1F48 y otros, y la prueba de la BIOS | por fotograma | memoria | No |

Lo que se desprende de la tabla:

- **En las ventanas de partida** (`game_s2`-`s5`, `easy_s2`), el 68000 no lee nunca la respuesta del Z80 ni el TP
  fuera de 0xC12768. Lo único que lee del hardware es la tabla de arriba.
- **El Z80 no puede cambiar lo que lee el 68000 en partida.** Le afecta solo por el tiempo: los temporizadores del
  YM2610 cortan tramos y con eso mueven en qué instrucción se toma una IRQ (CPU.md, «NMI del Z80»: el fallo de
  `chain_game_s5` en el fotograma 15207 era una IRQ2 tomada una instrucción antes).

### 1.2 Lo que sigue dependiendo del ciclo

La RAM por fotograma incluye la pila. Por eso todo lo que decide **en qué instrucción** entra una IRQ sigue
siendo observable:

- el PC que se apila;
- los registros que guarda `movem` en 0x594 y 0x5b8, entre ellos el d7 de 0xC966 con la línea del raster;
- el orden de las escrituras a RAM antes y después.

Las capturas lo confirman: KOF98 tenía 128 IRQ «a mitad de trabajo» en `chain_play` (CPU.md §10), y Pulstar
desborda en los cambios de escena. La cuenta de ciclos del 68000 nativo se queda, porque ya está:

- ciclos fijos por bloque básico;
- puntos de comprobación;
- el sondeo exacto con `inicio + L ≥ activación` (`vbl_take`);
- el intérprete en el último tramo antes de la IRQ.

Lo que sobra es el planificador que reparte la máquina en ~566 tramos por fotograma (944 con la ventana, CPU.md §8)
para saber dónde acaba cada uno.

### 1.3 Cómo calcular cada valor sin tramos

La regla de MAME que lo explica todo:

- un `emu_timer` cambia el estado cuando el planificador lo ejecuta, al final del tramo que termina en su
  vencimiento;
- el 68000 empieza instrucciones mientras su posición esté por debajo del objetivo del tramo;
- así que una instrucción ve el cambio de un temporizador con vencimiento E si empieza en o después del ciclo
  `c(E)`, que es E convertido con el reparto de MAME: `divu_64x32(delta >> 6, periodo >> 6)` y su acarreo
  (CPU.md §5 y §8).

Con eso, cada lectura se calcula en el momento en que se hace, con funciones de la hora:

| Valor | Cálculo | Base en MAME |
|---|---|---|
| Línea del raster (0x3c0006) | `((c_frame + nhw_cyc + 1) / 768 + 240) mod 264`, + 0x100 con el ajuste de `v_counter`; el ciclo ya lo da el código nativo (`R.ileft`, desfase del microcódigo) | CPU.md «Línea del raster» |
| Activación de la IRQ1 | `29 + 202 752·k`, o un ciclo antes si algún vencimiento cae en `[c−1, c)` (`vbl_early`) | CPU.md §5 |
| IRQ2 | con AUTOLOAD_VBLANK: DPV (573 ciclos − 573 as tras VBSTART) + 2·(contador + 1); con REPEAT, cada 2·(contador + 1); con LOAD_RELATIVE, desde la escritura. En Pulstar hay una por fotograma: 0xc713 → +101 928 ciclos, 0x9420 → +75 842 | CPU.md «IRQ2» |
| TP del uPD4990A | estado = paridad de `floor((t − t0) / 122 070 312 500 000 as)`, donde t0 es la orden 8/7 de la BIOS y t es el inicio de la instrucción redondeado como arriba | `upd1990a.cpp`; CPU.md §5 |
| Respuesta del Z80 | el Z80 perezoso corre hasta la hora de la lectura; una respuesta en `z` se ve si su temporizador de retardo cero ya corrió (desde el tramo siguiente, §2) | CPU.md §8, caso 2 |
| Mandos | del número de fotograma | captura |

Hay **un solo caso que necesita saber dónde están los cortes** y no solo las horas: el muestreo de una IRQ cuando
otro vencimiento cae en el último ciclo antes de su activación, o cuando el 68000 se ha pasado. Los vencimientos que
pueden caer ahí son conocidos, y los periódicos o los que pone el propio 68000 se calculan sin simular nada:

- las líneas: múltiplos exactos de 768 ciclos, que nunca caen en `[28, 29)`;
- el TP (fórmula de arriba);
- DPV, IRQ1 e IRQ2 (arriba);
- los de retardo cero de las órdenes de sonido (los pone el 68000 y se sabe su hora);
- los del YM2610: los da el Z80 perezoso corrido hasta la activación;
- el cuanto perfecto (§2).

Se calcula **una vez por IRQ** (1-2 por fotograma) en vez de 566 tramos.

**Hipótesis H1, que hay que demostrar en el paso 1 del plan.** La posición del 68000 depende de los tramos solo
por cuatro cosas:

- (a) el muestreo de las IRQ con un vencimiento en el último ciclo;
- (b) la visibilidad de las respuestas del Z80;
- (c) la visibilidad del TP;
- (d) la hora base de las escrituras del latch (§2).

El acarreo `21 d + f` de la posición (CPU.md §8, `win_run`) solo cambia el resultado en esos casos. H1 no se da por
buena por razonarla: se comprueba con el oráculo del paso 1.

## 2. 68000 ↔ Z80 y sonido

Lo que hay que conservar (CPU.md §8 y «NMI del Z80»):

1. **El orden de las órdenes frente al Z80.** Una escritura del latch es un `synchronize()` a la `time()` del
   68000, es decir, a la **base del tramo** en que escribe. La lectura del puerto 0 del Z80 va a la hora local
   del Z80. El `input_merger` de la NMI recibe los dos `in_w` por orden de hora.
2. **Las respuestas** (`out ($0C)`): el 68000 las ve desde el tramo siguiente, y un `out` que acaba pasado el
   tramo corta el siguiente tramo del 68000 (caso 2).
3. **El cuanto perfecto** de 50 µs tras cada orden (`perfect_quantum`): tramos de 5·10¹¹ as.
4. **Los temporizadores del YM2610** (registro 0x27): cortan tramos (caso 3) y fijan la fase de la IRQ del Z80.

El diseño (`nsched`, que sustituye a `neo_sched.c`):

- **Base del tramo bajo demanda.** `slice_base(t)` es el último vencimiento ≤ t de la lista de §1.3, más los cortes
  de retardo cero y de las respuestas. Fuera del cuanto perfecto, el resultado no depende de nada más. Solo se pide
  en cada escritura del latch (unas 44 cada 60 fotogramas en partida, PERFORMANCE «De dónde vienen las llamadas a
  `head`») y en cada lectura de la respuesta.
- **El Z80 sigue siendo perezoso, como hoy** (`sched_lazy`). Corre de una vez hasta:
  - cada escritura del latch, con su hora base;
  - cada lectura de la respuesta;
  - cada activación de IRQ, para conocer los vencimientos del YM cerca de ella (§1.3);
  - el fin del fotograma.

  Los sucesos que le llegan del 68000 (latch, NMI por el merger) ya entran por hora en `snd_cpu` (`mg_in`,
  `sched_z80_sync`); lo único que cambia es quién da la hora: `nsched` en lugar del planificador. El reparto de la
  ventana perezosa en tramos (`flush`, rehacer con aborto) solo hace falta si el Z80 aborta y algo del 68000 lo
  puede ver antes del fin de la ventana. En partida no hay lecturas de la respuesta, así que es la BIOS (arranque y
  0xC11FC0 en el attract).
- **Cuanto perfecto: tramo a tramo solo cuando importa.** Dentro de los 50 µs (unos 600 ciclos del 68000), la
  simulación exacta por tramos se queda (el código de `slice`) solo si en esa ventana hay una lectura de la
  respuesta, una activación de IRQ o una orden más. Si no, la única hora que cuenta es la base de la escritura, que
  es anterior al cuanto.
- **Muestras.** El YM2610 (ymfm traducido, ADPCM en la RSP) no cambia: sus muestras dependen solo de las
  escrituras del Z80 con su hora Z80, que siguen siendo exactas. Hoy dan 0 muestras distintas (TEST_RESULTS).

## 3. Vídeo

### 3.1 Lo que muestran las capturas

Las escrituras de `chain_game_s2` (973 IRQ, 2 583 968 escrituras de VRAM y 25 824 de paleta, por línea del haz):

- **VRAM.** El grueso (las copias del fondo de 0x9e02e y demás, unas 55 000 por línea sumadas) va de la línea 252
  a la 46. Es decir, **sigue hasta 30 filas dentro de la imagen** (la imagen son las líneas 16-239). Después hay
  escrituras sueltas en casi todas las líneas, entre 1 y 95 por línea sumadas en las 973 IRQ, y 1408 en la 239.
- **Paleta.** 7936 en la línea 240 y unas 8000 en la 241-243 (las del manejador de la IRQ1). Después, de 48 a 154
  por línea en las 66-181: el juego y el manejador de la IRQ2, que copia 8 palabras largas de 0x4015a0 o 0x401480
  a 0x4015c0 o 0x401400.
- La IRQ2 está a una distancia fija del DPV (§1.3), así que las escrituras de paleta del manejador caen en una línea
  que fija la cuenta de ciclos: la activación más la espera de la instrucción en curso, la excepción y el `movem`.

Por eso la imagen **no** se puede sacar de una sola foto de la VRAM. Hace falta la regla de MAME: la línea L se
dibuja al empezar la L+1, con la VRAM y la paleta de ese momento (CPU.md, «Bandas»; VIDEO.md).

### 3.2 Propuesta: VRAM viva con guarda de haz, sin registro ni deshacer

- **La VRAM es un array.** Cada escritura se guarda en el acto con su `vram_offset` y su módulo. Lo mismo la
  paleta. Así las lecturas de 0x4880 y la foto del fotograma siguiente salen de ahí. Desaparecen `nhw_vram_data_w`
  con registro, `nhw_frame_state` (copia y deshacer, 2,6 ms) y el reparto `wsplit`.
- **Guarda de haz** para las escrituras de las líneas visibles. Con la línea del ciclo (`(c+1)/768`, gratis con la
  cuenta de ciclos), una escritura en la línea L ≥ 17:
  - si el valor no cambia, no hace nada (las copias del fondo reescriben mucho lo mismo: **hay que medirlo**,
    paso 4);
  - si la palabra no la lee ninguna fila ya dibujada (`< L − 16`), se aplica sin más. Es el caso de SCB1 o SCB2-4 de
    un sprite cuyo tramo vertical del fotograma empieza en o después de la fila L−16, la parte del mapa fix de filas
    posteriores, y las paletas que no usa ninguna fila anterior;
  - si no, antes de aplicarla se arman las filas que faltan hasta la L−17 con el estado de ese momento (`band_split`
    de hoy, que ya está comprobado). El resto de la imagen se arma al final del fotograma con el estado final.
- **Las líneas de un sprite.** Para saber qué filas lee una palabra sin recorrer la lista, hace falta el tramo
  vertical de cada sprite en este fotograma (SCB3 y y del encadenado, `parse_scb3` de `lspc.c`). Se recalcula
  solo al cambiar SCB3. El modo y SCB3 a mitad de imagen ya los trata el camino de sprites (PERFORMANCE «Paso 5»).
- **Alternativa B**, si la medida del paso 4 da muchas bandas: armar la imagen **desde las listas del juego** (los
  objetos del 68000 antes de copiarlos a la VRAM). Se descarta de entrada: habría que traducir el formato de esas
  listas y las rutinas de copia, y cualquier diferencia con la VRAM real sería lógica nueva sin captura que la
  respalde.

## 4. Presupuesto estimado (frente a 16,9 ms)

Medidas de partida: fase 1 de `chain_play_s1` en ares (PERFORMANCE «Paso 5» y el muestreo de PC de «medida de la
fase 1»), AUDIO.md P5 y P6, y NEXT_STEPS 2 (RSP+RDP de KOF98). Las estimaciones son de diseño y se miden en el
paso 5 del plan; no son resultados.

| Subsistema | Hoy (ms) | Estimado (ms) | Base |
|---|---|---|---|
| 68000 nativo (`nf_*`, accesos `nat_*_bus_c`) | 6,0 | 5,5 | Muestreo de PC. Baja un poco al quitar `rearm` y `acc_take` por acceso, que solo existían para el planificador |
| Copias de VRAM a mano (`nh_vrun`) | 4,5 | 0,6 | 2650 escrituras por fotograma. Con almacenamiento directo y la guarda, unos 20 ciclos de la N64 cada una (estimado; el `nat_w16_bus` actual son 146) |
| Planificador (`head`, `slice`, temporizadores) | ~7,3 (después del corte 3) | 0,2 | 1-2 cálculos de IRQ y unas 2 bases de latch por fotograma |
| Z80 (089-m1 recompilado con el salto del bucle) | 1,3 | 1,3 | AUDIO P4 y P5: mismo trabajo, menos llamadas |
| YM2610 en la CPU | 1,8 | 1,8 | Medida de la fase 1 |
| `nhw` aparte (paleta, E/S, fotograma) | ~1,3 | 0,5 | Sin `nhw_frame_state` |
| Vídeo: armado de sprites y fix | 5,9 | 5,0-6,0 | `lspc` sin `wsplit` ni registro; más las bandas que pida la guarda (sin medir) |
| Vídeo: copia de VRAM y deshacer | 2,6 | 0 | Ya no hay foto que copiar |
| Vídeo: dibujo y color | 0,75 | 0,75 | Igual |
| Entrega de audio | 0,22 | 0,22 | Igual |
| **CPU total** | **31,1** | **≈ 15,7-16,9** | **Sin margen.** Con `MAX_SKIP=1`, el vídeo de una imagen de cada dos sale de la cuenta en los fotogramas saltados |
| RSP: ADPCM-A/B | 3,24 | 3,24 | AUDIO P6 |
| RSP+RDP: rectángulos y color | ~6,9 (KOF98) | ~7 | NEXT_STEPS 2; en paralelo con la CPU, no se suma |

Conclusión: quitar el planificador y el registro no basta por sí solo con seguridad. Lo que queda grande es el armado
de sprites (`lspc_build_path`, 4,9 ms en el muestreo) y el 68000 traducido, con el relleno de icache en un 40 %
(PERFORMANCE, clases). Las dos cosas siguen siendo del layout de F4 y del armado del carril B.

## 5. Plan de migración (cada paso comprobable con lo que ya hay)

Cada paso queda en un commit con su comprobación, en el host y luego en ares. El árbol actual se conserva como
**oráculo**, porque está validado contra MAME.

| Paso | Qué | Comprobación | Herramientas a adaptar |
|---|---|---|---|
| 0 | Medidas sin cambiar nada: por captura, cuántas veces caería cada caso de §1.3 (vencimiento en el último ciclo de una IRQ, IRQ dentro de un cuanto perfecto, respuesta del Z80 abortada y vista, escrituras de VRAM visibles que cambian valor y afectan a filas ya dibujadas) | Cuentas en las 15 capturas | `nathost` con `-DNSCHED_STATS` (como `SCHED_STATS`) |
| 1 | `nsched` (base bajo demanda, muestreo de IRQ, TP) **al lado** de `neo_sched.c`. En cada consulta compara su respuesta con la del planificador real | Modo oráculo `-DNSCHED_ORACLE` en `check_native.sh` sobre las 15 capturas: 0 diferencias. Además, fases del TP y del YM al azar (`NSCHED_FUZZ`, como `NAT_HAND_FUZZ`) para los casos que las capturas no tienen | `check_native.sh` (variable `NATIVE_SCHED_CFLAGS`, ya existe) y `neo_sched.c` con ganchos de consulta |
| 2 | El 68000 nativo con `nsched` y sin `slice` (el Z80 todavía por la ventana perezosa actual) | `check_native.sh` en las 15: EQUAL BY FRAME y `regs_bad 0` | `framediff.py`: se queda la RAM por IRQ1 con pila; los ciclos de cada acceso de E/S pasan a informativos (opción `--no-access-cycles`) |
| 3 | El Z80 conducido por `nsched` (§2): sin tramos, cuanto perfecto solo cuando importa | Las 15 EQUAL BY FRAME; `NATHOST_IO_LOG` de `chain_play_s2` contra `probe_z80io` (47 363 accesos); `NATHOST_SND_DUMP` con `wav_check.py` y `pulstar_wav_window.py` (attract y `play_s2`: 0 muestras distintas); `chain_game_s5` también con `NATIVE_Z80_INTERP=1` | `hwsnd.c`: `sched_zero_time` y `sched_z80_sync` desde `nsched` |
| 4 | VRAM viva con guarda de haz (§3.2), sin registro ni deshacer | En el host: imagen nueva contra la de `lspc` + registro de hoy **en todos los fotogramas** de las 15 capturas (CRC por fotograma). VRAM y paleta contra `vidirq.bin` en cada IRQ1. En ares: `chain_boot_vid` 283/283 y `chain_boot_vid2` 5/5 contra MAME, y `chain_play_s1` con `KOF_PIC_CRC_ALL=1` contra los 24 385 CRC de `bandB_after` | `nathost` enlazando `lspc.c` (hoy no lo enlaza, PERFORMANCE «Paso 5»); `kof_main.c` `band_build` |
| 5 | La N64: `kof_main.c` sin `nhw` por tramos | `make test-native-ares` y `pulstar-native-check.z64` con `chain_play_s1` (todo a 0 y latch 4176/4176); la fase 1 con `tools/test_pulstar_ares.py replay` y la tabla de §4 medida | `nat_nhw.c`, `nhw.h` y `test_pulstar_ares.py` |
| 6 | Quitar `neo_sched.c` de la build de Pulstar (se queda para el oráculo del host y para KOF98) y actualizar CPU, VIDEO, PERFORMANCE y TEST_RESULTS | Lo de los pasos 2-5 otra vez | `Makefile` |

## 6. Riesgos y lo que no cubren las capturas

- **H1 (§1.3) puede ser falsa.** Si el oráculo del paso 1 encuentra una diferencia que no está en los casos (a)-(d),
  `nsched` tiene que incorporar ese corte. Si eso pasa a menudo, el ahorro baja.
- **Casos raros sin captura** (los cubre solo el fuzz del paso 1, contra el planificador de hoy, que tampoco tiene
  captura para ellos):
  - un vencimiento del YM o del TP en el último ciclo antes de la IRQ2 en las fases 6-9 y el final, que no tienen
    captura;
  - una IRQ dentro del cuanto perfecto;
  - el caso 1 y el caso 3 de CPU.md §8, que no salieron en ninguna captura medida.
- **La pila en la RAM por fotograma.** Obliga a conservar el ciclo exacto del 68000 y sus registros en cada IRQ
  (d7 de 0xC966). Si el usuario aceptara comparar sin la pila muerta (`framediff.py --stack`), se podría relajar,
  pero eso es una decisión suya, no del diseño.
- **Coste de la guarda de haz.** No está medido cuántas escrituras visibles cambian valor y caen sobre filas ya
  dibujadas. Si son muchas, las bandas se comen el ahorro del vídeo (paso 0).
- **Imágenes contra MAME.** Solo hay imágenes de MAME de unos pocos fotogramas (`frames_video` de cada captura y
  `chain_boot_vid`/`vid2`); en lo demás, la referencia es el renderizador de hoy (paso 4).
- **La BIOS en el arranque y el attract.** Es el único código que lee la respuesta del Z80 y el TP en bucle; ahí
  `nsched` corre muchas consultas por fotograma (hasta unas 2800 lecturas en 0xC11D9C). Es correcto, pero el
  arranque puede ir más lento.
- **El reinicio por watchdog** (fotograma 291 de `chain_boot`) depende de la condición del trozo de CPU.md §5
  (+1 622 014 ciclos). Sigue pendiente y no cambia aquí.
- **PAL.** El bit 3 de 0x3c0006 es 0 en MAME (NTSC). Las ramas con `#$3e0`, `#$b247` y `#$853f` no se ejecutan en
  ninguna captura y no se pueden comprobar.
- **`chain_easy_s2`** (LEVEL 1) está copiada en `build/cap/` y entra en todas las comprobaciones del plan. Todavía
  no se ha pasado por `check_native` con el código de hoy.

## 7. Resultados

### Paso 0: bandas de la guarda de haz (`NATIVE_BANDS=1`, `tools/recomp/nat_bands.c`)

Cota superior: cuenta el alto vertical del sprite sin reducir. Los fotogramas se cuentan desde el encendido, así que
en las capturas de ventana incluyen lo de antes de la ventana.

| Captura | Fotogramas | Con banda | Bandas | Media por fotograma | Fotogramas con más de 32 |
|---|---|---|---|---|---|
| chain_play_s1 | 24 385 | 4204 | 9905 | 0,41 | 43 |
| chain_game_s2 | 41 389 | 8055 | 16 345 | 0,39 | 32 |
| chain_game_s3 | 67 539 | 12 393 | 22 865 | 0,34 | 33 |
| chain_game_s4 | 89 744 | 15 614 | 29 169 | 0,33 | 34 |
| chain_game_s5 | 108 345 | 18 630 | 33 665 | 0,31 | 35 |
| chain_attract | 20 098 | 2515 | 8518 | 0,42 | 63 |
| chain_irq2 | 16 161 | 4454 | 12 233 | 0,76 | 67 |

- La mayoría de los fotogramas con banda tienen 1 o 2.
- El máximo, 222, es el fotograma 278 de la BIOS (la prueba de VRAM).
- En chain_game_s5, de las escrituras en líneas visibles, 77 M no cambian el valor, 39 M lo cambian y solo 0,30 M de
  esas piden banda.
- Falta medir cuánto cuesta una banda (paso 4, en ares).

### Paso 1: oráculo de `nsched` (`NATIVE_SCHED_CFLAGS=-DNSCHED_ORACLE`, `src/neo/neo_sched.c`)

Qué hace:

- Calcula la posición del 68000 cuando vencen la IRQ1 y la IRQ2.
- Parte solo de la línea anterior (base = posición = inicio de la línea) y repite las reglas de
  `slice_target`/`slice_68k`/`execute_timers`.
- Usa como entradas:
  - los temporizadores que dependen solo de la hora: líneas, IRQ1, DPV, el flujo de sonido (`stream`) y los del uPD4990A;
  - los sucesos grabados como datos: abortos y cuantos perfectos del 68000, temporizadores de retardo cero,
    vencimientos del YM2610 y de la IRQ2, y las ejecuciones del Z80 que abortan.

Resultado en las 15 capturas, con `regs_bad 0` en todas: **0 diferencias**.

| Interrupción | Consultas | Diferencias | Casos fuera del ciclo inmediato |
|---|---|---|---|
| IRQ1 | 452 359 | 0 | 307 |
| IRQ2 | 58 722 | 0 | 1019 |

Los casos fuera del ciclo inmediato incluyen `vbl_early` y los cortes del TP.

Lo que el oráculo todavía no cubre:

- La decisión de armar la IRQ2: el estado de control lo toma del planificador.
- La visibilidad de la respuesta del Z80 en las lecturas de la BIOS.
- El fuzz de fases del TP y del YM.

Estas tres van en el paso 2, cuando `nsched` tenga que dar esos valores por su cuenta.

### Paso 2: `nsched` sin tramos (`NATIVE_NSCHED=1`, `src/neo/nsched.c`)

`nsched` toma de `ns_pos` dos cosas:

- la base que alcanzan los tramos con el 68000 en p;
- la posición del 68000 en IRQ1 e IRQ2.

A `ns_pos` se le pasan también los temporizadores que aún esperan en la cola: los de retardo cero, la IRQ2 y sus repeticiones, la IRQ2 que armaría la próxima recarga DPV y el siguiente del YM2610. Sin ellos, la IRQ2 de `chain_best` en 4612710501 llegaba tarde.

Se corrigió también un error que el oráculo del paso 1 compartía: con T al principio de una línea, `ns_pos` tomaba esa línea en vez de la anterior.

| Comprobación | Resultado |
|---|---|
| Las 15 capturas (Z80 recompilado) | EQUAL BY FRAME, `regs_bad` 0, `undecided` 0, errores 0 |
| `NATHOST_IO_LOG` de `chain_play_s2` y `chain_attract` | Idéntico byte a byte al del planificador con tramos (47 363 y 183 400 accesos) |
| `NATHOST_SND_DUMP` de `chain_play_s2` y `chain_attract` | Idéntico byte a byte al del planificador con tramos |

El planificador con tramos ya era igual a MAME en estas tres comprobaciones (TEST_RESULTS), así que `nsched` también lo es.

**Pendiente:** `chain_game_s5` con `NATIVE_Z80_INTERP=1` (el intérprete de `hwz80.c`) falla con `nsched`. El planificador con tramos da `regs_bad` 0 en esa misma captura.

- La E/S del Z80 diverge ya en el arranque, en el acceso 667. Ahí la lectura del puerto 6 llega 43 ciclos Z80 antes, justo después de que se escribe `0x27` en el registro de modo del YM.
- En `nsched` las ejecuciones del Z80 se parten en sitios distintos que con los tramos, y el intérprete es sensible a eso. Falta ver por qué.

### Paso 4: VRAM viva con guarda de haz (`NHW_LIVE`, `KOF_LIVE=1`)

**Host.** `nathost` enlaza `lspc.c` (`NATIVE_PICS`, `tools/recomp/nat_pics.c`) y arma cada imagen como `kof_main.c`. Hace un CRC de los pens por fotograma y colorea las imágenes que tiene MAME (`tools/pics_mame.py`).

- Camino actual, con `NATIVE_NSCHED=1`: `chain_boot_vid` da 283/283 iguales a MAME y `chain_boot_vid2` 5/5.
- Para igualarlo hubo que copiar tres cosas de `kof_main.c`:
  - el contador de auto-animación del final del fotograma;
  - una banda por fuente del fix;
  - el *clamp* de s y t del RDP.

**`nhw.c` con `NHW_LIVE`.** No hay registro de VRAM ni deshacer.

- Cada escritura se aplica en el acto.
- Una escritura en una línea visible que cambia la palabra pasa por `nhw_live_vram`, que es la guarda: si una línea ya dibujada por MAME (`nhw_live_rows+16 .. L-1`) lee la palabra, `nhw_band` arma antes esas filas.
- El registro queda solo para:
  - las entradas de paleta, latch y modo;
  - las escrituras de SCB3 en líneas visibles, con su valor anterior. Así `lspc` aplica la regla de MAME: la lista de L-16 sin la escritura y su dibujo con ella.
- Las entradas llevan ya la línea (`NHW_LOG_STAMP`).

**Casos que no estaban en el paso 0** (`nat_bands.c` los contaba de menos):
- **Sprite 0:** rellena la cola de la lista de cada línea (`lspc.c` `extra_items`), así que cualquier palabra suya afecta a todas las líneas.
- **Historia de SCB3:** las líneas de la ventana se parsearon con valores de SCB3 escritos después. Si el recorrido de la cadena toca un SCB3 registrado desde la línea `nhw_live_rows+16`, la guarda lo trata como leído (`live_d3`).

**Comprobación en las 15 capturas** (`NATIVE_PICS_LIVE=1 NATIVE_NSCHED=1`): el CRC de cada fotograma es igual al del camino actual. Son 450 456 fotogramas y 0 diferencias, con `regs_bad` 0. Bandas por captura:

| Captura | Fotogramas | Bandas |
|---|---|---|
| chain_play_s1 | 24 385 | 8570 |
| chain_game_s5 | 108 345 | 31 342 |
| chain_attract | 20 098 | 7646 |
| chain_irq2 | 16 161 | 11 101 |
| chain_boot_vid | 1008 | 1302 (283/283 iguales a MAME) |

**Paso 4, en la N64 (`KOF_LIVE=1`).** `kof_main.c` toma las bandas de la guarda (`live_band`); con el registro lleno, `live_split` construye y colorea las filas ya dibujadas y `nhw.c` descarta sus entradas de VRAM y paleta. Antes de la primera línea, las entradas de paleta pasan a `snap_pal` (todas se ven desde la fila 0). Cada banda solo manda los registros de sus filas, porque si no la 128 desborda los 8192 registros. En ares: `chain_boot_vid` 283/283 y `chain_boot_vid2` 5/5 contra MAME, con `lost` 0 y todo a 0. `chain_play_s1` con `KOF_PIC_CRC_ALL=1` frente a `bandB_after`: 24 385 CRC, de los que solo cambian la 3042 y la 22937. En las dos el CRC nuevo es el RGB del host (`lspc` y la regla de líneas de MAME), así que la que estaba mal era la pasada antigua. En el host, las 15 capturas con `NATHOST_PICS_WMAX=8192` dan 0 perdidos y 0 diferencias.

**Paso 4, la ROM (`KOF_LIVE=1 KOF_NSCHED=1`; `KOF_NSCHED=1` enlaza `src/neo/nsched.c` en lugar de `neo_sched.c`).** Se regeneró con `HOT_MIN=0.05 HOT=1 tools/gen_native.sh` (con el umbral por defecto, 0,005, quedan 833 residentes y no cabe la caché de sprites). Quedan 1131 funciones, 420 residentes y 517 grupos. Después se sacaron los órdenes con `NATHOST_OVLSEQ` de las 13 capturas, se corrió `ovl_place.py` (8261 cargas, como mucho 8 en una interrupción) y se volvió a generar: 517 de 517 grupos colocados. En ares, `chain_play_s1` da todo a 0: `cycles_bad`, `ram_bad`, `vram_bad`, `palette_bad`, `latch_bad`, `io_bad` y `lost`, con latch 4176.

Fase 1 con `KOF_FULL_RATE=1` (réplica de `chain_play_s1`, 360 ventanas de 60, medianas por ventana, en µs):

| parte | mediana | mín. | máx. |
|---|---|---|---|
| fotograma | 51 963 | 38 152 | 128 497 |
| `cpu68k` | 44 987 | 36 154 | 101 763 |
| `nhw` | 31 803 | 30 619 | 32 098 |
| vídeo en la CPU | 5756 | 1502 | 26 179 |

El máximo de un fotograma es de 1 394 378 µs. La referencia es 31 146 (PERFORMANCE.md, paso 5).

Para separar cada parte, en los fotogramas 2401-6000 (medianas de fotograma/`nhw`/vídeo):

| ROM | fotograma | `nhw` | vídeo |
|---|---|---|---|
| fuente de a767159 | 28 598 | 9145 | 8700 |
| solo `KOF_LIVE` | 29 350 | 11 263 | 5390 |
| solo `KOF_NSCHED` | 50 281 | 31 773 | 8368 |

La VRAM viva le quita 3,3 ms al vídeo y le añade 2,1 a `nhw` (la guarda). Lo caro es `nsched` en la N64, con 22,6 ms más de `nhw` en cada fotograma; está pendiente de estudiar.

## 8. Método híbrido: el 68000 recompilado y un renderizador nativo sin LSPC

Lo decidió el usuario después del paso 4. Se mantiene la lógica del 68000 recompilada, con nhw, nsched y el sonido como están. Desaparece la emulación del vídeo de la Neo Geo: el registro de VRAM de nhw, la guarda, las bandas y `lspc_build_path`. El modelo es el del port de Metal Slug X64 (`/home/user/metal-slug-X64/docs/ESQUEMA_PORT_N64.md` §A-B y `RDP_IMPLEMENTATION.md`): páginas CI4 con TLUT y dibujo directo con el RDP.

### 8.1 Lo que queda del hardware
- **VRAM y paleta planas.** `nhw_vram_data_w` escribe en `NEO.vram` y nada más; tampoco se apunta la línea. `nhw_pal_w` escribe en `NEO.pal` y marca el banco de 16 colores modificado (`dirty_pal`, ya existe). El latch (banco de paleta, sombra, fuente del fix) y el modo de autoanimación quedan como registros.
- **La E/S que observa el 68000 no cambia.** Esto incluye la línea del haz (`REG_LSPCMODE`), las IRQ y el contador de autoanimación. Por eso las 15 capturas deben seguir dando EQUAL en la RAM, y se comprueba con `check_native.sh` (`NATIVE_FLAT=1`, sin registro de vídeo).

### 8.2 Un renderizador por fotograma
Al final de cada fotograma (`frame_end`, después de IRQ1) se hace una sola pasada sobre la VRAM y la paleta tal como están:
1. **SCB.** Se recorren los 381 sprites de la lista activa en el orden de dibujo de MAME. Para cada cadena (bit «sticky» de SCB3) se calculan la posición Y, el alto, el zoom vertical (SCB2 y la tabla 000-lo) y el horizontal. Es la misma aritmética que `parse_scb3` y `build_sprites`, traducidas de la rutina de MAME, pero sin bucle por línea.
2. **Teselas.** Cada tesela de 16×16 (SCB1: código, paleta, volteos y autoanimación) se dibuja con el RDP, en una o varias piezas:
   - **Zoom horizontal.** La tabla de columnas (`lspc_zx_pieces`, ya exacta) da las piezas de columnas contiguas; cada una es un `TEXTURE_RECTANGLE` con `dsdx` = ±1.
   - **Zoom vertical.** Lo dan las líneas que selecciona 000-lo. Cada tramo de líneas con paso constante es un rectángulo con su `dtdy`; esos tramos ya los calcula `lspc_zrun_row`, que la RSP lee hoy.
3. **Texturas.** El sprite se lee de la caché actual de C-ROM en RDRAM (`spr_cache`, bloques de teselas 4 bpp). Hoy se cargan en TMEM como índices con TLUT de pens, que después colorea la CPU (`band_colour`). Con este método:
   - se carga como **CI4 con la paleta real en la TLUT** (RGBA5551 desde `NEO.pal`, con la conversión de `colour_rgba` y el banco y la sombra del latch);
   - se dibuja directamente en el framebuffer RGBA16. No hace falta la superficie de pens ni el pase de color de la CPU (`band_colour`).
   - Las paletas de un fotograma se suben una vez: las 256 que use, en bloques de 16 entradas de TLUT. Como en MS-X64, la última paleta cargada se recuerda.
4. **Fix.** La capa de 40×32 celdas de 8×8 (S-ROM 4 bpp, que ya está en RDRAM como `fix_tiles`) va encima, con la misma técnica. Las celdas vacías no se dibujan (`blank`).
5. **Fondo.** Se rellena con la paleta 4095, como hace MAME.

### 8.3 Exactitud
La referencia sigue siendo `lspc` en el host (`nat_pics`), que es exacto frente a MAME: 283/283 y 5/5. Antes de programar en la N64:
- **Modelo en el host.** `nat_pics` dibujará el fotograma de una pasada (`NAT_PICS_FLAT`) a partir de la VRAM y la paleta del final del fotograma anterior. Es lo que MAME muestra si no hay escrituras a media imagen. Se compara con la imagen exacta en las 15 capturas y se cuenta en cuántos fotogramas difiere y por qué (escrituras durante el dibujo, el límite de 96 sprites por línea, la paleta a media imagen).
- **Condición.** El CRC debe coincidir en `chain_boot_vid` y `chain_play_s1`. Si alguna captura necesita cambios a media imagen, se tratan solo para esos fotogramas: el renderizador parte la imagen en franjas en las líneas de esas escrituras, con un registro mínimo (línea, dirección y valor) solo de las escrituras visibles. Se mide su coste.
- **Límite de 96 sprites por línea.** Si el modelo muestra fotogramas que lo alcanzan, el renderizador recorta por línea las piezas que sobran, igual que `parse_scb3`.

### 8.4 Coste esperado y lo que no se resuelve
Medido en la fase 1, fotogramas 2401-6000, solo con `KOF_LIVE`: fotograma 29,4 ms, `cpu68k` 23,5 (con `nhw` 11,3) y vídeo en la CPU 5,4.
- Este método quita el vídeo de la CPU salvo el recorrido de la SCB (estimado en 1-2 ms) y la parte de vídeo de `nhw`. No baja de 16,9 ms por sí solo: el 68000 y el sonido (unos 12 + 9 ms) siguen ahí.
- **Siguiente paso.** Cuando la imagen sea exacta, un perfil con ares-cprof dirá qué queda en `cpu68k` y `nhw`. Las cifras se apuntarán en §7.
- **nsched.** El arreglo de `ns_pos` (commit 4a8ceb6) busca el primer suceso por búsqueda binaria en lugar de recorrer todo el anillo. La medida en ares está pendiente.

### 8.5 Medida del modelo de una pasada (host, `NAT_PICS_FLAT=1`)
El modelo dibuja cada fotograma con el estado del comienzo de la imagen (las entradas anteriores a la línea 16) y lo compara con la imagen exacta, las dos coloreadas. Fotogramas distintos:

| captura | distintos | % |
|---|---|---|
| `boot_vid` / `boot_vid2` | 24 / 1008 | 2,4 |
| `play_s1` | 1279 / 24 385 | 5,2 |
| `play_s2` | 279 / 4998 | 5,6 |
| `2p` | 817 / 9598 | 8,5 |
| `attract` | 1931 / 20 098 | 9,6 |
| `irq2` | 1188 / 16 161 | 7,4 |
| `best` | 1276 / 26 498 | 4,8 |
| `easy_s2` | 5908 / 34 263 | 17 |
| `game_s2` | 9028 / 41 389 | 22 |
| `game_s3` | 22 920 / 67 539 | 34 |
| `game_s4` | 23 614 / 89 744 | 26 |
| `game_s5` | 28 375 / 108 345 | 26 |
| `boot` | 566 / 2998 | 19 |
| `warm` | 799 / 2998 | 27 |

En `play_s1`, de los 1279: 1231 escriben VRAM y además latch o modo desde la línea 16, 27 escriben VRAM, paleta y latch o modo, 8 solo VRAM, 7 solo paleta y 2 solo latch o modo. Los cambios a media imagen no son raros: el renderizador de una pasada tiene que partir la imagen en franjas en esos fotogramas, que en las fases de juego son entre un cuarto y un tercio. Cada franja se dibuja con el recorrido de la SCB y el estado de su primera línea. Falta averiguar qué escrituras son (región de VRAM y efecto) antes de fijar cómo se parte.

### 8.6 Franjas de la guarda con una pasada cada una (host)
Prueba: la guarda del paso 4 decide las franjas y cada franja se dibuja en una pasada con la VRAM tal como está, sin aplicar las entradas de SCB3 (`NAT_PICS_FLAT=1` con `NATIVE_PICS_LIVE=1`). Resultado:
- `boot_vid`: 283/283 iguales a MAME y 0 diferencias con la referencia.
- `play_s1`: 5 fotogramas distintos de 24 385 (2400, 2856, 3042, 20779 y 20785).

La guarda sirve, pero hace falta algo más. Al dibujar, la SCB3 se lee dos veces: en el análisis de la línea (si el sprite entra, y la cadena) y en el dibujo (la Y del sprite). Una escritura de SCB3 en la línea L la ve el dibujo de L, pero el análisis solo a partir de L + 1. La fila de L lleva entonces la pertenencia vieja con la Y nueva.

Partir la franja en L + 1 en lugar de L, sin registro, da peor resultado (frame 128 y 12 fotogramas de `play_s1`). Por eso el renderizador necesita dos vistas en la fila del borde: la pertenencia con las palabras de SCB3 de antes de esa línea, guardadas como (dirección, valor anterior) solo para la línea en curso, y el dibujo con la VRAM actual. Es lo siguiente que hay que probar en el host antes de programar el renderizador del RDP.

### 8.7 Las dos vistas en el host: 0 diferencias
En cada franja de la guarda (`NAT_PICS_FLAT=1` con `NATIVE_PICS_LIVE=1`, `nat_pics.c` `live_rows`), las escrituras de SCB3 que quedan apuntadas la parten así:
- las filas de antes de la línea L de una escritura se dibujan en una pasada con las palabras anteriores (las entradas de L en adelante, deshechas);
- la fila de L se dibuja con la pertenencia anterior y el dibujo con las escrituras de esa línea, que es lo único que lleva registro;
- las filas siguientes, en otra pasada con la VRAM tal como está.

No hay más entradas de VRAM. Resultado con el registro de 8192 y nsched: las 15 capturas dan EQUAL BY FRAME, 0 diferencias de imagen frente a la referencia y 0 perdidos. Contra MAME, `boot_vid` da 283/283 y `boot_vid2` 5/5.

**Colores.** El RDP con CI4 y TLUT da RGBA5551, y la imagen de la N64 se compara con un CRC de RGB de 8 bits por canal (la `palette_lut` de MAME, en un framebuffer de 32 bits). Con una TLUT de 16 bits ese CRC no puede coincidir. El color se queda como está: pens y la pasada de la CPU (`band_colour`), que en la fase 1 cuestan 0,24 ms (`KOF VIDEO colour`). Lo que pesa es la construcción (unos 6 ms) y el registro. El renderizador por franjas usa el recorrido de una pasada de `lspc.c` (el camino de sprites, traducido de MAME, sin entradas de VRAM), con las dos vistas solo en la fila del borde.
