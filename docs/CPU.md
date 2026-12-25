# CPU 68000 de kof98: imagen, mapa y recompilador (fases 0-1)

Todo lo de este documento sale de los ficheros del usuario (`kof98.zip`,
`neogeo.zip`, BIOS `euro`) y de capturas de MAME 0.264 hechas con los scripts
de `tools/mame/`. Los datos derivados (imagen, volcados, trazas, C generado)
viven en `build/` y nunca entran en git.

## 1. Imagen del programa

`tools/kof98_program.py` reconstruye sin MAME la región `:cslot1:maincpu`
(6 MB, orden de bytes del 68000) a partir de `242-p1.p1` y `242-p2.sp2`:

| Imagen | Origen | CPU |
|---|---|---|
| 0x000000-0x0fffff | p1 descifrado (1 MB de los 2 MB del fichero) | 0x000000 fijo |
| 0x100000-0x4fffff | p2 | ventana 0x200000, bancos 0-3 |
| 0x500000-0x5fffff | copia de 0x400000-0x4fffff (resto de MAME) | banco 4 |

Los dos ficheros están en palabras con los bytes intercambiados (MAME los
carga con `ROM_LOAD16_WORD_SWAP`). La BIOS `sp-s2.sp1` también: la vista de la
CPU de 0xc00000-0xc1ffff es el fichero con las palabras intercambiadas
(comprobado contra el volcado de MAME), con espejo hasta 0xcfffff.

**Prueba:** `kof98_program.py --check` compara con el volcado de MAME
(`tools/mame/dump_program.lua`): idéntico byte a byte (6 291 456 bytes,
SHA-256 `4fc1d0d9…60cb`). La vista de la CPU de 0x000000-0x0fffff es idéntica
a la imagen salvo 0x000000-0x00007f mientras están mapeados los vectores de la
BIOS.

### Cómo se dedujo el descifrado de p1

Sin usar el código fuente de MAME: para cada palabra de 16 bits del volcado
descifrado (dirección `a`) se listaron las posiciones de p1 (en su página de
0x200 bytes, en la mitad baja `L` = p1[0x000000…] y en la alta `H` =
p1[0x100000…]) que contienen ese mismo valor, y se intersecaron esos
conjuntos página a página. Las páginas se agrupan solas en rangos donde la
intersección queda con un único candidato por posición:

* 0x000000-0x0007ff: identidad (comprobado: iguales byte a byte).
* 0x000800-0x07ffff, 0x080000-0x0bffff y 0x0c0000-0x0fffff: una permutación
  fija por página, sin ninguna ambigüedad (1020, 512 y 512 páginas).

La permutación, para la palabra en `página + mitad + fila + w` (mitad 0 o
0x100, fila 0x00-0xf0 de 16 bytes, `w` 0-0xe):

| w | 0 | 2 | 4 | 6 | 8 | a | c | e |
|---|---|---|---|---|---|---|---|---|
| origen | L+0 | H+0 | L+4 | H+4 | H+a | L+a | H+e | L+e |

con la mitad de origen igual a la de destino en las palabras 0 y 2 de la fila
0, y en las palabras `L` del rango 0x080000-0x0bffff; en el resto, la mitad
contraria. Del fichero p1 la CPU solo ve la mitad de las palabras; el resto
no aparece en el volcado. La regla reproduce el volcado entero, así que no
queda nada sin deducir.

### Banco de p2 (0x200000-0x2fffff)

Sondeo en MAME (`tools/mame/probe_bank.lua`): escribir `v` en 0x2ffffe mapea
la región 0x100000·(1+v) para v = 0-3, la 0x500000 (copia) para 4 y la
0x100000 para 5-7. En el fotograma 1 la ventana muestra la región 0x300000
(banco 2). El juego escribe 0, 1 y 2 en 0x2ffffe
(`tools/mame/watch_cart_writes.lua`, 9000 fotogramas con partida).

### Protección

En 9000 fotogramas (attract, crédito, selección y combates) el juego escribe
en el puerto de protección una sola vez (fotograma 1737, al empezar la
partida), desde código construido en RAM (ver §2):
`0x00aa→0x20aaaa, 0x0055→0x205554, 0x0090→0x20aaaa`, lee el largo de
0x000100, y `0x00aa, 0x0055, 0x00f0` lo restaura. Entre ambas secuencias la
CPU lee `0x00c2, 0x00fd` en 0x000100/0x000102 (`capture_protection.lua`);
fuera de ellas, la cabecera `NEO-`. Es lo único que la protección cambia en
el espacio de la CPU que se ha observado; el banco de pruebas lo modela así
y lo comprueba contra MAME (§4).

## 2. Mapa del código

* Decodificador 68000 propio, `tools/m68k.py`: el juego completo de
  instrucciones del 68000 con sus modos de direccionamiento válidos.
  Validado contra el desensamblador de MAME 0.264 sobre todo el megabyte
  fijo (309 450 instrucciones en barrido lineal): mismas longitudes y
  mnemónicos en todas, también al marcar las ilegales (diferencias solo de
  nombre: `dbra`/`dbf` y las instrucciones de coprocesador de la línea F).
* Mapa recursivo, `tools/m68k_map.py`: semillas en los vectores del cartucho
  (IRQ1 0x00a3da, IRQ2 0x00a496, IRQ6 0x000192) y en las entradas de la
  cabecera (0x122 USER, 0x128 PLAYER_START, 0x12e DEMO_END, 0x134
  COIN_SOUND); sigue saltos directos, llamadas y caídas.
* Trazas de MAME (`tools/run_trace.sh`, `trace_pcs.lua` +
  `trace_coverage.py`): PC ejecutados por fotograma y destinos de cada JMP/JSR
  indirecto. Attract: 4000 fotogramas (mediana 1630 PC distintos por
  fotograma). Partida con combates (`tools/inputs_combat.py`): 6000
  fotogramas (mediana 2919, máximo 4057).

| Cobertura | Instrucciones |
|---|---|
| Alcanzables solo con vectores y cabecera | 766 (casi todo el juego se alcanza por saltos indirectos) |
| Alcanzables añadiendo los destinos indirectos de las trazas | 30 070 (121 002 bytes) |
| PC trazados en el ROM fijo | 22 559, de ellos en el mapa 22 554 (75,7 % de los bytes del mapa ejecutados) |
| PC trazados en la BIOS | 1 538 |
| PC trazados en RAM | 33 (código construido en 0x10fc00) |
| Sitios JMP/JSR indirectos en el mapa | 158; con destinos vistos: 120 (hasta 607 destinos en uno) |
| Código en la ventana de bancos 0x200000 | ninguno ejecutado en las trazas |

Los 5 PC trazados que el mapa no alcanza (0x0f6276-0x0f6280) son la rutina
de limpieza a la que se vuelve con un RTS sobre una dirección apilada.

Llamadas a la BIOS desde el cartucho: 0xc00438, 0xc00444, 0xc0044a,
0xc00450, 0xc0045c, 0xc00468, 0xc004c2, 0xc004c8 y 0xc200b8 (espejo).

**Código en RAM.** El juego construye código en 0x10fc00 de dos maneras:
copiando palabras desde 0x0008d0 hasta el RTS (rutina 0x0008bc) y
decodificando palabras desde 0x0f6330 con `ROL.W #2` hasta la primera
palabra cero (rutina 0x0f6282, la de la comprobación de protección).
También copia 0x829 palabras a 0x100000 y salta allí (`JSR $100000`):
desde 0x000924 (rutina 0x000824) o desde 0x0f6304 (rutina 0x0f6204). En la
captura chain_live corre en los fotogramas 5900-6000 del attract.
`recomp68k.py` genera esas cuatro variantes con las mismas
transformaciones. Solo las ejecuta si la RAM contiene exactamente esos
bytes. Las entradas de cada variante son su inicio y los destinos de los
saltos indirectos de las trazas que salen de una instrucción de la propia
variante. La de 0x100000 salta así a sus estados (`JSR (A0)` en 0x1007aa).
Además, sin trazas: toda dirección par dentro de la variante que una
instrucción de la propia variante o del código de la ROM lleva como
inmediato largo o dirección absoluta. Así sale 0x10045a, la continuación que
guarda `move.l #$10045a,(a4)` en 0x100454 de la copia de 0x924 y a la que el
juego salta en el fotograma 6072 de una pasada desde el encendido (carril B
la vio en el 6362 de `kof98.z64`; ninguna traza llegaba ahí). La variante de
0x924 pasa de 523 a 698 instrucciones y la de 0xf6304 de 4 a 79. Una entrada
así puede caer dentro de otra instrucción (en un operando), así que en las
variantes la caída a la instrucción siguiente es explícita. Prueba: la
traza `tr_live7400` (7400 fotogramas desde el encendido) ejecuta 531 PC en
RAM de trabajo y los 531 están traducidos; `chain_live7300` (la misma pasada
que chain_live hasta el fotograma 7300) da 6888 IRQ idénticas.

**Reinicio.** El juego reinicia la máquina una vez durante el arranque
(después del fotograma 291); MAME vuelve a ejecutar el script Lua en cada
reinicio y los scripts guardan solo la primera instancia.

## 3. Recompilador estático 68K→C (prototipo)

`tools/recomp68k.py` traduce cada instrucción alcanzable desde los PC de las
trazas (cartucho + BIOS: 32 727 instrucciones, 0 sin traducir) a C, una
etiqueta por instrucción, con las banderas del 68000 (`tools/recomp/m68k_rt.h`,
escrito a mano e independiente de la ROM). El código se divide en bloques de
instrucciones consecutivas; un bloque devuelve el PC siguiente cuando el
control sale de él (salto indirecto, RTS/RTE, salto a otro bloque) y
`recomp_step(pc)` busca el bloque. Un PC sin traducir devuelve `PC_FAULT`:
no se adivina nada. Detalles del 68000 que importan para igualar a MAME y ya
están modelados: escrituras largas a `-(An)` (MOVE.L, MOVEM.L) con la palabra
baja primero (visto en el registro de bus de MAME), CLR/Scc/MOVE from SR con
lectura previa, accesos largos como dos palabras.

## 4. Banco de pruebas en el host

`tools/capture_frames.py` hace dos pasadas de MAME con las mismas entradas
(MAME es determinista salvo los bytes del calendario de la BIOS en
0x10fdd7-0x10fdd8): en cada IRQ1 (vector 25: 0x00a3da del cartucho o
0xc00438 de la BIOS) y en el RTE de su manejador (0x00a494 o 0xc11678)
guarda registros, RAM de trabajo, RAM de respaldo, la ventana de bancos y la
tabla de vectores visible, y registra cada acceso a E/S (0x300000-0x3fffff),
a la paleta y a la ventana del cartucho. La segunda pasada cuenta las
llegadas al PC interrumpido para parar en la instrucción exacta (MAME no
cuenta la llegada en la que toma la interrupción).

`tools/recomp_bench.py` convierte cada captura en ejecuciones del código
recompilado (`tools/recomp/bench.c`): manejador de la IRQ (entrada → RTE) y
programa principal (tras el RTE → la instrucción donde MAME tomó la IRQ
siguiente, más la entrada a la excepción). Las lecturas de E/S devuelven lo
registrado; las escrituras deben coincidir en orden, dirección y valor; al
final registros, RAM, RAM de respaldo y vectores deben ser iguales a MAME.

`tools/check_cpu.sh` (imagen + todas las capturas):

| Captura | Fotogramas | Ejecuciones idénticas |
|---|---|---|
| boot002 | encendido, BIOS, reinicio del juego, primeros fotogramas del juego | 316/316 |
| boot292 | tras el reinicio del juego | 119/119 |
| att536e | attract desde el fotograma 536 | 119/119 |
| att1000d | attract desde el 1000 | 119/119 |
| prot1730 | inicio de partida con la comprobación de protección | 23/23 |
| cmb3000d | combate desde el 3000 | 119/119 |

815/815 ejecuciones idénticas a MAME 0.264, con 1 616 201 accesos
de E/S comprobados. La ejecución que cruza el reinicio del juego no se
prueba (el banco no modela el reinicio).

## 5. Temporización y banco encadenado

Objetivo: que el código recompilado corra solo, fotograma tras fotograma, y
que el banco decida cuándo llega cada interrupción y el reinicio, sin que
la captura se lo diga. Todo sale del manual del 68000 o del código fuente
de MAME 0.264 (`/home/user/ws-anim-tools/mame0264`, variable `MAME_SRC`) y
se comprueba contra capturas.

### Ciclos por instrucción

`tools/m68k_cycles.py`: tablas del manual (MC68000 UM, sección 8: tiempos
de EA, MOVE, LEA/PEA/JMP/JSR, MOVEM, y los casos dinámicos: Bcc tomado/no,
DBcc, desplazamientos por registro 2n, Scc, bits en Dn ≥ 16, MULU/MULS por
bits del operando, DIVU/DIVS por el algoritmo del microcódigo).
`tools/mame/trace_cycles.lua` traza cada instrucción con `totalcycles`;
`m68k_cycles.check` compara: attract 70 435 instrucciones y combate (30
fotogramas) 562 189, 0 diferencias. El recompilador resta los ciclos de un
contador descendente `R.left` (estáticos al principio, dinámicos en su
rama; ver 7). Sin estados de espera en kof98: un fotograma son
768 × 264 = 202 752 ciclos.

### Interrupciones (vblank)

* Solo se usa la IRQ1 de vblank (las trazas nunca entran en la IRQ2 de
  posición ni en la IRQ3; el banco para si el juego habilita la IRQ2).
* Cuándo se activa (neogeo.cpp, screen.cpp): la pantalla empieza en la
  línea 240 en el instante 0 y el temporizador salta en la línea 240 + 58
  tics del reloj maestro = 202 752·k + 29 ciclos menos 29 attosegundos; el
  reparto de ciclos del planificador (`divu_64x32(delta >> 6, 83333333333 >> 6)`,
  schedule.cpp/diexec.cpp) lo redondea a **29 + 202 752·k**. Queda pendiente
  hasta que se escribe un 4 en 0x3c000c y sobrevive al reinicio.
* Un ciclo antes (`vbl_early`, `src/neo/neo_hw.h`). El planificador de
  MAME pide a la 68000 los ciclos enteros del tramo (el reparto de arriba)
  y no la ejecuta en un tramo de menos de un ciclo (schedule.cpp). Si un suceso de otro
  dispositivo cierra un tramo dentro del último ciclo antes de la
  activación (entre el ciclo 28 y los 29 ciclos − 29 as), la 68000 queda en
  el ciclo 28. Ese suceso puede ser un temporizador del YM2610 o una
  sincronización del Z80. El tramo del vblank no le da ningún ciclo, y
  cuando sigue ya ve la IRQ. La muestrea como si se hubiera activado en el
  ciclo 28 (`NEO.pend_at − 1`).
  * Ejemplo: la captura chain_live (encendido sin mandos hasta el
    fotograma 6000) lo tiene en las IRQ 2665 y 3546 (fotogramas 3074 y
    3955). Las dos caen en el bucle de espera `tst.b ($2785,a5)` /
    `beq.s` de 0xa142. MAME toma la IRQ tras el `tst.b` (PC apilado
    0xa146). Con la activación en el ciclo 29, la regla de muestreo la
    toma tras el `beq.s`, 10 ciclos después (PC apilado 0xa142).
  * El salto del bucle de espera (sección 7) no es la causa: sin él, el
    bucle se ejecuta instrucción a instrucción y diverge igual.
  * Qué fotogramas son lo decide el planificador, que está traducido en
    `src/neo/neo_sched.c` (schedule.cpp, diexec.cpp, emu_timer):
    * tramo: objetivo = mín(base + cuanto, primer temporizador). Corre
      primero la 68000 y luego el Z80. Los ciclos salen de
      `(delta >> 6) / (periodo >> 6)` (68000: 83 333 333 333 as; Z80:
      250 000 000 000 as). Solo un dispositivo que ha corrido recorta el
      objetivo a su tiempo local.
    * cuanto: 1/60 s por defecto. `perfect_quantum(50 µs)` tras cada
      orden de sonido (soundlatch, neogeo.cpp) pide 0 y queda en 5·10¹¹ as,
      el mínimo de los ejecutables (el del Z80). Solo se reclama a la
      entrada de `timeslice()`, tras `execute_timers`.
    * temporizadores fijos: inicio de línea (768 ciclos), IRQ1, DPV, el
      `stream` de 50 Hz, los cuatro del uPD4990A y los de sincronización
      (`synchronize`). `adjust` sobre el primero de la cola aborta el
      tramo (`abort_timeslice`: la instrucción en curso acaba).
    * la orden de sonido es un `synchronize` (temporizador a cero que pone
      el latch y aborta), y lo mismo la respuesta (puerto 0x0C) y la
      escritura al registro 0x27 del YM2610 desde el Z80.
  * Causa de los dos fotogramas de chain_live: el temporizador TP del
    uPD4990A a 4096 Hz, que la BIOS programa con las órdenes 8/7 (la
    última al ciclo 101 397 372, fotograma 500). Sus tics cierran tramos en
    el último ciclo antes de la IRQ1 en los fotogramas 2193, 3074, 3955 y
    4836; solo se ve en 3074 y 3955, donde el muestreo cae justo en el ciclo
    28.
  * `sched_vbl()` da el ciclo de la 68000 al saltar la IRQ1 y `raise_until`
    lo usa siempre (también en la N64). `hwchain` saca los fotogramas que se
    toman antes y los compara con `CAPTURA/vbl_early.txt`, que
    `tools/vbl_early.py` (comprobador, con `HWCHAIN_EARLY`) sigue generando
    desde la captura: iguales en las cinco ({3074, 3955} en chain_live,
    ninguno en el resto).
  * Z80 en vivo en el banco (`HWCHAIN_Z80=1`, `tools/recomp/hwz80.c`): el
    núcleo Z80 del carril C (`src/z80`, el `execute_run` de MAME) y su
    YM2610 (`src/audio/ym2610.c`) corren por tramos del mismo planificador
    desde el encendido. La sm1 de la BIOS pasa a la m1 con el bit 5 del
    hc259. El reinicio suave reinicia el Z80, los latches, la NMI y el
    YM2610 (el reinicio de ymfm conserva LFO, envolventes y contadores). De
    la captura solo salen los mandos y el calendario. Resultado:
    chain_pv, chain_pv_cmb y chain_live IDENTICAL; las respuestas que lee la
    68000 son iguales a las de MAME (1097, 1097 y 1533). Cada E/S del Z80
    coincide en valor y en attosegundo con el registro de encendido del
    carril C (18 964 en chain_pv y 69 036 en chain_live, los 72 s del
    registro). `tools/check_chain.sh` lo pasa.
  * Con el `snd_cpu` del carril C (lane-c abdba23), con el pegamento
    `tools/recomp/hwsnd.c` (la misma interfaz que `hwz80.c`). Usa el código
    recompilado de sm1 y m1, `snd_run_slice`, `snd_next_timer_clock` y
    `snd_fire_timer`.
    * chain_pv, chain_pv_cmb y chain_live dan IDENTICAL, con las mismas
      respuestas (1097, 1097, 1533) y la misma E/S del registro (18 964,
      69 036). El Z80 acaba en el mismo ciclo que el intérprete
      (405 368 847 en chain_live).
    * Las instrucciones fuera del código recompilado corren por el núcleo
      de MAME y solo se cuentan (`snd_untranslated`): 0, 167 y 2098.
    * `check_chain.sh` corre este bloque cuando `src/audio/snd_cpu.h` tiene
      `snd_run_slice` y existe `SND_GEN` (por defecto
      `../kof-c/build/z80/gen`).
  * Coste en la N64 (sin Z80 en el intercalador): una línea sin IRQ1
    deja siempre la base y la 68000 en su inicio, haya o no temporizadores
    dentro (uPD4990A, DPV, stream). Por eso `line_run` avanza la línea de
    una vez y salta juntas las líneas sin temporizador. Los ciclos del tramo
    y los cuantos van en ciclo + attosegundo, sin divisiones de 64 bits.
    En ares (`kof98-cpu.z64`, attract IRQ 400-889, mediana; `cpu_main`
    imprime `sched_us`), `sched_vbl` pasa de 2959 µs a 375 µs por fotograma.
    La 68000 queda en 12,96 ms por fotograma, frente a 13,0 ms antes del
    modelo, en la misma prueba.
* Cuándo se toma (m68000-sdf.cpp): el microcódigo copia la interrupción
  pendiente en un punto fijo de cada instrucción (justo antes de la última
  precarga) y solo devuelve el control tras un acceso al bus.
  `tools/m68k_mame_irq.py` recorre los 1535 manejadores del microcódigo
  (todas sus ramas) y saca, por camino, ciclos totales, L (fin del último
  acceso al bus antes del muestreo), inicio de la primera escritura y fines
  de acceso; `tools/m68k_irqtable.py` lo pasa a tablas C. Regla: la IRQ se
  toma tras la primera instrucción X con inicio(X) + L(X) ≥ activación.
  Los totales del microcódigo coinciden con `m68k_cycles.py` en las 26 011
  instrucciones de tiempo fijo del mapa (las 4054 de tiempo variable se
  comprueban de extremo a extremo en el banco encadenado).
  Las multiplicaciones (`mulu.w`/`muls.w`, 22 manejadores) eligen su paso
  con `if … goto; else if … goto; else goto`; el recorrido solo seguía
  `if/else` y les daba dos caminos de 8 y 10 ciclos, así que con IRQ1
  pendiente en una (0x0062d8 `mulu.w d1,d0`, versus a partir del fotograma
  26375, `covhost` de lane C) el total no salía en la tabla (no modelado
  0x400062D8). Ahora recorre las tres ramas: todos sus totales tienen
  L = fin de su última lectura antes del bucle (4 en `mulu.w Dn,Dn`). En
  `divs.w` aparece además el camino de división por cero (trampa con
  escrituras en la pila), que comparte total con otro (38 en `Dn,Dn`): ese
  total queda ambiguo (L = 0xffff, no modelado si se usa). `check_nhw.sh` y
  la cadena del hardware siguen IDENTICAL/EQUAL BY FRAME.
* Duración de la excepción: 44 ciclos de microcódigo + espera VPA
  (`vpa_sync`, reloj E = contador/10, `vpa_after` +1) = 50 + ((5 − B) mod 10),
  B = inicio.

### Watchdog y reinicio del arranque

El juego deja de patear el watchdog (0x300001) tras copiar su RAM de
respaldo (0x00b486) y espera en un bucle de retardo (0x00b434): el watchdog
(3 244 030 tics maestros) reinicia la máquina en el fotograma 291. MAME
reinicia `totalcycles` a 0 en el reinicio (diexec.cpp `interface_pre_reset`)
en el tiempo local de la CPU, que es floor((patada + 3 244 030 × 41666666666 as)
/ 83333333333 as) = **patada + 1 622 014 ciclos** (la patada es el inicio
de la escritura, offset 8 de `move.b Dn,(xxx).l` según el microcódigo); el
reinicio del 68000 dura 34 ciclos; vectores de la BIOS; la IRQ pendiente se
conserva. Nota: los `c=` de las escrituras que registra el depurador de MAME
son el inicio de la instrucción (valor guardado en el gancho de
instrucción), no el instante del acceso.

**PENDIENTE**: ese floor vale si el trozo de ejecución del planificador que
llega al temporizador empezó menos de ~77 000 ciclos antes (con trozos más
largos el divisor truncado redondea hacia arriba y saldría +1 622 015). La
longitud de los trozos depende de todos los temporizadores de la máquina
(Z80, YM2610), que el banco no modela. La captura muestra +1 622 014 (con
+1 622 015 el banco falla en la IRQ 66); `CHAIN_DELTA` permite probarlo.
Para la N64 no importa (no hay MAME), pero la igualdad exacta del cruce del
reinicio depende de esta condición.

### Banco encadenado

`tools/mame/capture_chain.lua`: una sola pasada de MAME; en cada entrada de
IRQ1 guarda registros + `totalcycles`, RAM, RAM de respaldo, vectores y
banco; registra toda la E/S; trazas opcionales (`KOF_TRACE`).
`tools/recomp/chain.c` arranca del estado de MAME en la IRQ N y corre solo:
activa las IRQ, las toma, cuenta los ciclos, aplica el watchdog y el
reinicio, y en cada IRQ compara registros, ciclos, RAM, RAM de respaldo,
vectores y banco; las lecturas de E/S devuelven lo registrado y las
escrituras deben coincidir. `tools/check_chain.sh` lo construye y lo pasa.

| Captura | Contenido | Resultado |
|---|---|---|
| chain2 | fotogramas 2-1300: arranque, BIOS, reinicio por watchdog (291), attract | 889 IRQ seguidas idénticas (ciclos incluidos), 4 064 308 accesos de E/S |
| chain_cmb | fotogramas 2-3300 con entradas de combate (moneda, inicio, combate) | 2887 IRQ seguidas idénticas, 6 647 348 accesos de E/S |

## 6. Capa de hardware (`src/neo/`)

`src/neo/neo_hw.h` / `neo_hw.c`: el Neo Geo MVS que ve el código 68K
recompilado, en C portable (sin libdragon; el binario N64 y los bancos del
host comparten el mismo fichero). Cada regla es la de MAME 0.264
(`neogeo.cpp`, `neogeo_v.cpp`, `neogeo_spr.cpp`, `prot_kof98.cpp`,
`m68000`): mapa de memoria y espejos, RAM de trabajo y de respaldo (con su
bloqueo), RAM de vídeo del LSPC con desplazamiento, módulo y búfer de
lectura, control de vídeo (contador de líneas y de autoanimación), RAM de
paletas con su banco, el latch del sistema (hc259: vectores, banco de
paletas, fuente del fix, desbloqueo de la RAM de respaldo, sombra), banco
del cartucho (0x2ffffe), protección de kof98, latch de sonido, IRQ1 de
borrado vertical con su reconocimiento, watchdog y reinicio, y lectura de
espacio sin mapear (devuelve la palabra de código de la instrucción
siguiente, como MAME).

El tiempo es el de la sección 5: el código recompilado cuenta ciclos desde
el último reinicio (`m68k_cycles()`, contador descendente de la sección 7) y
la capa guarda el ciclo de encendido de ese origen; cada acceso ocurre en
`m68k_istart()` + su desplazamiento dentro de la instrucción (tablas del microcódigo de MAME, `tools/m68k_irqtable.py`),
lo que pone las escrituras de vídeo en su línea y ordena los
temporizadores (vblank, autoanimación en la línea 256, watchdog) frente a
los accesos igual que MAME.

Interfaz:

| Quién | Qué |
|---|---|
| código recompilado | `CHK` llama a `recomp_irq_poll(pc)` cuando `R.left <= 0` (sección 7); el despachador llama a `neo_hw_take_irq` (IRQ1) o a `neo_hw_reset` (watchdog) según `NEO.want_irq` / `NEO.want_reset`; los accesos van por `mr8/mr16/mw8/mw16` |
| carril B (vídeo) | `neo_hw_frame_log(buf, max)` da el búfer de escrituras; en cada línea 240 (ciclo de encendido k·202752) `frame_end` recibe el fotograma: `neo_hw_lspc_state` (VRAM, autoanimación y fuente del fix al empezar el fotograma) más cada escritura de vídeo del fotograma con su línea (`lspc_write_t`, el formato de `capture_video.lua`), lo que espera `lspc_build` |
| carril C (sonido) | `sound_latch(byte)` en cada escritura a 0x320000 (→ `kof_audio_latch`); `sound_reply()` da el byte del latch de respuesta del Z80 |
| entradas | `port(addr)`: palabras de los puertos de MAME (0x300000 P1/DSW, 0x300080 TEST, 0x320000 AUDIO_COIN byte bajo, 0x340000 P2, 0x380000 SYSTEM); `neo_hw_port_word(addr, &mandos)` las compone a partir de los mandos del mueble (palanca y A-D por jugador, inicio, monedas, servicio, test, DIP) como MAME para kof98 (puertos `neogeo`, máquina `mv1_fixed`: conector de borde con joystick, puertos de control vacíos, sin tarjeta de memoria); los bits 6-7 de AUDIO_COIN (uPD4990A) y su byte alto (Z80) quedan fuera |

Lo que no está modelado no se adivina: un acceso así deja su dirección en
`NEO.unmodelled` y el banco para.

### Banco desde el encendido

`tools/recomp/hwchain.c` arranca en el encendido (microcódigo de reinicio,
vector de la BIOS) con la RAM inicial de la captura y corre solo sobre la
capa: toda lectura que la capa calcula (VRAM, módulo, control de vídeo,
paletas, protección, espacio sin mapear) debe ser la de MAME; solo las del
mundo exterior (puertos, respuesta del Z80, bits del calendario) se toman
del registro; cada escritura debe coincidir y en cada IRQ se comparan
registros, ciclos, RAM, RAM de respaldo, vectores y banco. Con
`HWCHAIN_VIDEO=DIR` compara además cada fotograma que entrega la capa con
los de `capture_video.lua` de la misma pasada
(`tools/mame/capture_chain_video.lua`): estado al empezar (VRAM, banco de
paletas visible, fuente del fix, autoanimación) y cada escritura de vídeo
(línea, tipo, dirección, dato).

| Captura | Resultado |
|---|---|
| chain_pon (encendido → fotograma 1300, attract) | 889 IRQ idénticas; 315 132 lecturas calculadas por la capa, 739 777 del exterior |
| chain_pon_cmb (encendido → 3300, combate) | 2887 IRQ idénticas; 392 474 lecturas calculadas |
| puertos compuestos (`HWCHAIN_INPUTS`, los mandos de la captura) | chain_pon: 739 777 lecturas del exterior iguales a `neo_hw_port_word` en sus bits; chain_pon_cmb: 764 977 (moneda, inicio, palanca, A-D) |
| chain_pv (encendido → 1300 con 195 fotogramas de vídeo, uno de cada 7 y 286-297 alrededor del reinicio) | 889 IRQ idénticas; 195 fotogramas entregados iguales a MAME (93 672 escrituras de vídeo) |
| chain_pv_cmb (encendido → 3300 con combate, 310 fotogramas, uno de cada 11) | 2887 IRQ idénticas; 310 fotogramas iguales (254 544 escrituras de vídeo) |
| chain_live (carril B: encendido sin mandos → 6000, attract con sus demos y el código en RAM de 0x100000, 39 fotogramas de vídeo) | 5589 IRQ idénticas, con las IRQ 2665 y 3546 un ciclo antes (sección 5, `vbl_early.txt`); 39 fotogramas iguales (23 400 escrituras de vídeo) |
| chain_live7300 (`build/cap/chain_live7300/run.sh`: la misma pasada hasta el fotograma 7300, con el Z80 en vivo y el uPD4990A de `src/neo/upd4990a.c` con la fecha de encendido de la captura, `calendar.txt`) | 6888 IRQ idénticas; los bits 7-6 de 0x320000 iguales a MAME en todas las lecturas del byte bajo (también en chain_live); código en RAM de 0x10045a desde el fotograma 6072 |

La VRAM 0x8600-0x87ff no entra en la comparación: son las listas de sprites
por línea que escribe el propio LSPC al dibujar (`parse_sprites`); el
carril B las calcula (`src/lspc.c`) y la capa no las modela (una lectura del
68000 de esa zona marca `unmodelled`).

Los ficheros de `capture_video.lua` se casan por tiempo (`frames.txt`: cada
frame_done con su tiempo de máquina), no por número: con el depurador hay un
frame_done de más en el arranque (la parada inicial, a los 34 ciclos).
MAME es determinista entre pasadas (la captura sin depurador `vid_pon`
coincide igual que la de la misma pasada).

Aviso para quien capture con `capture_video.lua` desde el encendido: MAME
vuelve a ejecutar el script de autoarranque en cada reinicio de la máquina,
también el del watchdog (`mame_machine_manager::reset` rearma el
temporizador de autoarranque); una segunda copia del script cuenta los
fotogramas desde el reinicio (fotograma 291 en kof98) y reescribe los
ficheros, así que un `frame_N.bin` con N + 291 ≤ el último fotograma es en
realidad el fotograma N + 291. `capture_chain.lua` y
`capture_chain_video.lua` se protegen con una variable global.

## 7. La CPU en la N64 (`kof98-cpu.z64`)

### Cómo se ejecuta

* Tiempo con contador descendente: el código hace `R.left -= ciclos`; `CHK`
  solo comprueba `R.left <= 0` y guarda el inicio de la instrucción
  (`R.ipc`, `R.ileft`). Ciclo desde el reinicio = `cyc_base + irq_at - left`
  (`m68k_rt.h`). La capa (o `chain.c`) fija `irq_at` en el siguiente
  instante en que puede pasar algo (vblank pendiente y no enmascarada,
  watchdog); `set_sr` avisa con `m68k_mask_changed()` al cambiar la máscara.
  Si en la frontera la IRQ aún no se toma (punto de muestreo del microcódigo,
  sección 5), se rearma en el ciclo siguiente: toda instrucción dura ≥ 4.
* Un solo punto de sondeo por trozo (`CHK_POLL`); la entrada a un trozo en
  cualquier instrucción va por desplazamientos de 16 bits y búsqueda binaria
  (`recomp_find`) más etiquetas como valores; `recomp_step` recuerda el
  trozo de los últimos PC (tabla directa de 512, búsqueda pura).
* Calientes/frías (`--hot 0.01`): las instrucciones que corren en ≥ 1 % de
  los fotogramas de alguna traza (attract o combate) van a `.text`; los
  trozos fríos a `.text.cold68k` (6 324 instrucciones calientes de 32 727).
* Bucles de espera de dos instrucciones (prueba de RAM de trabajo con
  `tst`/`btst #n` y salto atrás, p. ej. 0x00a142 `tst.b (10117,a5)` /
  `beq.s`): con el salto tomado y la prueba de los bytes de ahora dando
  exactamente las banderas que vio el salto, cada vuelta es igual hasta el
  sondeo siguiente; se restan vueltas enteras mientras todo inicio de
  instrucción siga viendo una cuenta positiva, así que el sondeo cae en la
  misma instrucción y ciclo. La comprobación de banderas cubre el RTE que
  vuelve al salto tras un manejador que cambió el byte (sin ella falla la
  IRQ 126 de chain2). En el attract son ~5 200 vueltas por fotograma.
* Capa de hardware: el desplazamiento de cada acceso dentro de la
  instrucción se calcula solo cuando hace falta un tiempo (E/S), con caché
  (pc, k); RAM de trabajo y ROM fija por camino directo; la foto de
  VRAM/paletas de cada fotograma (para el carril B) copia solo los bloques de
  64 palabras escritos desde la anterior (copiarlo todo costaba ~8 ms por
  fotograma en la N64).
* ROM del 68000: residente solo el megabyte fijo; los bancos se leen del
  cartucho en páginas de 4 KB por DMA del PI (`NEO.rom_fetch`) a una caché
  de 256 páginas (1 MB) con reemplazo en orden. Mismos bytes: solo cambia el
  tiempo. En el host, con `cpu_main.c` y 256 páginas: 15 lecturas de página
  en todo el attract y 86 en las 2 888 IRQ del combate; con 8 páginas
  también es exacto.

Cada paso dio `check_chain` IDÉNTICO en chain2, chain_cmb, chain_pv y
chain_pv_cmb (registros, ciclos, RAM, E/S y fotogramas entregados).

### Cartucho de prueba

`src/cpu_main.c` (`make kof98-cpu.z64`; ficheros de `tools/build_cpu_romfs.py`
en `romfs-cpu/`, nunca en git): desde el encendido, BIOS, reinicio por
watchdog y attract, con el mundo exterior de chain_pv reproducido en orden
de lectura (`HWCHAIN_EXT_OUT`). En cada IRQ compara ciclos y CRC-32 de la RAM
de trabajo con MAME e imprime el tiempo de VR4300 gastado en el 68000.
`tools/test_cpu_ares.py` lo corre en ares (Xvfb) y resume.

| Paso (ares, mediana por IRQ) | Arranque BIOS (IRQ 0-99) | Attract (IRQ 400-889) |
|---|---|---|
| primera versión | 108 ms | 108 ms |
| desplazamientos perezosos, caminos directos | 29 ms | 31 ms |
| bucles de espera | 33 ms | 23,8 ms |
| caché de despacho, `inline` | 28,9 ms | 22,4 ms |
| foto de vídeo por bloques | 21,5 ms | **15,9 ms (90 %: 16,3 ms)** |

Un fotograma son 16,9 ms (59,19 Hz): el attract cabe, con poco margen. Las
890 IRQ coinciden con MAME en todos los pasos.

Combate (`build_cpu_romfs.py build/cap/chain_pv_cmb EXT` con el mundo
exterior de chain_pv_cmb, 2 888 IRQ): todas iguales a MAME en ares, pero
**27-31 ms de mediana** por fotograma desde la IRQ 900 (90 %: 29-36 ms;
picos de 75 ms en la selección), 1,6-1,9 veces el tiempo real. El combate
ejecuta 11 500-14 200 instrucciones 68K por fotograma (el attract, ~6 000
tras saltar la espera): unos 210 ciclos de VR4300 por instrucción en los
dos casos. Para el tiempo real en combate hace falta bajar ese coste a
~130 (ver Pendiente). El arranque de la BIOS
(espera activa sobre 0x320001, la respuesta del Z80, y la prueba de RAM)
sigue en ~22 ms: va algo más lento que el original durante ~2 s.

Después: cachés de búsqueda mejor repartidas (la de desplazamientos de
acceso usaba 7 bits del PC: 34 % de fallos en combate), caché de entrada a
trozo y `f_logic` en línea en el código caliente: combate 26,6 ms de
mediana (antes 27,3). Optimización del código recompilado (`RECOMP_OPT`):

| ares, mediana | attract | arranque BIOS | combate (IRQ 1800-2888) |
|---|---|---|---|
| todo `-Os` (por defecto) | **12,7-13,0 ms (90 %: 13,2-15,1)** | 20,8 ms | 26,6 ms |
| todo `-O2` (+440 KB) | 13,2-13,8 ms | 20,8 ms | 27,6 ms |
| `-O2`, trozos fríos `Os` (`-DRECOMP_COLD_OS`) | 14,3-14,8 ms | 30 ms | — |

Con el mismo código, `-Os` gana en todo (manda la caché); se queda `-Os`.

Tamaños (`mips64-elf-gcc -Os`, `kof98_recomp.o`): 514 KB de código caliente,
1,66 MB frío, 375 KB de datos de solo lectura; el ELF entero, 2,97 MB de
texto y datos + 0,46 MB de bss. Residente en el cartucho de prueba: eso, 1 MB
de ROM fija, 1 MB de caché de páginas, la BIOS (128 KB).

### Superposiciones del código frío

Los trozos fríos (los que no pasan el umbral `--hot 0.01`) ya no van en el
ELF: viven en el cartucho (`romfs-cpu/ovl.bin`) y se cargan por DMA del PI
en una ventana de RAM cuando el despacho llega a ellos.

* `tools/recomp68k.py --ovl-dir DIR --ovl-insns 300 --ovl-windows 16
  --profile P.jsonl[:DESDE]...` agrupa los trozos fríos. Cada grupo es un
  `ovl_NNN.c` con su tabla de trozos y su `ovl_NNN_entry(pc)` (sección
  `.text.ovlentry`, primera de la ventana). En el programa principal cada
  trozo frío es un `ovl_stub_NNN`, que llama a `recomp_ovl_call(g, pc)`.
* Cómo se agrupan: por afinidad de uso, no por dirección. Los datos salen
  de un perfil del host. `hwchain` compilado con `-DRECOMP_PROFILE` y
  `HWCHAIN_PROFILE=F` escribe los PC ejecutados en cada IRQ, en el formato
  de las trazas de MAME. `check_chain.sh` perfila chain_pv (attract),
  chain_pv_cmb (combate) y chain_live (attract hasta el fotograma 6000, con
  sus demos) en `build/prof/`.
  * Los trozos se reparten en tres clases: los que corren en el combate
    estable (chain_pv_cmb desde la IRQ 1800), los que corren en otro punto
    de los perfiles y los que nunca corren.
  * Dentro de cada clase van por orden de primer uso y luego por
    dirección. Cada grupo tiene ≤ 300 instrucciones 68K.
  * Los grupos del combate estable tienen ventana propia, por turno. Cada
    uno de los demás va a la ventana con la que menos coincide en las
    mismas IRQ.
  * La ventana de cada grupo va en `groups.txt`, en `entries.inc`
    (`ovl_window[]`, host) y en `ovl.bin`. La cabecera es 'KOVL', número
    de grupos, ventanas y bytes por ventana; luego, por grupo, desplazamiento,
    bytes y ventana.
* `tools/link_cpu_overlays.py`: `cfg` enlaza cada grupo solo para medirlo
  (ventana = el mayor, redondeado a 4 KB: 32 KB) y comprueba que sus únicos
  símbolos externos son los del runtime (`CPU_OVL_EXTERNS`, que el ELF
  conserva con `--undefined`). `link` enlaza cada grupo en su ventana de
  `recomp_ovl_windows` con `--just-symbols` del ELF y `-G0`. Cada grupo se
  enlaza en su propia ventana porque `labs_` guarda direcciones absolutas.
  Comprueba también que la entrada cae al principio de la ventana y que el
  grupo cabe en ella.
* Carga exacta (`cpu_main.c`): `data_cache_hit_writeback_invalidate`, DMA
  del PI desde `dfs_rom_addr("ovl.bin")`, `inst_cache_hit_invalidate` y
  vaciado de las cachés de búsqueda de entrada (`recomp_find_flush`). Al
  recargar una ventana, las tablas del grupo nuevo quedan en las mismas
  direcciones. Cada carga se cronometra (`ovl_us`, `ovl_bytes` en la línea
  `KOF BENCH`).
* En el host, `tools/recomp/ovl_host.c` hace lo mismo con las ventanas de
  `entries.inc` y cuenta las cargas por IRQ (`OVL_STEADY` = primera IRQ
  estable). `check_chain.sh` con `RECOMP_HOT` genera esa misma división y
  da IDÉNTICO en chain2, chain_cmb, chain_pv, chain_pv_cmb y chain_live.

| `kof98-cpu.z64` | antes | por dirección | por afinidad |
|---|---|---|---|
| código + datos residentes del ELF | 2,97 MB | 1,18 MB | **1,18 MB** (661 KB + 515 KB) |
| bss | 0,46 MB | 0,92 MB (16 × 24 KB de ventanas) | 1,05 MB (16 × 32 KB) |
| en el cartucho | — | `ovl.bin`: 156 grupos, 2,04 MB | `ovl.bin`, grupos de ≤ 300 instrucciones |

Cargas de ventana (ares, `kof98-cpu-bench.z64`; el host da las mismas):

| | IRQ | por dirección (g mod 16, ≤ 200) | por afinidad (≤ 300) |
|---|---|---|---|
| attract (todo, del encendido) | 890 | 141 | 19 |
| attract estable (IRQ 400-889) | 490 | 25, máx. 5 por IRQ | **4, máx. 2** |
| combate (todo) | 2 888 | 874 | 94 |
| combate estable (IRQ 1800-2887) | 1 088 | 113-202 cada 500, máx. 26 | **5, máx. 1** (0,005 por IRQ) |

En el host, con chain_live en el perfil (111 grupos): chain_pv da 4
cargas desde la IRQ 400 (máx. 2), chain_pv_cmb 3 desde la 1800 (máx. 1) y
chain_live 326 en 5190 IRQ desde la 400 (0,063 por IRQ, máx. 9). Sin
chain_live en el perfil, las demos del attract hacían 13 342 cargas (2,6
por IRQ, máx. 20).

P ROM fija paginada (`rom_at`, `src/neo/neo_hw.c`): por debajo de
`NEO.rom_resident` se lee de la RAM, y por encima, también el 1 MB fijo,
por la misma caché de páginas de 4 KB del banco (reemplazo en orden). Las
lecturas de datos (`mr8`/`mr16`) y de códigos de operación (muestreo de la
IRQ) son siempre de 2 bytes en dirección par, así que nunca cruzan página.
En el host, `HWCHAIN_ROM_RESIDENT=0 HWCHAIN_PAGE_SLOTS=N` lo hace igual
(todo IDENTICAL) y cuenta las páginas leídas:

| desde la IRQ estable | 1 MB fijo + 32 páginas (hoy en kof_main) | todo paginado, 64 | 96 | **128 (512 KB)** | 160 |
|---|---|---|---|---|---|
| attract chain_pv (400) | — | 7 (máx. 2) | 7 | 7 (máx. 2) | — |
| combate chain_pv_cmb (1800) | 5990 (máx. 39) | 1822 (máx. 47) | 132 (máx. 25) | **12 (máx. 2)** | 9 (máx. 1) |
| attract largo chain_live (400) | 21 815 (máx. 43) | 4298 (máx. 54) | 827 (máx. 49) | **263 (máx. 42)** | 192 (máx. 41) |

Con 128 páginas compartidas (512 KB) en vez de 1 MB fijo más 128 KB de
banco se ahorran 640 KB y se leen menos páginas. Las páginas que tocan las
capturas son 25 (chain_pv), 71 (combate) y 78 (chain_live) de las 256 del
1 MB fijo. `cpu_main.c` lo hace ya: `PROM_RESIDENT` 0 y 128 páginas, en vez
de 1 MB más 256 páginas.

En ares (`kof98-cpu.z64`) coinciden las 890 IRQ. La mediana del attract es
14,92 ms paginado y 14,86 ms con `PROM_RESIDENT=0x100000` en la misma
versión, así que paginar cuesta unos 0,06 ms. Entre versiones, la
colocación del código mueve la mediana ±2 ms (se ha visto 12,96 / 14,9 /
17,7 ms con cambios que no tocan el camino caliente).
`kof98-cpu-bench.z64` con todo esto (planificador, P ROM paginada con 128
páginas): attract 890/890 y combate 2888/2888 iguales a MAME. Medianas
estables: attract 13,27 ms (máx. 43,4) y combate 26,57 ms (máx. 34,9),
frente a 25,4 ms de mediana en el combate antes del planificador.

Ventanas: 8 en vez de 16 (las mismas 111 agrupaciones de ≤ 300
instrucciones y el mismo perfil; `RECOMP_OVL_WINDOWS=8`, host). Ahorran
8 × 28 KB = 224 KB, pero:

| IRQ estables | 16 ventanas | 8 ventanas |
|---|---|---|
| attract chain_pv (desde 400) | 4 (máx. 2) | 4 (máx. 2) |
| combate chain_pv_cmb (desde 1800) | 3 (0,003 por IRQ, máx. 1) | 189 (0,174 por IRQ, máx. 14) |
| attract largo chain_live (desde 400) | 326 (0,063, máx. 9) | 1611 (0,310, máx. 19) |

Con 8 ventanas, el combate carga hasta 14 grupos en un fotograma: no
sirve con esta división. Hace falta agrupar distinto o usar ventanas más
pequeñas.

Simulación en el host del combate estable con otras divisiones, con el
perfil de chain_pv y chain_pv_cmb:

| División | Cargas | Máximo por IRQ |
|---|---|---|
| por dirección, g mod 16 | 755 | 23 |
| solo afinidad, sin ventanas propias | — | 15 |
| clases + ventanas propias, 300 instrucciones, 16 ventanas | 100 | 1 |
| lo mismo con 24 ventanas | 81 | 1 |
| grupos de 100 o 150 instrucciones | más cargas por conflicto | — |

Coste de una carga (ares). Las 94 cargas del combate son 1 729 280 bytes
en 385 ms: unos 4,5 MB/s, 0,22 µs por byte, unos 4,1 ms por carga media
de 18 KB. El tiempo es casi proporcional al tamaño, así que grupos más
pequeños abaratan cada carga pero dan más cargas. Con 300 instrucciones y
ventanas propias, el combate estable casi no carga.

Mediana de tiempo de 68000 por IRQ (ares, `kof98-cpu-bench.z64`):

| | attract estable | combate estable |
|---|---|---|
| por dirección | 14,6 ms (máx. 62 ms) | 26,9 ms (máx. 115 ms) |
| por afinidad | 14,6 ms (máx. 67 ms) | 28,1 ms (máx. **37 ms**) |
| por afinidad, con chain_live en el perfil y su cobertura (ed3cb2a) | **13,2 ms** (máx. 41 ms) | **25,4 ms** (máx. 35 ms) |

La mediana del combate apenas depende de las cargas, porque ya casi no
había cargas en la IRQ mediana. El máximo baja de 113 a 35 ms. La última
fila tiene 6324 instrucciones calientes en vez de 6370 y otra colocación
del código. El ELF residente queda en 1,24 MB (691 KB de código + 537 KB
de datos de solo lectura), con 0,98 MB de bss. En ares, 18 cargas en el
attract (4 desde la IRQ 400, máx. 2) y 84 en el combate (3 desde la 1800,
máx. 1; 1 561 376 bytes en 348 ms). Las 3 778 IRQ son iguales a MAME.

Banderas perezosas de MOVE (`lazy_flags` en `tools/recomp68k.py`). Se
aplican cuando la instrucción siguiente del trozo sobrescribe N, Z, V y C sin
leerlas: MOVE, MOVEQ, TST, CLR, CMP*, AND/OR/EOR*, NOT, EXT o SWAP, sin SR ni
CCR. Esa instrucción tampoco puede ser destino de un salto. Entre las dos
nada puede ver las banderas: no hay excepciones y la capa no lee SR.

* El MOVE guarda el resultado y su máscara (`LZ_SET`).
* Si la siguiente sondea (`CHKL`, que salta a `pollz_`), las banderas se
  calculan antes del sondeo, porque una IRQ apila SR.
* `lz_m` se pone a 0 al entrar al trozo. Así, entrar desde fuera (RTE o
  despacho) no aplica un resultado viejo.

Hay 1 041 sitios en el código caliente y 4 586 en las superposiciones.
`check_chain` da IDÉNTICO en las cuatro capturas.

| ares, mediana por IRQ | attract estable | combate estable |
|---|---|---|
| sin banderas perezosas (`kof98-cpu-bench.z64`) | 15,0 ms | 27,6 ms |
| con ellas | 14,6 ms | 26,9 ms |

En `kof98-cpu.z64` (todas las IRQ del attract) la mediana pasó de 14,5 a
14,7 ms. La ganancia (−2,7 % en el cartucho de tiempos) es del orden del
efecto de la colocación del código: con ellas las ventanas pasaron de 20 a
24 KB.

Camino rápido de RAM en línea en el código caliente (probado y descartado):
se copió en cada acceso el contador de accesos y el caso de RAM de trabajo de
`mr8/mr16/mw8/mw16` (`always_inline`). Fue exacto (`check_chain` IDÉNTICO),
pero el código del ELF pasó de 655 KB a 1,22 MB. En el mismo cartucho, el
attract subió de 15,2 a 19,8 ms y el combate de 27,9 a 39,9 ms. En la VR4300 manda el tamaño del
código (caché de instrucciones), no la llamada.

Perfil del combate estable en ares (`CPU_BENCH_FLAGS=-DCPU_PROF`,
`tools/cpu_prof.py`). Un temporizador de 50 µs lee `C0_EPC` mientras corre
`recomp_step` desde la IRQ 1800 del combate y suma en cubos de 16 bytes;
`cpu_prof.py` los reparte por símbolo (ELF y grupos de superposición
reenlazados en su ventana). Con 3b731f7 (547 307 muestras):

| Parte | Muestras |
|---|---|
| código de los trozos | 45,5 % |
| accesos a memoria (`neo_hw`): `mr16` 8,5, `mw16` 7,2, `write16` 5,9, `mr8` 4,8, `snapshot` 3,6, `wlog` 3,0 | 32,3 % |
| otros (`line_run`, `code_ptr`, `main`) | 13,5 % |
| ayudas del código (banderas, pila) | 4,6 % |
| despacho y entrada a trozo | 3,6 % |

Antes del encadenamiento (fd355c7) el despacho era el 14 % (`recomp_find`
8,6 %, `recomp_step` 5,6 %) y los trozos el 31 %. Los cubos más cargados son
la primera línea de `mr16`, `mw16` y `mr8` (4,1, 3,8 y 2,7 %) y el retorno
de `write16` (2,4 %): esperas de la caché de instrucciones de 16 KB
(correspondencia directa) al saltar de los trozos a la capa y volver.

Pasos de esta ronda (mediana del combate estable / attract estable en
`kof98-cpu-bench.z64`, 2888/2888 y 890/890 iguales a MAME en todos):

| Cambio | Combate | Attract |
|---|---|---|
| base (planificador, P ROM paginada) | 26,57 ms | 13,27 ms |
| contador de accesos más barato; frontera de fotograma de `wlog` sin división (fd355c7) | 24,68 | 12,07 |
| encadenamiento directo de trozos e índice de entrada desde la caché de `recomp_step` (f0ee2d7) | 20,08 | 10,44 |
| RAM y página de P ROM sin llamada en `mr*/mw*` (d36e05c) | 19,78 | — |
| número de acceso en el byte alto de `R.ipc` (3b731f7) | 19,48 (19,46 al repetir) | 10,09 |
| escritura de palabra al registro de datos de VRAM directa desde `mw16`; `acc_dirty` sustituido por la palabra `R.ipc` ya calculada | 18,84 | 9,77 |
| `RTS`/`RTE`/salto indirecto encadenado (`RET_DYN`: caché de un destino por sitio, 340 sitios; −97 % de despachos en el host) | **18,50** | **9,47** |

Probado y descartado en esta ronda (exacto, pero no gana):

* `mr32`/`mw32` de la capa con camino de RAM (sin las dos llamadas a
  `mr16`): 23,0 ms. Las del propio fichero son `static` y GCC sabe qué
  registros tocan (IPA-RA); una función externa obliga a guardar más en cada
  trozo que la llama.
* Contador y RAM de trabajo de `mr8/mr16/mw8/mw16` como funciones `static`
  en cada unidad generada (`NEO_MEMFAST`), el resto por `*_x` de la capa:
  18,86 ms frente a 18,84. Ni gana ni pierde.
* División de cada trozo caliente en una copia rápida (etiquetas solo en
  entradas) y una lenta (la actual) para los sondeos: la medida del tamaño
  con una sola etiqueta (−32 % de código) era engañosa, porque GCC borraba
  el código que solo se alcanzaba por etiqueta. Por trozo, quitar las
  etiquetas ahorra un 5-8 % (c_00613E 7,5 %); duplicar el código caliente
  cuesta unos 580 KB de RDRAM residentes (los reanudes tras sondeo son ~600
  por fotograma en chain_live, no caben en superposiciones). No compensa.
* Quitar `R.ipc`/`R.ileft` de cada instrucción: −15 % de código por trozo,
  pero el sondeo y los accesos de la instrucción siguiente los necesitan;
  reconstruirlos en el sondeo es inexacto cuando se entra desde fuera.

La colocación del código mueve la mediana (ver arriba), así que una
diferencia de menos de ~0,5 ms entre binarios distintos no es significativa.

## 8. El Z80 en tramos largos: qué devuelve su fin de tramo al 68000

El carril C mide el Z80 dentro de `kof98` a 0,532 s/s cortado en tramos de
unos 180 ciclos y a 0,121 s/s sin cortar (`AUDIO.md` §7.6). El planificador
(`neo_sched.c`, traducción de `device_scheduler::timeslice`) llama a
`sched_z80.run` en cada tramo: unas 560 veces por fotograma. La propuesta es
correr el Z80 solo hasta la siguiente interacción con el 68000. Antes hay que
saber si el fin de tramo del Z80 cambia los tramos del 68000 o `vbl_early`.

### Lo que hace el fin de tramo del Z80

En `slice()` el 68000 corre primero hasta `target`; luego el Z80, y si
devuelve un tiempo `z < target` (aborto, o fin exacto en el ciclo
`floor(target / periodo)`, cuyo tiempo queda por debajo de `target`), la base
pasa a ser `z`. El 68000 ya está en `pos ≥ target.c`. Sin cuanto perfecto,
el siguiente `target` es el siguiente temporizador (el de línea siempre está
activo, así que el cuanto de 1/60 s no cuenta nunca); los temporizadores que
quedan entre `z` y el antiguo `target` no existen (el antiguo `target` ya era
el primero), así que el 68000 no corre (`target.c - pos ≤ 0`) hasta que la
base pasa de nuevo el antiguo `target`, y `vbl_pos` toma el mismo `pos`. El
recorte de base, por sí solo, no cambia los tramos del 68000.

Sí los cambia en tres casos:

1. **Cuanto perfecto** (`pq_on`, 50 µs tras cada orden de sonido): el
   siguiente `target` es `base + 6 ciclos + 2 as`, y con la base recortada a
   `z` el 68000 corre hasta otro sitio.
2. **`out ($0C)` que termina pasado el fin del tramo** (la instrucción
   empieza antes del presupuesto y acaba después): el temporizador de
   `synchronize` de la respuesta queda en `z > base`, es cabeza de la cola y
   corta el siguiente tramo del 68000 en `z`. Con eso cambia en qué tramo cae
   una lectura posterior de la respuesta y, por tanto, si la ve.
3. **Escritura al registro 0x27 del YM2610** que pone una expiración de
   temporizador antes del siguiente temporizador del 68000: corta su tramo.

### Medida en el host (`-DSCHED_STATS`, hwchain con el `snd_cpu` del carril C)

| | chain_live (5999 fotogramas) | chain_pv_cmb (3299, combate) |
|---|---|---|
| tramos = llamadas a `sched_z80.run` | 3 396 729 (566 por fotograma) | 1 832 282 (555) |
| de ellas con cuanto perfecto | 20 458 | 22 474 |
| Z80 acaba antes del `target` | 271 446 | 146 950 |
| … con cuanto perfecto (caso 1) | 0 | 0 |
| respuestas `out ($0C)` | 182 | 199 |
| … fuera de cuanto perfecto | 16 | 22 |
| … de ellas acabadas pasado el tramo (caso 2) | **1** | **1** |
| cambios de la expiración del YM en un tramo | 10 (arranque) | 10 |
| … antes del siguiente temporizador del 68000 (caso 3) | 0 | 0 |
| expiraciones de temporizador del YM | 16 024 (2,7 por fotograma) | 8 412 (2,6) |
| temporizadores de retardo cero (órdenes, respuestas) | 355 | 389 |

Los dos IDENTICAL. Conclusión: los abortos del Z80 **sí** cambian los tramos
del 68000, pero solo en los casos 1-3; el caso 2 pasa una vez por captura
fuera del cuanto perfecto, y el 1 y el 3 no pasan en estas capturas aunque
pueden pasar. Puntos donde el Z80 tiene que estar al día: expiraciones del YM
(2,6-2,7 por fotograma), órdenes del 68000 (temporizadores de retardo cero),
tramos con cuanto perfecto (3,4-6,8 por fotograma), lecturas de la respuesta
(0,26-0,33), cambio de ROM de audio, reinicio y fin de fotograma: unas 8-11
llamadas por fotograma frente a 555-566.

### Implementación (`sched_lazy`, activa por omisión)

Hecha como se describe abajo, con el ciclo de inicio `s` de la instrucción que
aborta que da `snd_abort_start()` (carril C, da9866e). `SCHED_LAZY_DEFAULT`
(1) la activa; `HWCHAIN_LAZY=0` la apaga en el banco. Solo se abre ventana si
el Z80 tiene el gancho de abortos (`hwsnd.c`). `check_chain` corre
las capturas con vídeo y las de calendario con `HWCHAIN_LAZY=0` y `1`: las E/S y
las interrupciones del Z80 son idénticas bit a bit, y todo IDENTICAL.
chain_live: 3 396 729 → 110 470 llamadas al Z80 (16 049 ventanas rehechas).
En la N64 (`kof98.z64` en ares, media de 84 ventanas de 60 fotogramas, el
mismo attract): Z80 **14,67 → 3,32 ms por fotograma** (z80+ym menos ym), sin
errores (`k98_eager` / `k98_lazy`).

**Por qué el 68000 costaba el doble en `kof98.z64` que en el banco**
(investigación cerrada por el plan nativo, docs/PLAN_NATIVO.md; attract,
fotogramas 660-1320, ares, contadores de `TICKS` por componente en un
`kof_main.c` local; ms por fotograma): `cpu68k` (paso − vídeo) 29,07, de ello
68000 + capa de hardware fuera del planificador 9,25 (el banco: 8,6),
planificador 19,82 = Z80 6,94 (YM 4,12 dentro) + volcado de audio 2,10 +
**planificador solo 10,78**. Con el Z80 en el intercalador `line_run` no se
usa y `sched_vbl` da un tramo por línea y otro por cada expiración del
temporizador del uPD4990A (577 por fotograma en chain_live). Un `line_run`
dentro de la ventana perezosa (hasta la expiración del YM) lo dejaba en 2,28
ms, exacto (E/S del Z80 idénticas bit a bit en las 5 capturas, check_chain
IDENTICAL), pero no se fusiona: el plan nativo quita el planificador por
tramos (parche guardado fuera de git). Ni las páginas de la ROM, ni el
intérprete, ni las lecturas de la respuesta del Z80, ni `wlog` explican la
diferencia.

### Tramos sin efecto dentro de la ventana (`win_run`, Pulstar)

En Pulstar (fotogramas 12 000-12 060 de `chain_play_s1`) salen unos 950 tramos por fotograma, cerrados sobre todo por
las líneas y por el TP del uPD4990A a 4096 Hz. No se puede quitar ninguno de esos cortes, por dos motivos:

- En MAME cada vencimiento de un `emu_timer` cierra un tramo, y el corte decide cuándo ve el 68000 lo que hace el
  Z80: corre primero el 68000 hasta el fin del tramo y luego el Z80, y un `out ($0C)` que aborta solo se ve desde el
  tramo siguiente.
- El corte también decide la posición del 68000: su acarreo `21 d + f >= 83333333312` depende de `d`, la distancia
  desde el corte anterior. Con las líneas (`f = 0`) no hay acarreo, y por eso `line_run` es exacto sin Z80.

El TP no levanta ninguna interrupción: en `neogeo.cpp` 0.264 el uPD4990A solo llega al puerto 0x320000 (`tp_r` y
`data_out_r`). Aun así su `emu_timer` corta tramos.

`win_run` (`neo_sched.c`) toma esos tramos uno a uno, pero en un bucle propio y con las mismas funciones que `slice`
y `execute_timers`: `slice_target`, `slice_68k` (la posición del 68000 con su acarreo), `win_defer`, `slice_end` y
`timer_step`. Solo entra en la ventana perezosa (el Z80 diferido, sin repetición, sin cuanto perfecto, sin aborto ni
suceso del 68000 pendiente). Recorre los vencimientos sin función propia aquí (línea, flujo, las copias del
uPD4990A, DPV sin AUTOLOAD_VBLANK) y deja a `slice` todo lo demás: IRQ1, IRQ2, DPV con autoload, YM2610, retardo
cero, y un 68000 que no ha llegado. Si el Z80 aborta dentro de la ventana, `flush` la rehace tramo a tramo como
antes.

Comprobación en el host, `tools/check_native.sh` con `NATIVE_SCHED_CFLAGS="-DSCHED_WINRUN_CHECK"` y el Z80
recompilado (`NATIVE_Z80_RECOMP=build/z80/gen/pulstar_z80.c`):

- Cada tramo que `win_run` puede tomar se toma por las dos rutas desde el mismo estado, y se compara el estado entero
  del planificador: todo lo de `SNAP` más la ventana y la repetición.
- Sigue la ruta normal.
- `-DSCHED_COUNT` cuenta las llamadas y `-DSCHED_NO_WINRUN` quita `win_run`.

Ventanas abortadas (chain_play_s1, `-DSCHED_COUNT`, contadores de `flush`):
- Se cierran 122 728 ventanas con 21 361 286 tramos. De ellas, 45 486 abortan, con 8 722 977 tramos.
- El tramo del aborto cae pronto: de media en el 13 de unos 192, y el 61 % en el primer décimo.
- Por eso unos 8,1 M de tramos tomados pasado el aborto se tiran. Las rebanadas finales son 13 805 163.
- Probado y descartado: cerrar la ventana cada 32 tramos (`flush` y otra ventana).
  - En el host es exacto: mismas rebanadas, mismos abortos y framediff EQUAL BY FRAME.
  - Baja los tramos de ventana a 14,1 M, pero hay 480 439 cierres en vez de 122 728.
  - En ares (repetición de chain_play_s1, 45 bloques de 60 cuadros emparejados) sube cpu68k 1,36 ms por cuadro.
  - Cada cierre de más cuesta lo que unos 50 tramos: la entrada a `z80_exec`, `z_run`, `flush` y la ventana nueva en `slice_rest`.
- Guardar puntos de control dentro de la ventana solo ahorraría repetir los tramos anteriores al aborto: 592 223 en toda la captura (24 por cuadro). No compensa.

Ojo: sin `NATIVE_Z80_RECOMP`, el host corre el Z80 interpretado de `hwz80.c`. Ese no tiene el gancho de abortos, así
que no abre ventanas y no pasa por `win_run` (ni por `flush`). Lo que hace la N64 es la ruta con el Z80 recompilado.

### NMI del Z80 (`audionmi`, Pulstar `chain_game_s5`)

MAME 0.264 (neogeo.cpp): la NMI del Z80 sale de un `input_merger_all_high` con in0 = dato pendiente del
`soundlatch` e in1 = `audio_cpu_enable_nmi_w` (`in_w<1>(BIT(~offset,4))`, puertos 08/18). Cada `in_w` es un
`synchronize()` (temporizador de retardo cero), y la salida del merger otra vez (`set_input_line`). Vencen por
hora: la de una escritura del 68k es su `time()` (base del tramo) y la de un acceso del Z80 su hora local; el
`synchronize` hecho dentro de un tramo corta el tramo de la CPU que corre.

- `generic_latch` solo llama a su salida cuando cambia `m_latch_written`; leer el puerto 0 la pone a 0.
- Estado al encender: `m_initval` todo alto, `machine_reset` `in_w<1>(0)` y el `init_callback` del latch
  `in_w<0>(0)`: 0.
- El modelo (`snd_cpu.c` `mg_in`/`mg_update`/`nmi_input`, igual en `hwz80.c`) usa `sched_z80_sync` con la hora
  del ciclo del Z80 o, desde un temporizador, `sched_zero_time()` (la `time()` del callback). La NMI se toma en el
  flanco de subida.
- Medida (MAME instrumentado, registro del latch y del merger): desde la hora 13258478048 (fotograma ~65400) la
  lectura del puerto 0 (in_w<0>(0) a la hora 061) vence después de la escritura del 68k (in_w<0>(1) a la 048): queda
  in0=0 con el latch escrito y el Z80 no atiende más órdenes. El modelo anterior las atendía (orden 03 → 0x30/0x3F
  al registro 0x27), la fase del temporizador del YM cambiaba hacia el fotograma 67546 y el tramo cortado por
  `fm_timer_handler` en el fotograma 15207 de `chain_game_s5` no salía: el 68k tomaba la IRQ2 una instrucción antes.
- `tools/recompz80.py` cierra las tiradas rápidas también en las IN, para que el Z80 recompilado aborte donde el
  intérprete.

### Diseño

* Con `pq_on`, o con un evento del 68000 pendiente (`evq`, `ab_n`, cola de
  retardo cero), o en una expiración del YM: como hoy, tramo a tramo.
* Fuera de eso, `slice()` no llama al Z80: anota el `target` y guarda una
  foto del estado del planificador (temporizadores, colas, base, `pos`,
  `vbl_pos`, cuanto) al abrir la ventana. Al cerrarla (siguiente punto de la
  lista de arriba) se corre el Z80 de una vez hasta el último `target`: sin
  aborto el resultado es el mismo que tramo a tramo (`snd_run_slice` hasta
  `floor(T / periodo)` desde un ciclo exacto acaba en la misma frontera de
  instrucción, y las interrupciones solo entran en los puntos de la lista).
* Si aborta en `z`: la respuesta (`hwsnd` ya la apunta con su ciclo) y el
  cambio del YM pertenecen al primer tramo de la ventana cuyo presupuesto
  `floor(T / periodo)` pasa del **ciclo de inicio** de la instrucción que
  aborta; se vuelve a la foto y se rehacen los tramos de la ventana con el
  aborto puesto en ese tramo (los del 68000 son baratos; el Z80 no se repite).
  Falta ese ciclo de inicio: `snd_cpu` da el ciclo de la escritura de E/S
  (`out` llama a `z80_out` y después cobra `m_iorq_cycles`), y el desfase
  hasta el inicio depende del código de operación (`out (n),a` 7 ciclos,
  `out (c),r` 8, `outi`/`otir` más). Pedido al carril C: que `snd_cpu`
  exponga el ciclo de inicio de la instrucción que aborta (o el código de
  operación), sin cambiar nada más.
* El tramo del aborto: `snd_run_slice` ejecuta una instrucción si empieza
  antes del presupuesto (`m_icount > 0`), así que el aborto cae en el primer
  tramo con `z_time(s + 1) ≤ T`, `s` el ciclo de inicio. Sin rehacer, el
  tramo equivocado cambia si una lectura posterior de la respuesta la ve
  (caso 2: la cabeza en `z` corta o no el tramo del 68000).
* Las ventanas no pueden cruzar llamadas que cambian el estado fuera de
  `slice()` (`rtc_refresh`, `ab_*`, `evq`, cuanto perfecto, reinicio):
  volver a la foto perdería esos cambios. Se cierra la ventana al final de
  cada llamada que corre tramos. Eran muchas: `sched_advance` iba 122
  (attract) a 222 (combate) veces por fotograma, y no por las escrituras del
  calendario sino por las **lecturas del byte bajo de 0x320000** (la BIOS
  sondea ahí el bit TP del uPD4990A), que pedían la respuesta del Z80 sin
  usarla. Ahora `neo_hw.c` pide la respuesta solo si se lee el byte alto
  (soundlatch2 está en `umask 0xff00`), y una escritura del calendario que no
  cambia ningún temporizador no corre el planificador (`sched_rtc_changed`,
  `sched_advance_stale`). Exacto porque `slice()` da los mismos pasos cuando
  quiera que se le llame hasta un ciclo: `sched_advance` baja de 735 117 a
  1735 llamadas en chain_live (0,29 por fotograma) y de 732 181 a 1320 en
  chain_pv_cmb, ambas IDENTICAL.
* Validación: `check_chain` IDENTICAL en todo (chain_live7300 incluida) y
  `SCHED_STATS` con las mismas cuentas de casos 1-3; coste del Z80 en
  `kof98` (`z80_ticks` de `kof_main.c`) antes y después.

## 9. Intérprete de respaldo (`tools/recomp/m68k_interp.h`)

Ningún PC sin traducir para el juego: `recomp_step` pasa al intérprete todo
PC que el código recompilado no tiene (no traducido, no inicio de
instrucción de un trozo, código de RAM que no es una variante conocida) y el
intérprete corre instrucciones hasta que la siguiente tiene código
recompilado, y vuelve allí. Va incluido al final del fichero principal
generado (`#include "m68k_interp.h"` con `RECOMP_IRQCHECK`), así que todo lo
que enlaza el código recompilado lo lleva sin cambiar el Makefile
(`-DRECOMP_NO_INTERP` lo quita). En la N64 son 21,5 KB de texto.

* Semántica: la del núcleo 68000 de MAME 0.264 (BSD-3-Clause, Olivier
  Galibert; THIRD_PARTY.md) al nivel de instrucción, la misma que el código
  recompilado: decodificación de `tools/m68k.py`, tiempos de
  `tools/m68k_cycles.py` (parte fija al empezar, partes de datos en el mismo
  punto), y los mismos accesos al bus en el mismo orden que el C de
  `Gen.insn` (MOVE.L a -(An) y MOVEM a -(An) palabra baja primero, CLR/Scc/MOVE
  from SR leen antes de escribir...). El núcleo de MAME es una máquina de
  estados de microcódigo de 4 MB generados, que no cabe en la N64 (unos
  130 KB libres en `kof98`); sus tiempos de acceso ya están en las tablas
  `irqt_*` que usa la capa de hardware, que dependen del código de operación y
  no del PC, así que valen igual para lo interpretado.
* Encuestas: como `CHK`, al inicio de cada instrucción si `R.left <= 0`
  (`recomp_irq_poll`), con `R.ipc`/`R.ileft` de la anterior; la lectura no
  mapeada que devuelve la palabra siguiente usa la longitud que da el
  intérprete (`m68k_interp_pc/len`).
* Excepciones y encuestas fallidas acaban la ejecución como en el código
  recompilado (`M68K_EXC` marca `m68k_exc_raised`, para que `recomp_step` no
  reinterprete).
* Cuentas: `m68k_interp_insns`, `m68k_interp_runs` (hwchain las imprime).
* Prueba (`check_chain.sh`, «seeds-only code»): código generado solo con las
  semillas (1713 instrucciones, el camino de reinicio de la BIOS), todo lo
  demás interpretado; IDENTICAL en chain_pv_cmb (61 M instrucciones
  interpretadas), chain_live (107 M), chain_live7300 con Z80 y calendario
  (122 M) y chain_kyo_iori del carril C (83 M). Con el código de tr_attract
  solo: chain_pv_cmb IDENTICAL con 5,05 M interpretadas.

### Cobertura del código traducido

* `recomp68k.py --static` (activo en `check_chain.sh`; `STATIC=` lo quita):
  además de lo que vieron las trazas, el código al que llevan los inmediatos
  largos y los operandos absolutos o relativos al PC de LEA, PEA, JMP, JSR y
  MOVE de las instrucciones traducidas (continuaciones guardadas como
  `move.l #rutina,(a4)`), y lo que se alcanza desde ahí, hasta que no entra
  nada nuevo. Se descarta un candidato si su código toca una palabra ilegal
  o de línea A/F, o se solapa con otra instrucción con otra alineación (cada
  PC tiene una sola decodificación). 37 120 instrucciones de las trazas + 28 927 estáticas = 66 047; el código
  solo estático va en trozos propios (nunca mezclado con el de las trazas), así
  que sus grupos de superposición no se cargan nunca y los demás quedan
  igual. Código que no se ejecuta solo cuesta cartucho.
* Trazas: `tr_live14000` (attract hasta el fotograma 14 000 con la fecha
  fija de `tools/mame/fixtime.c`: 2588 PCs que `tr_live7400` no tiene, entre
  ellos 0x0925ee) como cobertura, y `tr_kyo_iori` (carril C) también como
  fuente de código caliente: el combate Kyo-Iori cargaba 7,2 superposiciones
  por interrupción en su parte estable (desde la 2200) y pasa a 0,051, con 690
  instrucciones residentes más, y chain_kyo_iori entra en el perfil de las
  superposiciones sin parte propia (con ella, los dos combates se disputan las
  ventanas: 0,030 y 0,117 en vez de 0,003 y 0,051). Cargas por interrupción en
  la parte estable: chain_pv 0,010, chain_pv_cmb 0,003, chain_live 0,046,
  chain_kyo_iori 0,051.
* Las tablas `recomp_insn_pc` / `recomp_insn_len` (longitud de cada
  instrucción traducida, para la lectura no mapeada) ya no se generan con el
  intérprete: `m68k_insn_length` decodifica cualquier PC. Eran 5 bytes por
  instrucción en RAM de la N64 (180 KB con 36 055; 330 KB con `--static`).
* Instrucciones interpretadas con el código completo: 0 en todas las capturas
  (chain_pv, chain_pv_cmb, chain_live, chain_live7300, chain_kyo_iori).

## 10. Hacia el modo nativo (N1): verificación por fotograma y hardware

* `src/native/nram.h`: la RAM de trabajo por puntero directo (`NEO.ram`,
  big-endian en memoria, accesores `RD8/16/32`, `WR8/16/32`) y las direcciones
  con nombre de SYMBOLS.md. `src/native/framedump.h`: volcado NFD1 de cada
  fotograma (líneas de 16 bytes de RAM que cambian, accesos al hardware de
  0x300000-0x401fff y escrituras a 0x200000-0x2fffff); `hwchain` lo escribe
  con `HWCHAIN_FRAMEDUMP=archivo`.
* `tools/framediff.py compare CAPTURA VOLCADO`: compara en cada IRQ1 la RAM
  (`e*_ram.bin`, entera, pila incluida; `--stack LO-HI` solo diagnostica) y, por fotograma, el
  latch (0x320000), LSPC, paletas, entradas y lecturas del contador de
  líneas. chain_live con el código recompilado: «EQUAL BY FRAME».
  `framediff.py irqs CAPTURAS` clasifica dónde cae cada IRQ1 (PC del marco de
  excepción): en el bucle de espera (0x00a142/6, 0x00a180/4, `tst.b
  (10117,a5)`), a mitad de trabajo o en la BIOS. chain_play: 10 337 en
  espera, 128 a mitad, 123 en la BIOS; chain_live7300: 6220 / 546 / 123
  (0x1008ac-b0, código en RAM, 464 de ellas). El original sí desborda el
  fotograma en las transiciones: el modo nativo tiene que reproducir dónde
  cae la IRQ en esos casos.
* LSPC: ninguna escritura a 0x3C0008/A (temporizador) en ninguna captura;
  0x3C0006 se escribe con 0x0000, 0x0300, 0x0500, 0x0800 y 0x4000 (velocidad
  de la autoanimación; el bit 4, IRQ2, nunca). kof98 no usa la IRQ2. Sí lee
  el contador de líneas (0x3C0006): 0x0A83BC (rutina 0x0A836C, unas 22 por
  fotograma, solo actúa entre las líneas 64 y 224 y escribe 0x380001 por
  0x0A8458), 0x0033A8 (el generador de números aleatorios suma el contador)
  y 0x009E96 (rara). Esas lecturas dependen del ciclo dentro del fotograma:
  el modo nativo tiene que dar la línea exacta, calculada con los ciclos del
  camino (`m68k_cycles.py`).
* uPD4990A: el juego (código < 0x200000) no lee nunca 0x320000/1. Lo lee la
  BIOS: C11D9C (espera un flanco del bit 6, TP, solo en el arranque, antes
  del fotograma 122), C12CDA (lectura en serie de la fecha, bit 7, hasta el
  fotograma 512), C12028 y C11FB2 (arranque) y C12768 (una vez por VBlank en
  el gestor de la BIOS: monedas y servicio; el bit 6 sale 0 y 1 a partes
  iguales y solo se guarda en bruto en 0xD00021/0xD00022, la RAM de
  respaldo; lo que se usa son los bits de moneda y el 2, servicio). No hay
  lecturas del TP a mitad de fotograma fuera del arranque.

* Modo nativo, primera versión (`tools/native_funcs.py`, `tools/native68k.py`,
  `tools/recomp/native_rt.h`; `hwchain` con `-DNATIVE`). Cada subrutina 68000
  que alcanzan las trazas es una función C (`nf_XXXXXX`): JSR/BSR son llamadas
  C, RTS un `return`; la dirección de retorno se sigue apilando (la pila es RAM
  de trabajo) y cada llamada comprueba que el RTS volvió a ella. Si no, o la
  rutina tiró el retorno de quien la llamó (0x03bf5a `tst.l (a7)+`) y se
  vuelve un nivel más, o saltó con RTS a una dirección que apiló ella misma
  (0x0f62a6: continuación 0x0f6276 y código en RAM 0x10fc00) y ese código
  sigue en el mismo nivel (`nat_continue`). Son entradas también los
  destinos de JMP absoluto (USER 0x000122, SYSTEM_RETURN 0xc00444) y las
  direcciones de código que toman LEA/PEA. 2250 funciones, 41 775
  instrucciones (72 868 emitidas: el código compartido se repite).
  Tiempo: cada bloque básico resta sus ciclos fijos de una vez; los puntos de
  control (entrada, cabeceras de bucle, vuelta de cada llamada, destinos de
  tablas de saltos, la instrucción tras escribir SR) comparan la cuenta con
  lo más que puede gastar el código hasta el siguiente punto; si cabe un
  sondeo de interrupción antes, sigue el intérprete instrucción a instrucción
  con el sondeo exacto, la IRQ se toma ahí y su gestor corre nativo, y se
  vuelve al código nativo en el siguiente punto con margen. La RAM de trabajo
  va directa (nram.h); el resto, por el bus con el ciclo de inicio de la
  instrucción y el orden del acceso dentro de ella. Resultado en el host:
  IDENTICAL en chain_live, chain_live7300, chain_play, chain_kyo_iori,
  chain_pv y chain_pv_cmb (cada IRQ en el mismo ciclo e instrucción, todas
  las E/S iguales) y framediff «EQUAL BY FRAME» en chain_live. Instrucciones
  que aún pasan por el intérprete: 27 871 en chain_play (10 588 IRQ), el
  bucle de espera del arranque de la BIOS (C008AC) en chain_live y el código
  en RAM (0x1008ac) en chain_live7300.

* Modo nativo en la N64 (`kof98-native.z64`, `src/native/nat_nhw.c` sobre el
  `nhw` del carril B). Las escrituras calientes (VRAM 0x3C0000/2/4, paletas
  0x400000, watchdog 0x300001) van directas a las funciones en línea de
  `nhw.h` con el ciclo `istart + K` (K, el desfase del microcódigo de MAME que
  conoce el generador; `native_rt.h` `nat_w16_hot`); el resto pasa por
  `mr*/mw*` del pegamento, que solo rearma el sondeo si `nhw_irq_at` se movió.
  En el host (`tools/check_native.sh`) cada captura sale «EQUAL BY FRAME».
* Superposiciones del código nativo (`tools/native68k.py --hot
  build/native/hot.txt --ovl-dir build/native/ovl`). `tools/native_hot.sh`
  cuenta en el host, por función, en cuántas IRQ corre (`NAT_HOTPROF`) en
  chain_live, chain_live7300, chain_play, chain_kyo_iori y en 30 000 IRQ del
  attract sin mandos desde el encendido (lo que corre el cartucho solo, con
  sus combates de demostración posteriores; solo perfil), y deja residentes
  las que corren en al menos el 0,5 % de las IRQ de alguna (766) y las que no
  caben en un grupo (55). Las otras 1674 van en 462 grupos de funciones
  vecinas (16 000 caracteres de C como mucho, ≤ 8 KB de código; `ovl_NNN.c`),
  cada uno enlazado en su ventana (grupo g, ventana g mod 32, 32 ventanas de
  8 KB) por `tools/link_cpu_overlays.py` en el `novl.bin` del romfs
  `build/kof98/romfs-native` (el de producción más ese archivo). En el
  programa principal (`main.c`) queda un trozo por función fría que carga su
  grupo (DMA PI) y llama a su entrada. Desde un grupo, toda llamada fuera de
  él pasa por un trampolín residente (`nat_ovl_x`, `nat_ovl_pc`,
  `nat_ovl_cont`) que vuelve a cargar el grupo en su ventana antes de
  regresar, porque esa llamada puede haber traído otro grupo a la misma
  ventana; `nat_exact` hace lo mismo tras cada llamada anidada (sus tablas de
  puntos de control están en el grupo). El enlace rechaza cualquier `jal` de
  un grupo a otra función o a `nat_call_pc` / `nat_continue` (`--no-call`).
  En el host (`NATIVE_OVL=1 tools/check_native.sh`, grupos enlazados y
  residencia simulada): «EQUAL BY FRAME» en las cuatro capturas; en las
  30 000 IRQ del attract, 2882 cargas (≈11 MB, 0,07 ms por fotograma a
  5 MB/s). Elegido frente a umbral 1 % y 8 ventanas de 32 KB (ares: 3-4,5 ms
  por fotograma de cargas en la demo) y a umbrales menores (más huecos de
  sprites perdidos que tiempo ganado). En ares (`kof98-native.z64
  KOF_BENCH_AUTO=1 KOF_BENCH_FRAMES=5400`): `cache_slots=923`; combate de
  demostración (fotogramas 4860-5400, medianas de cada 60): NAT 13,7-15,6 ms
  (máx. 30-37), NHW 1,0-1,1, VID 8,9-9,4, RSP+RDP 6,8-7,1, velocidad 55-60 %;
  cargas de superposición 31-58 ms cada 300 IRQ (≈0,1-0,2 ms por fotograma).
  Pendiente: en el arranque hay fotogramas de 0,5-1,6 s de NAT (fotogramas
  180, 300 y 420, antes de la demo; no son cargas ni el intérprete).
  `novl.bin` comprimido (`KOVZ`, como `ovl.bin`): cada grupo aparte con el
  nivel 2 de libdragon (`tools/asset_blocks.c ovl`, que ahora toma como sitio
  las ventanas que ocupa el grupo, una o varias; `ovl.bin` sale idéntico
  byte a byte). `nat_ovl_fetch` lo lee al final de esas ventanas con la DMA PI
  asíncrona y lo descomprime en el sitio mientras llega. Con la generación
  de 29d98bf: 6 895 344 → 3 063 005 bytes, 1 grupo crudo; archivo
  6 913 776 → 3 092 768 (−3,82 MB). Coste en ares (chain_playv hasta 2700,
  las mismas 455 cargas, 2,8 MB descomprimidos): 1275 µs por carga sin
  comprimir y 1625 µs comprimido (+27 %: la descompresión va más despacio
  que la DMA). Carga máxima en una IRQ: 20 cargas y 25,5 ms en las 300
  primeras IRQ (el arranque); después, como mucho 11 cargas y 16,5 ms
  (`KOF NATOVL ... max_us_per_irq`). Sin cambio en ciclos ni RAM
  (`make test-native-ares`: 0/0, 3/3 imágenes).
  El formato se elige al compilar con `make NAT_OVL_LEVEL=N`:
  - 2 (por omisión): aPLib, magia `KOVZ`;
  - 1: LZ4, `KOV1`, con `decompress_lz4_full_inplace` detrás de la DMA, como
    `asset_load`;
  - 0: cada grupo tal cual, `KOV0`, solo la DMA PI.

  `nat_nhw.c` se compila para ese nivel (`NAT_DIAG`) y comprueba la magia.
  Con el nivel 2, su código objeto es idéntico al anterior.
  `OVL_WINDOWS=N tools/gen_native.sh` cambia el número de ventanas (32 por
  omisión). `kof98-native-ovllog.elf` se enlaza con el mismo `hot_layout.ld`
  que la ROM del bench.
  Bench largo de dev 47ff528 (AUTO 4860, 12 300 fotogramas, `hot_layout.ld`
  05dd10df; cargas desde la IRQ 5100, `KOF NATOVL`): 1791 cargas en los tres
  niveles. aPLib: 3309 ms (251 µs por KB descomprimido), `cpu68k` 14 526 µs.
  LZ4: 1977 ms (150 µs/KB), 14 470. Crudo: 2655 ms (202 µs/KB, la DMA PI
  sola), 14 488. `novl.bin` 3,06 / 4,21 / 6,91 MB.
  El registro de cargas (`kof98-native-ovllog.z64`,
  `tools/ovllog_report.py`) muestra que 1796 de las 1816 cargas de 4920-17100
  eran vueltas: el grupo al que vuelve una llamada (o una ejecución exacta)
  tras ser expulsado por la función llamada o por la IRQ. Sobre todo
  0x009c14 (717), que ocupa las ventanas 7 y 8 y se alterna con las
  funciones que llama en esas ventanas. El perfil de superposiciones
  (`NAT_HOTPROF`) solo contaba la entrada en la función. Desde ahora
  `native68k.py` pone `NAT_BACK(k)` tras cada llamada y tras `nat_exact`, y
  `native_rt.h` lo cuenta como otra entrada de la función k en esa IRQ. Sin
  `NAT_HOTPROF` no genera código. Los grupos se reparten por el tamaño del C
  sin esas marcas, así que con el mismo perfil salen los mismos grupos.
  Con el perfil nuevo (`HOT=1 tools/gen_native.sh`), 0x009c14 queda
  residente. Las 7 `check_native` dan «EQUAL BY FRAME» y
  `make test-native-ares` da 0/0 y 3/3 imágenes (`cache_slots` 757 → 695 en la
  ROM de chequeo). Bench (nivel 2): 1791 → 729 cargas, 3309 → 1252 ms;
  `cpu68k` 14 526 → 14 172 µs (mediana 14 102 → 13 817); combates 13 591 /
  13 769 µs; `cache_slots` 857 → 794.
  Con LZ4 (nivel 1): 762 ms; `cpu68k` 14 141 (mediana 13 710); combates
  13 429 / 13 679 µs. El nivel 1 pasa a ser el de omisión. Con 48 ventanas
  y LZ4 hay 667 cargas en 501 ms, pero `cpu68k` da 14 197 (dentro del
  margen del bench) y `cache_slots` baja de 794 a 716: se quedan las
  32 ventanas.
  Picos de las cargas desde la IRQ 5100 (`max_per_irq` y `max_us_per_irq`
  de las líneas `KOF NATOVL`):

  | Variante | Máx. cargas en una IRQ | Máx. ms en una IRQ | Bloques de 300 IRQ con más de 5 |
  |---|---|---|---|
  | aPLib | 14 | 21,1 | 16 de 39 |
  | LZ4 | 14 | 13,1 | 16 de 39 |
  | Crudo | 14 | 18,9 | 16 de 39 |
  | `NAT_BACK` + aPLib | 12 | 16,0 | 13 de 39 |
  | `NAT_BACK` + LZ4 | 12 | 9,6 | 13 de 39 |
  | `NAT_BACK` + LZ4 + 48 ventanas | 11 | 8,1 | 12 de 39 |

  La release comprueba el perfil y el orden que usa: el Makefile lleva en
  `NAT_PROFILE_MD5` los md5 de `hot.txt`, `ovl_prof.txt`, `ovl/groups.txt`
  y `hot_layout.ld`, y `kof98-native-release` para (`nat-profile-check`) si
  no coinciden. `HOT=1 tools/gen_native.sh` los reproduce byte a byte.
  Orden nuevo (`tools/hot_layout.sh`, que ahora usa cubos de 64 bytes,
  `NAT_ZPROF_SHIFT=6`: con los residentes de `NAT_BACK`, el build `NAT_ZPROF`
  se quedaba con 623 huecos y paraba en el fotograma 131 con la caché de
  sprites llena; así le quedan 709). Perfil del combate 2 sin orden: código
  generado 57,9 %, ayudantes del bus 24,8 % (`nat_w16_bus` 12,2 %; su cubo
  0x100-0x13f, el fallo de la línea de VRAM y del registro de escrituras,
  5,9 %), `sync` del uPD4990A 3,95 %, nhw 3,7 %. Bench sobre c445fd9 (dev
  59c1975 con lane-a): con el orden viejo 05dd10df, `cpu68k` 14 311 µs
  (mediana 13 889), combates 13 656 / 13 848; con el nuevo ad3b3fe6,
  13 868 (13 664), combates 13 332 / 13 551.
  Probado y descartado: escritura directa a los puertos de VRAM en
  nf_00639A, el bucle que vuelca la lista de sprites. Los `nat_w16` de esa
  función pasaban a `nat_w16v`, que con la dirección exacta 0x3c0002 (o
  0x3c0000) llama en línea a `nhw_vram_data_w` (o a `nhw_vram_addr_w`) con
  el mismo ciclo, `R.left` y `R.ileft`, sin `nat_w16_bus`. Las 7
  `check_native` daban «EQUAL BY FRAME» y `make test-native-ares` 0/0 y 3/3.
  Pero el texto creció 26 KB (72 sitios en línea) y `cache_slots` bajó de
  794 a 763. Bench (`d4ed3c8e`): `cpu68k` 14 179 (mediana 13 778), combates
  13 371 / 13 719, frente a 13 868 (13 664) y 13 332 / 13 551 sin el cambio.
  Del cubo caliente de `nat_w16_bus`, lo que cuesta es el fallo de la línea
  de VRAM (68 KB) y del registro, no el despacho. Según el carril B, quitar
  `w->old` no evita el fallo, porque el store a `vram[o]` cae en la misma
  línea, y la VR4300 no tiene prefetch de dcache.
  Probados y descartados también (misma referencia, 13 868 / 13 332 / 13 551):
  - Llamar a `nat_*_bus` a través de un stub en asm que conserva registros,
    para que GCC no guarde en la pila los locales vivos en los caminos
    lentos. El stub guarda t4-t9 y ra, con un marco de 96 bytes, y el 5.º
    argumento va en 32($sp). El inline asm declara como destruidos $1, $3,
    $8-$11, $31, hi, lo, memory y $f0-$f19. Los GREGS y `nat_rb` tienen que
    ser operandos "+r": sin eso, GCC reutiliza `g_left + n` calculado antes de
    la llamada, el juego diverge y salen 899 cargas de overlay en lugar de
    729. Corregido eso, `make test-native-ares` da 3/3, `ram_bad` 0 y 742
    slots. Los accesos a sp de las 50 funciones calientes bajan de 12 884 a
    3 823 en estático, pero el bench no mejora: `cpu68k` 14 049, combates
    13 232 / 13 507. Guardando también $3 y $8-$11 sale 14 475. Con la
    preparación de la llamada en `.text.unlikely` sale 14 199, con 89 KB más
    de texto, y la ROM de check se queda en 609 slots («sprite cache full»).
    Los spills ya estaban en los bloques lentos: el camino rápido no paga por
    ellos.
  - -O2 (`optimize("O2")`) solo en las 72 funciones generadas con más
    muestras ZPROF: `cpu68k` 13 916 (mediana 13 662), combates 13 186 /
    13 598, 65 KB más de texto y 732 slots en la ROM de bench.
  - Guarda de A5 por función: según los contadores dinámicos de
    chain_kyo_iori, son 1 317 accesos rápidos por interrupción, unos 28 µs de
    comparaciones. No compensa el cuerpo doble. La ruta de P ROM y banco sin
    pasar por la glue ya existía (`nat_rq16` en `nat_r*_bus`).
* A mano (`tools/recomp/nat_hand.h`), el método de Metal Slug X64
  (docs/NATIVE_BACKEND.md allí). Algunas rutinas calientes se leen del
  código 68000 de la ROM y se escriben otra vez como C compacto: registros
  en locales, una sola comprobación de direcciones para toda la función y
  sin glue por instrucción. Dan la misma RAM, los mismos registros, las
  banderas y la misma cuenta de ciclos, camino a camino. Ningún dato de la
  ROM va en el fuente: solo direcciones 68K y constantes de instrucción.
  Las tablas se leen de la ROM en ejecución, como en la generada.
  `tools/native68k.py` lee las líneas `NAT_HAND_FN(XXXXXX)` y, si la
  función es residente, la generada pasa a llamarse `nf_XXXXXX_g`. Queda
  como respaldo exacto para lo que la guarda de la escrita a mano no
  cubre: A5 distinto de 0x108000, direcciones fuera de la RAM de trabajo y
  ciclos restantes menores que el tramo de la entrada, sin puntos de
  sondeo dentro.
  Verificación: `NAT_HAND_DIFF=1 tools/check_native.sh` repite cada llamada
  del camino a mano con la generada desde el mismo estado (R, GREGS,
  `nat_ret`, la RAM de trabajo y el registro de llamadas al bus) y compara
  todo. Con `NAT_HAND_FUZZ=N` hace además N ejecuciones por llamada con las
  palabras que lee la función cambiadas al azar, la mitad de las veces a
  valores límite, y sin hacer las escrituras al bus; así cubre los caminos
  que las capturas no recorren.
  Piloto: 0x5E06 (la posición en pantalla con el escalado de 0x6118) y
  0x6816 (la preparación por tira del montador de sprites). En las 7
  capturas, más de 367 681 y 299 358 llamadas reales y unos 2,7 M estados
  al azar, todo igual (todos los caminos). Las 7 `check_native` «EQUAL BY
  FRAME» y 3 con overlay. Texto N64: 3 172 → 880 B y 2 272 → 696 B (la
  generada queda fuera de la zona caliente; el elf, +1,5 KB). Bench sobre
  92a538c: `cpu68k` 13 736 → 13 649 (mediana 13 488 → 13 410), combates
  13 275 / 13 594 → 13 184 / 13 450, mismos 701 slots y 729 cargas NATOVL.
  Tanda 1: 0x5F24 (el bucle de objetos del montador de sprites), 0x60E0,
  0x6118, 0x608A y 0x630E. Las que tienen puntos de control (tablas
  `labs_`) no pueden ir en línea: son `nf_XXXXXX` directamente (`NH_DEF`,
  `NH_OK`, `NH_NO`), sin la llamada de un envoltorio, en la sección de la
  generada (`NH_SECT`), y su respaldo exacto es `nf_XXXXXX_g`. Las lecturas
  fuera de la RAM pasan por `nat_r*_bus` como en la generada. Cada bloque va
  bajo `#ifdef NAT_HAND_K_XXXXXX`, de modo que solo se compila si el
  generador la trata como escrita a mano. `NAT_HAND_OFF=5F24,...` (entorno
  de `tools/gen_native.sh`) deja la generada para medir una frente a otra.
  `NAT_HAND_FUZZW=1` hace reales las escrituras de los estados al azar
  (para el cambio de banco de 0x5F24). Verificación: en las 7 capturas,
  todas las llamadas iguales y los estados al azar iguales (0x6118:
  115 165 llamadas y 343 674 estados en chain_play; 0x5F24 con
  `NAT_HAND_FUZZW`: 29 485 estados). Las 7 `check_native` «EQUAL BY FRAME»;
  `make test-native-ares` 3/3, `cycles_bad` 0, `ram_bad` 0. Texto N64:
  24,4 KB → 9,8 KB. Medida con el ares de reparto de ciclos del carril B
  (bench, combate 2, fotogramas 9 900-12 100, el resto del código en las
  mismas direcciones que la generada): las cinco funciones pasan de 1 210
  a 1 082 µs por fotograma (`ins` de 0x5F24, 107 → 55); con las que
  llaman y las del bus, de 4 577 a 4 505. El relleno de icache casi no
  baja (0x6118: 348 → 333 µs): el bucle de sprites ejecuta 776 líneas de
  32 B (24,8 KB, 330 de 0x639A) en una icache de 16 KB de correspondencia
  directa, y 242 conjuntos son compartidos. El bench, con su ruido de
  ±57 µs, no resuelve la diferencia.
  0x639A a mano: las dos rutinas de la tabla de 0x63a8 (leída de la P ROM
  en ejecución, por 25790(a5)) que más corren en los combates, 0x644a y
  0x67ae, y el final común 0x687a; cualquier otra entrada ejecuta la
  generada desde el principio. Los estados al azar apuntan a6 a la RAM de
  trabajo con datos al azar (el contador de 25786(a5) sale del primer long
  de (a6)+, así que el BCS de 0x6490 solo se alcanza así). En las 4
  capturas comparadas con `NAT_HAND_ONLY=00639A` (chain_play: 62 676
  llamadas y 146 542 estados al azar), todo igual y los 7 caminos; d7 y
  las 7 `check_native` «EQUAL BY FRAME»; `make test-native-ares` 3/3,
  `cycles_bad` 0, `ram_bad` 0.
  P2 (propuesta del carril B): `nat_w16_bus` llama directamente a
  `nhw_vram_data_w` para 0x3c0002 con offset de microcódigo conocido, y a
  `nhw_vram_addr_w` / `nhw_vram_mod_w` para 0x3c0000 / 0x3c0004, sin marco
  de pila ni el ida y vuelta de la cuenta (`R.left`): esas escrituras no
  mueven ningún sondeo, y el camino lento de `nhw_vram_data_w` (fin de
  fotograma) no lee la cuenta. `nat_w32_bus` hace lo mismo con un long a
  0x3c0000. Los ayudantes de escritura reciben `acc` antes que `ipc`, para
  que los cuatro argumentos del camino rápido vayan en registros. Mismo
  ciclo (`nat_acyc`) que antes. 7 `check_native` y d7 «EQUAL BY FRAME».
  Medida con el ares de reparto de ciclos (combate 2, fotogramas
  9 900-12 100, orden ad3b3fe6), código de la CPU (`nf_*`, `nat_*`,
  `nhw*`) en µs por fotograma: tanda 1, 9 072; con P2, 8 939; con P2 y
  0x639A, 8 517 (0x639A, 601 → 424 más 35 de la generada; `nat_w16_bus`,
  1 503 → 1 364).
  0xAD6C a mano (`nat_hand.h`): cada fotograma pasa los registros de tiras de
  14528(a5) al LSPC con dos bloques de Duff de 32 `move`. Mismos puntos de
  comprobación, ciclos (cada tramo se resta en su punto, como la generada),
  banderas y accesos al bus (`il`, `ipc`, `acc`); un salto a una dirección
  que no es punto de comprobación va a `nat_call_pc`, como en la generada. Su
  fuzz solo usa cuentas cuyo destino es un punto de comprobación. d7:
  `chain_play`, 10 352 llamadas a mano iguales y 31 056 estados al azar
  (caminos 5); las 7 `check_native`, sin y con `NAT_HAND_DIFF=1
  NAT_HAND_FUZZ=3`, «EQUAL BY FRAME».
* Bucles de espera en el intérprete (`nat_exact`): el juego copia código a la
  RAM y espera en 0x1008ac (`tst.b $7e8c(a5); bne`) a que la IRQ borre la
  marca; sin función nativa, iba instrucción a instrucción (33,9 M
  instrucciones en 30 000 IRQ del attract, ≈270 ms por fotograma en la N64).
  Un bucle de dos instrucciones, TST de un registro o de la RAM de trabajo y
  Bcc tomado hacia él, repite valor, banderas, salto y ciclos mientras no
  caiga un sondeo, así que sus pasadas con R.left aún positivo van en una
  resta, hasta la pasada en que cae el sondeo (0,63 M instrucciones).
  chain_live y chain_live7300 (464 IRQ en ese bucle) «EQUAL BY FRAME». Los
  contadores del intérprete (`m68k_interp_insns/runs`) cuentan `nat_exact`.

* Velocidad del código nativo (carril A, `kof98-native.z64 KOF_BENCH_AUTO=1
  KOF_BENCH_FRAMES=5400` en ares; mediana de las medianas de NAT de cada 60
  fotogramas; combate de demostración 4860-5400, attract 400-4800):
  - Base dcaf503: combate 15 210 µs, attract 14 410 µs, BENCHSUM NAT 14,4.
  - 996c2ed, accesos relativos a A5 en una carga o escritura: el juego fija
    A5 = 0x108000 (`lea $108000,a5` en 0x009c1a, 0x00a3f0 y 0x00a47e) y la
    base de la RAM en s7 apunta a 0x108000 (`NEO.ram + 0x8000`), así que
    `d16(a5)` es un `lb/lh/lw` con d16 de desplazamiento. Si A5 vale otra
    cosa (la BIOS: 0x10f300 o 0), el camino general de siempre. Combate
    14 810 µs (-2,6 %), attract 14 139 µs.
  - 4182552, lecturas relativas al PC: MAME 0.264 lee el operando fuente de
    `(d16,PC)`, `(d8,PC,Xn)` y MOVEM desde ahí por `m_opcodes`
    (m68000-sdf.cpp, p. ej. `move_w_dpc_adr32_df`), no como acceso de datos.
    El código generado (`mrp8/16/32`) y `ix_src` del intérprete ya no les
    dan índice de acceso ni desfase de microcódigo; arregla el UNMODELLED de
    0xC190C8 (`move.w ($c17060,pc),($3c0002).l`, modo de prueba de la BIOS,
    arc9 del carril C, fotogramas 1203 y 2380).
  - Cobertura arc9 (traza `tr_cov_arc9` y la partida `build/cov/arc9` del
    carril C, arcade completo con mandos aleatorios y modo de prueba; el
    `nathost` lee ahora TEST y Service como el `covhost.c` del carril C) y
    semillas 0x91c4e y 0x91d94 (corren en el intérprete fuera de toda función
    en la reproducción de chain_play, igual fotograma a fotograma que la
    captura). Con el umbral de picos de superposición en 12, arc9 dejaba
    residentes 1,24 MB de C (texto MIPS 2,26 MB); en 15 el residente queda en
    2,04 MB (antes 2,05 MB, 1148 funciones) y como mucho 13 cargas por IRQ en
    el perfil. Combate 14 852 µs, attract 14 056 µs (igual que antes); en ares
    1001 cargas en 4800 IRQ (antes 811), como mucho 10 por IRQ tras el
    arranque (antes 7-8).
  - Perfil por muestreo del propio z64: `make kof98-native.z64 KOF_BENCH_AUTO=1
    NAT_ZPROF=desde,hasta` (`nat_nhw.c`; EPC cada 50 µs en cubos de 32 bytes,
    solo mientras corre la CPU del fotograma, líneas `KOF ZPROF`).
  - 5907f47: lecturas de BIOS (0xc00000-0xcfffff), SRAM y P ROM sin pasar por
    el glue (`nat_rq16`: las mismas respuestas que `read16`/`nhw_r16`) y caché
    directa de 256 entradas delante de `nat_find`. Combate 14 852 → 14 354 µs.
  - 1ffbce7: el salto del bucle de espera (0x00a142) prueba la rama con el
    valor de ese momento (`nat_idle_tst`/`nat_idle_z`). Combate 14 365 µs,
    attract 13 976 µs.
  - Accesos a RAM (histograma del host, chain_kyo_iori): 5791 por IRQ; el 20 %
    en la pila (0x10f2xx) y el 23 % en 0x10e400-0x10e5ff; el 90 % cae en 3,9 KB,
    que caben en la caché de datos: lo que cuesta son las instrucciones de cada
    acceso, no los fallos.
  - 3831ab3: d0, d1, a0, a5, a7 y la cuenta de ciclos en s0-s5 en todo el código
    generado (`GREGS` de `native68k.py`; en el host, globales). R los tiene
    solo en las ejecuciones exactas (`nat_exact_r`, `nat_call_pc_r`,
    `nat_continue_r`), alrededor del bus y en las escrituras de SR
    (`nat_set_sr_g`). `nat_run` guarda s0-s5 y s7 del llamante. Texto residente
    2,043 → 2,022 MB. Combate (dev f1dbc19 con la ruta de P ROM) 16 147 →
    14 625 µs. La ruta de P ROM con `nhw_rom_ptr` del carril B (d97f208) vale
    −0,25 ms (`NAT_NOROMPTR` la apaga).
    Regresión de 3831ab3 en la N64 (la vio el carril B): el chequeo de ares
    de chain_playv fallaba en la IRQ 523 (ciclos y RAM); en el host, donde son
    globales, no. La causa es `-fipa-ra` de GCC con las variables de registro globales: en
    `nf_007662` (corre por primera vez en la IRQ 522) quita los `g_left -= 10`
    y `g_left -= 162` de alrededor de la llamada a `nf_ror.constprop.0` (una
    función del mismo archivo que no toca s5), y el código de después cuenta
    con ellos. Con `-fno-ipa-ra` sale `addiu s5,a0,-162`. El Makefile lo pone
    siempre en el código generado (`NAT_GREG_CFLAGS`, fuera de `NAT_OPT`).
    Con `NAT_PAD=1024` falla igual (no es la colocación); con las cinco
    variables y la cuenta en memoria, o con `-fno-ipa-ra`, 0 diferencias.
    Fuera del código generado no hace falta fijar s0-s5: el resto del C los
    guarda como registros del llamado, y solo entra en el código generado por
    `nat_run`, que guarda los del llamante; `nat_irq_cb` y `nat_reset_cb` no
    vuelven a entrar, y tras el `longjmp` a `nat_run_` `nat_call_pc_r` carga
    g_* de R. `make test-native-ares` (chain_playv hasta 2700 en ares y
    `tools/ares_live_ok.py`, que falla con cualquier diferencia) es la prueba
    de humo: en el host g_* son globales y la regresión no se ve.
  - Bench largo (desde 7d31903): `KOF_BENCH_FRAMES=12300`, con el combate de
    demostración 1 (4860-5400) y el 2 (9780-12300). Los tramos salen del perfil
    del attract en el host: 79 funciones que corren en 4860-5400 y en ninguna IRQ
    de 400-4800 vuelven a correr en 9780-12300 (y 16620-18300, 22620-25080).
    Se da mediana y media de las ventanas de 60 de los dos combates (53).
  - 7d31903: cobertura `tr_cov_attr` y `tr_cov_arcj` del carril C (5961
    funciones); `OVL_SPIKE` 16 (15 dejaba 2,085 MB residentes; 16, 2,033 MB).
    Combates 15 674 / 15 816 µs (mediana / media), attract 13 955 / 15 242.
  - bd1933f: la cuenta de ciclos pasa a `R.left` y vuelve dentro de los
    ayudantes del bus, solo donde el glue puede rearmar la consulta (escrituras;
    lecturas que llegan a `mr*`). Texto 2,033 → 1,911 MB. Combates 17 528 /
    16 930 µs: más lento con menos trabajo (ver colocación, abajo).
  - cfbe3e9: `nat_w16_hot` y `nat_acyc` siempre en línea (GCC -Os los dejaba
    como funciones: dos llamadas más y un marco por escritura de VRAM o
    paleta; lo vio el carril B). Combates 16 106 / 15 867 µs.
  - Colocación del código caliente: la caché de instrucciones del VR4300 es de
    16 KB y directa (líneas de 32 bytes), y el 80 % del tiempo del combate está
    en 33 KB de código (el 90 % en 64 KB): cada cambio que mueve el texto
    reparte de otra forma qué funciones calientes se pisan, y eso movía ±2 ms el
    combate (bd1933f). `tools/hot_layout.sh` saca un perfil `NAT_ZPROF` del
    combate 2 (9800-12200) y `tools/hot_layout.py` escribe
    `build/native/hot_layout.ld` (generado, nunca en git): las secciones de
    función que tienen el 99 % de las muestras al principio de `.text`, por
    muestras por byte (lo más caliente no se pisa entre sí), y lspc, la caché de
    sprites, colores y `rdp_lspc` detrás, tras el hueco que los pone en las
    líneas que la CPU usa menos. El Makefile lo pasa a ld con
    `--section-ordering-file` cuando existe (`NAT_LAYOUT=` lo quita).
    `NAT_OPT=-DNAT_PAD=N` mete N bytes de código sin llamar delante de las
    funciones generadas: el cambio trivial para comprobar que la cifra ya no
    baila. c3cabd3: combates 14 521 / 14 894 µs con el orden; con
    `NAT_PAD=2048`, 14 651 / 14 987 (130 / 93 µs de diferencia); sin el orden
    y con ese mismo cambio, 15 762 / 15 911 (cfbe3e9: 16 106 / 15 867).
  - `tools/icache_layout.sh` sustituye a `hot_layout.sh`. Usa las trazas de
    líneas de ares-cprof (instrucciones e `ARES_CPROF_DTRACE`) de varias
    ventanas (`KOF_LAYOUT_WINDOWS`, por omisión el segundo combate del bench y
    los fotogramas 4201-4260 y 5101-5160 de la réplica de m1). Las secciones
    `.bss.0lspcNN` (lspc.c `LSPC_DATA_AT` y las de kof_main, rdp_lspc y
    spr_cache) van juntas y en orden de NN, donde está la primera: así cada
    array y los escalares caen en la caché de datos donde dice lspc.c. En dos etapas:
    `icache_layout.py place` coloca `.text` por coste en la caché de
    instrucciones (solo con los huecos que el código frío llena) y deja detrás
    `kof_main` y lo que cambia entre variantes; `doff` escoge el
    desplazamiento de `.rodata` y `.data` módulo 8 KB. `check` comprueba las
    secciones al enlazar y `same` que la release, la réplica y el bench quedan
    iguales. Medidas en PERFORMANCE.md («Orden del código y de los datos»).
  - Probado y descartado: una sola comprobación de base por tramo (el código
    entre dos sitios donde se entra, sin llamadas ni escritura de SR) para los
    accesos a An más una constante (disp, (An), (An)+, -(An), MOVEM, push y
    pop, A5), con un puntero a la RAM o 0 y cada acceso a la RAM directo o al
    bus. Las 7 `check_native` daban iguales y el texto residente bajaba
    (main.o 1,91 → 1,79 MB), pero el combate fue más lento en las tres
    variantes: con todas las comprobaciones, 15 254 / 15 381 µs (A3 es el
    puerto de VRAM en 0x00639a: su comprobación falla siempre); sin las 450 que
    en las capturas fallan más de lo que pasan, 14 833 / 14 989 con el orden
    de c3cabd3 y 15 335 / 15 300 con uno sacado de su propio perfil. Los
    accesos relativos a A5 ya costaban una comparación cada uno. El parche
    queda fuera del árbol.
  - LSL, LSR y ASR con cuenta inmediata (179 sitios) escriben las banderas en
    las variables locales (`nfl_lsl`, `nfl_lsr`, `nfl_asr`), sin la llamada a
    `f_lsl` ni el paso de las banderas por R antes y después. Probados contra
    `f_*` con todos los bytes y palabras y 2,4 millones de largos, cuentas 1-8:
    iguales. Combates 14 590 / 14 948 µs (c3cabd3: 14 521 / 14 894): dentro del
    margen del bench; el texto baja algo (main.o 1,911 → 1,910 MB).
  - Cobertura del carril C: `tr_cov_arc9end`, `tr_cov_arcjend` (los finales),
    `tr_cov_arck2` (arcade con el equipo de Kim en Extra) y `tr_cov_vs10` (el
    equipo 10 y 0x25); `build/cov/arck2` y `build/cov/vs10` en el perfil de
    superposiciones. 6201 funciones, 1116 residentes, main.o 1,898 MB.
    Combates 14 250 / 14 447 µs.
  - Versus a dos jugadores (carril C, COVERAGE.md «vs2p»): `tr_cov_vs2p` y
    `tr_cov_vs2p_fp` (con Free Play) en `TRACES` de `gen_native.sh`; no van al
    perfil de superposiciones (`native_hot.sh` `HOT_COV`), porque sus pasadas
    no tienen `last.txt`. 6254 funciones. `hot.txt` y `ovl_prof.txt` son los
    de antes (sin `HOT=1`, que repasa unos 6 millones de interrupciones en
    nathost): las 54 funciones nuevas van a superposiciones (5100 funciones
    en 1532 grupos, 1154 residentes). Las cinco llamadas que paraban el
    código nativo en un versus (0x04B366, 0x04B38E, 0x04B3D0, 0x04B3F8,
    0x03DBB0) ya son funciones generadas. `check_native.sh` admite capturas por
    ventana (`KOF_FIRST` > 1, como `chain_vs2p`): su interrupción 0 es la del
    run con el mismo `totalcycles` de MAME (la cuenta desde el último reset,
    `nhw_cyc - NEO.origin`) y el mismo número de líneas RESET antes de la
    primera línea IN del `debug.log`; si no hay interrupción en ese ciclo, el
    run se para. Los DIP son los de `cfg/kof98.cfg` de la captura (nathost
    `NATHOST_DSW`, como `COV_DSW` de covhost; `chain_vs2p_fp_*`: 0xbf, Free
    Play). `chain_vs2p` (9701 fotogramas), `chain_vs2p_fp_boot` (2990) y
    `chain_vs2p_fp_vs` (9601), sin y con `NAT_HAND_DIFF=1 NAT_HAND_FUZZ=3`,
    «EQUAL BY FRAME»; `chain_vs2p_fp_boot` con el DSW 0xff da DIFFERENT desde el
    fotograma 60 (el DSW se compara). En `chain_vs2p` quedan 3 llamadas a
    código sin traducir: las 3 a 0x10fc00, el código que el juego copia a la
    RAM (ejecución exacta).
  - Límite de la medida: rehacer el orden con el perfil del código nuevo no da
    siempre una cifra mejor que el orden viejo (±500 µs en el caso anterior),
    así que un cambio de menos de ~0,5 ms en el combate no se distingue con
    este bench.
  - Ya hechos en el generador: las banderas solo se calculan si alguien las
    lee antes de sobrescribirlas (`flow`, `dead_flags`, `part_flags`) y los
    ciclos se restan una vez por bloque básico.

### Línea del raster (lectura de 0x3c0006)

El contador de líneas que devuelve 0x3c0006 (`nhw.c video_control`) es la
línea del ciclo `nhw_cyc + 1`. Sale del código de MAME 0.264:
- `neogeo_base_state::get_video_control` (neogeo_v.cpp): `m_screen->vpos() + 0x100`.
- `screen_device::vpos()` (screen.cpp 1507-1519): `delta = machine().time() -
  m_vblank_start_time`, luego `delta += m_pixeltime / 2` ("round to the
  nearest pixel") y `vpos = delta / m_scantime`.
- `machine().time()` durante la ejecución es `device_scheduler::time()`
  (schedule.cpp 328-336): el `local_time()` de la CPU en curso,
  `m_localtime + cycles_to_attotime(m_cycles_running - *m_icountptr)`
  (diexec.cpp 211-219). En m68000-sdf.cpp la lectura se hace antes del
  `m_icount -= 4` de su ciclo de bus, así que el tiempo es el del inicio de la
  instrucción más los ciclos de microcódigo anteriores al acceso: `nhw_cyc`.
- `set_raw(NEOGEO_PIXEL_CLOCK, 384, ..., 264, ...)` (neogeo.cpp 1946) y
  screen.cpp 996-998: `m_scantime = frame_period / 264` =
  384 · HZ_TO_ATTOSECONDS(6 MHz) = 768 ciclos de 12 MHz exactos;
  `m_pixeltime` = 166666666666 as, la mitad 83333333333 as =
  `HZ_TO_ATTOSECONDS(12 MHz)` (diexec.cpp 501), un ciclo exacto.

El medio píxel de redondeo es, por tanto, +1 ciclo. Solo se nota cuando la
lectura cae en el último ciclo de una línea: `chain_sdip_fp` (RAM de respaldo
válida) en su fotograma 71. Las lecturas de 0x3c0006 de las capturas lo
confirman: tras el encendido admiten +1..+2 y tras un reset 0..+1. Con el
cambio, `chain_sdip_fp`, `chain_opts_attract`, `chain_opts_fight` y
`chain_opts_gameover` dan EQUAL BY FRAME.

### IRQ2: interrupción de posición de pantalla (Pulstar)

Pulstar la enciende en sus estados de juego 3 y 5 (0x101320): 0x1ef6 escribe
0x6d0 en 0x3c0006 (ENABLE | AUTOLOAD_VBLANK | AUTOLOAD_REPEAT) y el contador
en 0x3c0008/0x3c000a; el manejador (vector 26 → 0x5b8, 0x1e9c) cambia
paletas a mitad de cuadro y reconoce con 0x3c000c = 2. Traducido de MAME
0.264 en `src/native/nhw.c` (registros) y `src/neo/neo_sched.c` (el
temporizador, `T_IRQ2`), sin valores observados:

- `neogeo_v.cpp video_register_w`: 0x3c0006 → `set_video_control` →
  `set_display_position_interrupt_control(data & 0xf0)` (solo guarda los
  bits; no toca el temporizador); 0x3c0008 / 0x3c000a →
  `set_display_counter_msb/lsb` (palabra alta / baja del contador de 32
  bits); la parte baja con `IRQ2CTRL_LOAD_RELATIVE` (0x20) llama a
  `adjust_display_position_interrupt_timer`; 0x3c000c bit 1 →
  `acknowledge_interrupt`: IRQ2 deja de estar pendiente.
- `adjust_display_position_interrupt_timer` (neogeo.cpp):
  `adjust(attotime::from_ticks(counter + 1, NEOGEO_PIXEL_CLOCK))`, a partir de
  «ahora». `NEOGEO_PIXEL_CLOCK` = 24 MHz / 4 = 6 MHz;
  `from_ticks(n, 6 MHz)` = n · `HZ_TO_ATTOSECONDS(6000000)` = n · 166 666 666 666 as
  = n · 2 · 83 333 333 333 as = **2 (counter + 1) ciclos de la 68000 exactos**
  (`SCHED_APC`; sin resto, a diferencia de los 58 y 1146 tics de 24 MHz).
  «Ahora» en la escritura es el `local_time()` de la 68000, que en
  m68000-sdf.cpp se toma antes del `m_icount -= 4` del ciclo de bus: el ciclo
  de inicio del acceso, `nhw_cyc` (como la lectura del raster, más arriba).
- `emu_timer::adjust` (schedule.cpp): el temporizador entra en la lista
  detrás de los de igual vencimiento; si queda el primero de la lista,
  `abort_timeslice()` y la 68000 para donde escribió
  (`sched_irq2_adjust`: compara con la cabeza sin él, incluido el YM2610 del
  lado del Z80, y aborta como `sched_abort`).
- `display_position_interrupt_callback`: con ENABLE (0x10) IRQ2 pasa a
  pendiente (`update_interrupts`, `m_raster_level` = 2 en
  `machine_start`); con AUTOLOAD_REPEAT (0x80) se reprograma a su propio
  vencimiento + 2 (counter + 1) ciclos (el «ahora» de una llamada de
  temporizador es su vencimiento); si no, era de un disparo.
- `display_position_vblank_callback`: el temporizador fijo DPV
  (`T_DPV`, VBSTART + `NEOGEO_VBLANK_RELOAD_HTIM` = 1146 tics de 24 MHz =
  573 ciclos menos 573 as, ya en el planificador) con AUTOLOAD_VBLANK (0x40)
  reprograma la IRQ2 a su vencimiento + 2 (counter + 1) ciclos (conserva los
  573 as de menos).
- El ciclo en que la 68000 ve la IRQ2 es su posición cuando el planificador
  ejecuta el temporizador (como `sched_vbl` para la IRQ1), y se toma con la
  misma regla de muestreo del microcódigo (`vbl_take`: inicio + L ≥
  activación). Con IRQ1 e IRQ2 activadas antes del muestreo se toma la de
  nivel más alto (2); la excepción dura lo mismo (autovector, 44 ciclos +
  espera VPA) y deja la máscara en 2; vector 24 + 2 (0x68). Los callbacks
  que caen antes de una escritura a estos registros son los de tramos que
  acaban en o antes del último fin de acceso al bus (`nhw_seen`), como el
  reconocimiento de la IRQ1: antes de cambiar el control o el contador,
  nhw lleva el planificador hasta ahí.
- `line_run` (líneas enteras de golpe) para antes del temporizador de la
  IRQ2 y, con AUTOLOAD_VBLANK, antes del DPV, porque sus callbacks hacen algo.
- Los recuentos de interrupciones del banco (`nat_irq_n`) siguen siendo de
  IRQ1, como las capturas (su punto de parada es el manejador de la IRQ1).
- El reinicio por vigilante no toca nada de esto en MAME
  (`neogeo_base_state::machine_reset` solo rearma la IRQ1 y el DPV), y el
  estado inicial es 0 (miembros inicializados a 0 en neogeo.h).

Comprobado bit a bit con `chain_irq2` (carril C: encendido → cuadro 16163,
STAGE 2 hasta que 0x101a9a != 0; primera escritura de 0x6d0 en 0x3c0006 en
la IRQ1 13950, 889 IRQ2): `check_native.sh chain_irq2` EQUAL BY FRAME en los
15749 cuadros (RAM, latch, LSPC, paleta, entradas, raster y demás accesos;
565 906 accesos de E/S con desfase igual al de `nhw_access_at`). Para llegar
ahí hicieron falta dos cosas que no eran de la IRQ2: `read_inputs` de
`nathost.c` leía como mucho 4096 cambios de entrada (chain_irq2 tiene 5487),
y la lectura de más de MOVEM de memoria a registros (abajo).

### MOVEM: una lectura más al final

MAME 0.264 (`m68000-sdf.cpp`, `movem_w_*_list` y `movem_l_*_list`): `ldmr2`
lee la primera palabra; en .w, cada `ldmr4` guarda la anterior y lee la
siguiente; en .l, `ldmr3` y `ldmr5` guardan las dos mitades y leen las dos
siguientes. La prueba de fin (`step_movem`) va después de cada lectura, así
que el 68000 lee N+1 palabras en .w y 2N+1 en .l: una palabra más en la
dirección final, que no se usa y no cambia An en (An)+. Los ciclos ya estaban
en las tablas (12 + 4N / 8N); faltaba el acceso al bus. Se ve en el manejador
de la IRQ2 de Pulstar (`movem.l (a1),d0-d7` con a1 = 0x401540: MAME lee
también 0x401560). Está en `m68k_interp.h` y en `recomp68k.py` (y por tanto
en `native68k.py`); en la tabla de desfases del microcódigo es el acceso 2N
(N en .w).

### Trazas del código nativo de Pulstar (fase 2)

Las trazas de `native68k.py --trace` (`{"pcs": [...]}` y `{"edges":
[[desde, hasta, n], ...]}` de los JMP/JSR indirectos) salen del propio
anfitrión: `NATIVE_TRACE=build/trace tools/check_native.sh CAPTURA...`
compila `nathost` con `-DNAT_TRACE` y apunta cada PC que corre el intérprete
exacto (`native_rt.h`, `nat_exact_r`) y el destino de cada JMP/JSR con
operando que no sea absoluto ni relativo al PC, en
`build/trace/CAPTURA.jsonl`. Solo valen trazas de corridas que salen **EQUAL
BY FRAME** contra su captura de MAME 0.264 (el mismo `check_native.sh` lo
comprueba): son los PCs que ejecuta MAME en esa captura, no una estimación.

Proceso: la primera traza (`chain_boot`) sale del código sin trazas
(`build/native/pulstar_free.c`, todo en el intérprete), así que tiene todos
los PCs ejecutados; las siguientes (`chain_warm`, `chain_play_s2`) salen del
código nativo de la anterior y aportan los PCs que ese código aún
interpretaba. La unión de todas es completa para esas capturas. El Makefile
usa `GAME_TRACES` (por omisión `build/trace/*.jsonl`) para
`build/native/$(GAME)_native.c`, que es a la vez el código de
`$(GAME)-native.z64` y el que comprueba `check_native.sh`.

| Trazas | Funciones | Instrucciones | chain_boot | chain_warm | chain_play_s2 |
|---|---|---|---|---|---|
| ninguna (`pulstar_free.c`) | 0 | 0 | EQUAL | — | — |
| chain_boot | 395 | 11 355 | EQUAL | EQUAL | EQUAL |
| chain_boot + chain_warm + chain_play_s2 | 450 | 12 140 | EQUAL | EQUAL | EQUAL |

Con las tres trazas, instrucciones que aún corre el intérprete exacto
(traspasos en los puntos de sondeo de interrupción y llamadas a código sin
función): chain_boot 204 134 en 2587 IRQ, chain_warm 262 132 en 2815,
chain_play_s2 641 488 en 4585; 0 accesos de E/S con desfase distinto del de
`nhw_access_at` en las tres.

Entradas de función (`{"entries": [...]}`): el código al que solo se llega
desde código nativo no deja arista (el JSR/JMP indirecto lo toma el nativo)
ni es entrada para `tools/native_funcs.py`, y corría en el intérprete aunque
sus PCs estuvieran en las trazas; igual con los RTS a una dirección que el
juego apila (0xb47a: `move.l #$b556,d0; movem.l d0,-(a7)`). `nathost` con
`-DNAT_TRACE` anota cada dirección a la que `nat_call_pc` llama sin función
(el tiempo de ejecución ya la corre como función) en la línea `entries`, y
`native_funcs.py` la toma como entrada. Trazas `build/trace/*.calls1.jsonl`
(de las 6 capturas, con el código de 792 funciones): 1065 funciones; en
`chain_play_s1`, 3 795 250 → 400 078 instrucciones interpretadas y 240 802 →
0 llamadas a código sin función; las 6 capturas siguen EQUAL BY FRAME.
`DIR/CAPTURA.counts` (`NATIVE_TRACE=DIR`): cuántas veces corrió cada PC el
intérprete.

`chain_game_s2` (carril C: fase 2 de la partida completa, captura de ventana
desde el fotograma 20 787, comprimida; `check_native.sh` lee su
`debug.log.xz` para el ciclo de la interrupción 0): EQUAL BY FRAME con el
código de 1065 funciones (4 715 396 instrucciones interpretadas); con su
traza (`build/trace/chain_game_s2.jsonl`), 1153 funciones y 28 124
instrucciones, las 7 capturas EQUAL BY FRAME, 0 llamadas a código sin
función en todas y 1 403 791 instrucciones interpretadas en `chain_game_s2`.

Con `chain_game_s3` (fase 3, desde el fotograma 41 391) y `chain_game_s4` (fase 4, desde el 67 541), ambas del carril C,
el código queda en 1407 funciones y 34 595 instrucciones. Sus trazas están en `build/trace/chain_game_s3.jsonl` y
`chain_game_s4.jsonl`.

Sin sus trazas, s3 hacía 273 604 llamadas a código sin función y s4, 209 873. Con ellas, las 9 capturas dan EQUAL BY
FRAME con 0 llamadas.

Instrucciones interpretadas: 2 112 631 en s3 y 2 754 480 en s4 (antes, 6 417 023 en s4).

`framediff.py` compara ya la RAM entera, pila incluida. `check_native.sh` compara además, en cada IRQ, los registros con
las líneas `IN` de MAME (`NATHOST_REGS`): d0-d7, a0-a7, SR y USP. En las 9 capturas `regs_bad` es 0; TEST_RESULTS
explica el error de `localize()` que encontró.

### Superposiciones del código nativo de Pulstar

Se hacen como en KOF98 (arriba, «Superposiciones del código nativo»): `HOT=1 tools/gen_native.sh` genera la lista de
residentes y el perfil por interrupción (`tools/native_hot.sh`, con las 9 capturas). El código frío va a
`novl.bin`, por grupos que se cargan cuando hacen falta.

* Umbral de residentes: 0,05 (una función es residente si corre en al menos el 5 % de las interrupciones de alguna
  captura). Quedan 406 residentes y 1001 funciones frías, en 449 grupos y 32 ventanas de 8 KB.
  * Con el umbral de KOF98 (0,005) quedan 769 residentes: 1,59 MB de texto MIPS residente.
  * Con 0,05, unos 0,98 MB.
  * El código de 1407 funciones sin superposiciones (≈ 2,5 MB) no deja sitio para la caché de sprites: 389
    `cache_slots` y se para en el fotograma 130.
* La colocación por perfil no basta. Con ella se esperaban unas 500 cargas en las 9 capturas, pero en el host hubo
  52 612 (s4 23 511, s3 17 676, hasta 104 en una interrupción).
  * El perfil solo dice en qué interrupciones corre cada grupo. No ve dos grupos de la misma ventana que se alternan
    dentro de una interrupción (p. ej. 275 ↔ 190, 502 veces cada uno).
  * Casi siempre los llama código residente por despacho indirecto, así que el grafo de llamadas estático no lo
    evita. Lo probé separando en ventanas los grupos que se llaman (también a través de código residente) y s4 solo bajó de 24 847 a 23 511 cargas (la columna «por perfil» de abajo ya lleva esa separación). No lo he dejado.
* El arreglo: colocar los grupos por el orden real en que el código los necesita.
  * `nathost` con `NATHOST_OVLSEQ=F` (compilación `NAT_OVL_HOST`, `native_rt.h` `nat_ovl_need`) escribe cada grupo que
    el código necesitó en su ventana, en orden, con una marca en cada interrupción. `NATHOST_OVLSTAT` da además, por
    pareja, cuántas veces un grupo echó a otro de su ventana (líneas `p G H N`).
  * Ese orden no depende de las ventanas. Con unas ventanas dadas, las cargas de la ejecución son exactamente las del
    orden: el modelo da 52 586 donde el host dio 52 612.
  * `tools/ovl_place.py` reparte los grupos por ventanas con ese orden. `c[g, h]` cuenta las veces que `g` volvió a
    hacer falta después de que `h` hiciera falta desde la última vez de `g`. Si comparten ventana, cada una de esas
    veces es una carga de `g`.
  * Coloca primero los grupos más usados, cada uno en la ventana con menos `c` acumulado, y luego mueve grupos
    mientras baje el total. Solo se queda con el resultado si la cuenta exacta baja.
  * Lo escribe en `build/native/ovl_place.txt` (primera función de cada grupo y su ventana). `native68k.py
    --ovl-place` lo aplica (`gen_native.sh` lo pasa si existe).
  * Si cambian los grupos (otras trazas u otra lista de residentes), hay que volver a sacar los órdenes con la build
    nueva y volver a correr `ovl_place.py`.
* En la N64 un grupo puede ocupar varias ventanas, y el host no lo ve.
  * Las ventanas son de 8192 B (`NAT_OVL_WINDOW_BYTES`). Un grupo cuya imagen MIPS es mayor ocupa varias seguidas
    (`nat_ovl_span`, sacado de `novl.bin`) y, al cargarse, echa a los grupos de todas ellas.
  * `tools/link_cpu_overlays.py` baja a las últimas ventanas los grupos que no caben.
  * La build del host da una ventana a cada grupo, así que sus cargas no cuentan esos choques.
  * Con 94b0768, `chain_game_s7` daba 2038 cargas en el host y 121 825 en la N64. Entre las IRQ 151 500 y 158 400
    eran 15,9 por IRQ, que en el banco son 13,7 ms. Las causaba una sola pareja: el grupo 371 (9856 B, ventanas 2-3)
    y el 366 (ventana 3), que se echaban el uno al otro.
  * `ovl_place.py --novl NOVL` coloca con los tamaños de un `novl.bin` de esos mismos grupos. Los tamaños no dependen
    de la ventana. El coste de un grupo en una ventana cuenta los grupos cuyas ventanas solapan las que cubriría, y un
    grupo de k ventanas solo va en las 32 − k + 1 primeras.
  * `tools/ovl_n64.py NOVL SEQ... --max N` da las cargas de la N64 por captura con las ventanas y los tamaños del
    `novl.bin` enlazado. Falla si alguna IRQ, pasado el arranque, tiene más de N cargas. Hay que correrlo en cada
    candidato.
  * El procedimiento:
    1. `gen_native.sh` y `make pulstar-native.z64`, que da `novl.bin`.
    2. Los 22 órdenes con `NATIVE_OVL=1 NATHOST_OVLSEQ`. Solo hay que repetirlos si cambian los grupos.
    3. `ovl_place.py --groups build/native/ovl/groups.txt --novl build/pulstar/romfs-native/novl.bin --out
       build/native/ovl_place.txt` con los órdenes.
    4. `gen_native.sh` otra vez y el enlace final.
    5. `ovl_n64.py` con el `novl.bin` final y `--max 16`.
  * Con e4c264e, en el modelo de la N64 y sumando las 22 capturas, se pasó de 602 278 cargas (3,8 GB) a 26 512
    (124 MB). El máximo por IRQ bajó de 32 a 9. `chain_game_s7` bajó de 128 078 a 2652, y entre las IRQ 151 500 y
    158 400 de 109 664 a 29. Ninguna captura empeora.

Cargas en el host (`NATIVE_OVL=1 tools/check_native.sh`), con las 9 capturas EQUAL BY FRAME y `regs_bad` 0 en ambos
casos:

| captura | IRQ | por perfil | por orden (`ovl_place.py`) |
|---|---|---|---|
| chain_boot | 2 586 | 89 | 82 |
| chain_warm | 2 814 | 79 | 75 |
| chain_irq2 | 15 748 | 1 159 | 345 |
| chain_attract | 19 671 | 1 189 | 526 |
| chain_play_s1 | 23 969 | 2 548 | 477 |
| chain_play_s2 | 4 584 | 212 | 165 |
| chain_game_s2 | 20 604 | 6 149 | 479 |
| chain_game_s3 | 26 150 | 17 676 | 961 |
| chain_game_s4 | 22 204 | 23 511 | 1 317 |
| **máximo en una interrupción** | | 104 | 15 (todas en el arranque o antes de la ventana) |

Generalización, probada dejando fuera del perfil una captura y midiendo esa misma captura con el modelo exacto:

* Sin s3: s3 da 917 cargas (956 con s3 dentro).
* Sin s4: s4 da 13 109 cargas, como mucho 11 en una interrupción (1 312 con s4 dentro, 23 511 por perfil).

Las fases que no están en el perfil pueden cargar bastante más. Cuando haya capturas de las fases 5-9 y el final, hay
que volver a sacar los órdenes con todas y volver a colocar.

**Con `chain_2p` y `chain_best`** (carril C: partida de 2 jugadores alternos, fotogramas 1-9600; y partida con nombre
en BEST PILOTS desde la RAM de respaldo inicializada, 1-26 500):

* Con el código de 1407 funciones, las dos daban EQUAL BY FRAME y `regs_bad` 0, pero con 666 y 2210 llamadas a código
  sin función.
* Con sus trazas (`build/trace/chain_2p.jsonl`, `chain_best.jsonl`), el código queda en **1456 funciones** y 35 470
  instrucciones: 413 residentes (umbral 0,05) y 1043 frías en 468 grupos. Las 11 capturas dan EQUAL BY FRAME,
  `regs_bad` 0 y 0 llamadas a código sin función.
* Órdenes sacados de nuevo con las 11 capturas y colocación con todos.

Cargas en el host (`NATIVE_OVL=1`, 11 capturas EQUAL BY FRAME y `regs_bad` 0). El modelo exacto da 4906 en total y el
host 4935:

| captura | IRQ | por perfil | por orden | sin ella en el orden (modelo) |
|---|---|---|---|---|
| chain_boot | 2 586 | 88 | 80 | |
| chain_warm | 2 814 | 79 | 75 | |
| chain_irq2 | 15 748 | 1 335 | 286 | |
| chain_attract | 19 671 | 1 084 | 522 | |
| chain_play_s1 | 23 969 | 1 756 | 488 | |
| chain_play_s2 | 4 584 | 230 | 154 | |
| chain_game_s2 | 20 604 | 4 484 | 479 | |
| chain_game_s3 | 26 150 | 11 922 | 794 | |
| chain_game_s4 | 22 204 | 17 179 | 1 132 | |
| chain_2p | 9 181 | 594 | 397 | 400 |
| chain_best | 26 307 | 2 284 | 528 | 1 463 |
| **máximo en una interrupción** | | 14 | 14 en el arranque; 7 después (modelo) | 8 |

Fuera del perfil, `chain_2p` apenas cambia: el modo de 2 jugadores usa casi el mismo código que el de 1. `chain_best`
casi triplica sus cargas: la entrada del nombre y la tabla de BEST PILOTS son código que nadie más corre.

### Pulstar: orden del código y de los datos, y opciones del compilador (probado y descartado)

Fase 1 de la réplica de `chain_play_s1` en ares (`KOF_FRAME_LOG`, cuadros 6000-9000; la racha son los cuadros
6195-6258), ms por cuadro:

| build | qué cambia | cuadro | CPU | > 16,9 ms | racha | cache_slots |
|---|---|---|---|---|---|---|
| 3a31f33 (f3b) | referencia, layout e9c46604 | 19,62 | 13,46 | 2606 | 21,76 | 409 |
| g1 | layout de código nuevo, con trazas frescas | 19,93 | 13,74 | 2634 | 21,86 | 409 |
| g2 | g1 + `.bss` calientes fijadas + heap a múltiplo de 8 KB | 20,05 | 14,00 | 2633 | 21,87 | 405 |
| g3 | layout de e9c46604 + `.bss` fijadas + heap (solo datos) | 19,73 | 13,68 | 2625 | 21,72 | 405 |
| ee2cc9f (c1) | c72de55 de A, e9c46604 con `tools/icache_refit.py` | 19,14 | 13,25 | 2497 | 21,12 | 393 |
| ee2cc9f sin layout, `-Os` | | 19,56 | 13,39 | 2597 | 21,07 | 491 |
| ee2cc9f sin layout, `-O2 -freorder-blocks-and-partition` en main.o | | 19,96 | 13,57 | 2818 | 21,78 | 297 |
| x | ee2cc9f + d60dc05 (funciones a mano), layout de c1 con refit | 19,02 | 13,11 | 2453 | 20,95 | 377 |
| b6 (8af7f16) | x + lane-b6 (reutilización de `ns_mut` en n_advance, salto de irq2_until) | 18,90 | 12,98 | 2416 | 20,91 | 377 |
| c3 (e121367) | b6 + 8bcda84 (caché de listas de tiles), refit + `--fill` | 19,15 | 12,99 | 2487 | 21,38 | 362 |
| c3a | c3 sin `--fill` | 19,16 | 12,99 | 2476 | 21,36 | 346 |
| c3b | c3 con layout_A (anterior a 3a31f33) con refit, sin colocar item_job ni rdp_lspc `.text.0hot` | 20,07 | 14,02 | 2697 | 21,98 | 354 |
| d04e08d | b6 + huella de ne_add, refit + `--fill` | 18,85 | 12,89 | 2398 | 20,86 | 377 |

* g1, g2 y g3 salieron peores aunque los simuladores (caché de instrucciones de 16 KB y de datos de 8 KB, de mapeo
  directo, con las trazas de ares-cprof) daban un 5-8 % menos de llenados de código (g1) y 263k → 234k llenados de
  datos (g3). Hasta que un cprof de g2 frente a f3b explique la diferencia, no se hace ningún layout por simulación. El
  trabajo de las `.bss` y el heap está en la rama lane-b8 (7d586dd).
* Con `-Os`, GCC no parte las funciones: el camino lento de cada acceso al bus (`nat_r*_bus`, marcado cold) queda
  intercalado en el código caliente. Con `-O2 -freorder-blocks-and-partition` (más `-fno-asynchronous-unwind-tables
  -fno-unwind-tables -fno-dwarf2-cfi-asm`, porque gas falla con la CFI de las particiones), la parte caliente de las 30
  funciones con más llenados baja de 97 668 a 58 560 bytes. Aun así, el cuadro empeora 0,40 ms, el vídeo también, y el
  texto crece 200 KB: 194 slots de sprites menos. Quitar bytes del camino caliente no basta; lo que ha dado resultado
  es quitar trabajo que se ejecuta. El camino lento fuera de línea por el generador queda en suspenso por lo mismo.
* `-falign-functions=32` frente a 4: como mucho, unas 160 líneas de 5621 por cuadro (~3 %). No se probó.
* Reparto de los llenados de la caché de instrucciones en f_6300 (60 cuadros): 622 823 con mapeo directo, 480 806 con
  una LRU totalmente asociativa y 389 516 con el óptimo de Belady. Es sobre todo capacidad: cada cuadro toca 5621
  líneas distintas, unos 180 KB, frente a 16 KB de caché. En datos (7500-7530): 263 071 / 179 228 / 144 166.

* 8bcda84 no añade funciones; hace crecer item_job (0x2e0 → 0x5a0) y rdp_lspc `.text.0hot` (0x680 → 0x6a0). Con él,
  el código de vídeo de la fase 1 (item_job, rdp_lspc, spr_cache y lspc_win `.text.0hot` y lspc `.text.0hot`, de 12 KB)
  suma 0x4000 justos y ya no cabe junto a z80b_exec en los 16 KB de la caché: el vídeo sube 0,26 ms y la CPU no cambia.
  new_item_e y chain_items no están en lspc `.text.0hot`, son secciones aparte. `--fill` (meter en los huecos del
  layout las secciones que no coloca) no cambia el tiempo y devuelve unos 16 slots de sprites.
* El hueco de unos 17 KB antes de la primera entrada del layout no se puede quitar: el `.text` sin sección de la
  release acaba en 0x13b70 y la primera entrada está en 0x179e0 (0x3e70, menos de 16 KB), y el de la build de
  diagnóstico acaba en 0x17dd0.

#### Pulstar: el heap en 0x1c10 de sus 8 KB (probado y descartado)

1307ff1 (lane-b9h, sobre d04e08d) empieza el heap en 0x1c10 módulo 8 KB, el sitio que tenía en 1023f60, calculado desde
`end`. Banco de lane C (`tools/pul_bench.sh`, la partida entera de chain_ending, los mismos hashes de la RAM hasta el
cuadro 105 700), ms por cuadro de media:

| ventana | d04e08d | 1307ff1 (heap 0x1c10) |
|---|---|---|
| fase1_banco | 18,82 | 18,87 |
| w1 | 21,17 | 21,17 |
| w3 | 24,25 | 24,29 |
| w2 | 19,70 | 19,72 |
| w4 | 20,91 | 20,96 |
| w4b | 19,13 | 19,21 |
| w5 | 26,31 | 26,37 |

En w5 la CPU es la misma (16,55 ms) y el vídeo sube (9,45 → 9,52). El cprof de w5 de ee2cc9f frente a 1023f60 ya
daba los mismos llenados y escrituras de datos: la diferencia de 1023f60 en w5 era de código (llenados de instrucciones
de las funciones del 68K), no del heap. En el mismo banco, d04e08d frente a ee2cc9f: fase 1 18,99 → 18,82, w3 25,34 →
24,25, w4 21,48 → 20,91, w5 27,74 → 26,31 (CPU 18,06 → 16,55): d60dc05 y lane-b6 ganan mucho más en las ventanas
pesadas que en la fase 1, así que la fase 1 sola ya no decide (un cambio entra si gana en w3 o w5 y no pierde más de
0,1 ms en la fase 1).

#### Pulstar: entradas al Z80 por causa y búsqueda de repetidos en ne_add

Recuento en el host (`NATIVE_SCHED_CFLAGS=-DNS_STAT`, 8af7f16), por cuadro, de las veces que n_z80_to lleva el Z80
hasta un instante (chain_play_s1, 8128 cuadros; chain_game_s5, 36 115):

| causa | play_s1 | sin abort | game_s5 | sin abort |
|---|---|---|---|---|
| temporizador de retardo cero | 3,16 | 3,08 | 2,90 | 2,84 |
| temporizador del YM2610 | 8,24 | 5,45 | 8,01 | 5,49 |
| VBL | 6,24 | 3,00 | 5,92 | 3,00 |
| DPV | 3,01 | 3,00 | 3,01 | 3,00 |
| IRQ2 | 0,00 | | 0,87 | 0,52 |
| base de n_advance (acceso del 68000) | 3,71 | 3,33 | 5,42 | 4,94 |
| settle tras un abort | 0,51 | | 0,71 | |
| total | ~25 | | ~27 | |

* Cada entrada cuesta unos 6 µs en la N64 (cprof de 3a31f33, fase 1: z_run 50, n_z80_to 40, z_run_timed 38,
  z_next_timer 31 µs por cuadro). Quitar las de VBL, DPV e IRQ2 (llevar el Z80 hasta un suceso que solo es del 68000,
  para saber si antes hubo un abort) daría menos de 0,1 ms y exige demostrar que en ese tramo no puede abortar;
  absorber las del YM dentro de la ejecución del Z80, igual. Quedan en cola.
* ne_add (16 llamadas por cuadro, 205 µs) busca el mismo suceso entre los 64 últimos del anillo (40 bytes cada uno). En
  el host se encontraron repetidos a distancia 1 (7193), 2 (4358), 3-8 (993) y, en game_s5, dos entre 9 y 64, así que
  la ventana no se puede acortar. d04e08d guarda una huella de 32 bits de los campos que se comparan (tipo, at, z) en
  un anillo aparte de 64 (256 bytes) y solo compara entero donde la huella coincide: encuentra el mismo, el más
  cercano. Con NS_STAT hace también la búsqueda completa y aborta si difieren: las 22 capturas son iguales por
  fotograma sin ningún abort (registro: build/meas/nefp/all.log). Fase 1: 18,90 → 18,85 ms, CPU 12,98 → 12,89.

### Imágenes con el latch del sistema cambiado a mitad de fotograma (bandas)

Convención de línea, de MAME 0.264:

* `neogeo_spr.cpp` 519-526 (`sprite_line_timer_callback`): al empezar la línea L, MAME dibuja la línea L-1
  (`screen().update_partial(scanline - 1)`). Lo que cambia durante la línea L todavía no se ha dibujado en ella.
* `neogeo_v.cpp` 159-169 (`screen_update`): cada trozo se dibuja con `*m_bg_pen`, `draw_sprites` y
  `draw_fixed_layer` tal como están en ese momento.
* `neogeo_v.cpp` 69-74 (`set_pens`), 77-81 (`set_screen_shadow`) y 84-88 (`set_palette_bank`): los bits 0
  (sombra) y 7 (banco) del latch cambian la base de las plumas en el acto. `paletteram_w` (97) escribe en el banco
  actual.
* `neogeo_spr.cpp` 171-174 (`neogeo_set_fixed_layer_source`) y 177-182 (`draw_fixed_layer`): el bit 5 elige la ROM
  del fix (1 = cartucho) también en el acto.

Así que un cambio del latch registrado en la línea L **vale desde la línea L**, es decir, desde la fila L-16 de la
imagen. Se comprobó con dos imágenes de `chain_boot_vid`:

* 276: el bit 5 está en el intervalo de líneas [116,123). Las filas que difieren son la 100-106.
* 526: el bit 5 está en [163,170). Difieren las filas 147-153.

`src/kof_main.c` (`band_build`, `band_colour`) arma esas imágenes por bandas de filas. Cada banda usa el estado
del log en su primera línea: VRAM, fuente del fix y la paleta con el banco y la sombra de cada fila. La pasada de
color es la de la CPU. El camino de una sola banda (sin cambios del latch) no cambia. Da las mismas imágenes y, con el
mismo mapa de memoria, los mismos tiempos de vídeo (TEST_RESULTS.md).

Registro de escrituras lleno (8192 entradas, `nhw.c` `split_log`). Cuando una escritura de la línea L encuentra el
registro lleno, MAME ya ha dibujado las líneas anteriores a L. Por eso:

* el renderizador arma y colorea ya las filas que faltan hasta la L-16 (`kof_main.c` `band_split`). Antes muestra
  la imagen anterior y toma un búfer de pantalla para esta;
* el registro se queda solo con lo que necesita el resto: las entradas del latch y del modo, y las escrituras de VRAM
  y de paleta de la línea L. La foto de VRAM pasa a ser la del principio de la línea L;
* si las escrituras de una sola línea no caben, para con «video write log full within one line». No se pierde
  nada en silencio.

El fotograma 277 de la BIOS llega a 8190 escrituras de paleta antes de la línea 122.

## Pendiente

* Cobertura (ver 9): tablas de saltos con desplazamientos de palabra
  (`move.w (pc,d0.w),d0; jmp (pc,d0.w)`), cuya longitud no se puede acotar
  sin más análisis; más combates como fuente de código caliente (cada
  personaje que no esté en las trazas carga superposiciones en su combate);
  contar en ares las instrucciones interpretadas (`m68k_interp_insns`, que
  `kof_main.c` del carril B puede imprimir en su línea de estado).
* Excepciones (TRAP, CHK, división por cero, ilegal) en el intérprete y en
  el código traducido: siguen parando en `m68k_exception` (kof98 no las usa
  en las capturas); falta su procesamiento con los tiempos de la microcódigo.
* Condición del trozo de planificador en el reinicio por watchdog (ver 5).
* CPU en la N64 (ver 7, perfil y pasos de la ronda): attract 9,47 ms y
  combate 18,50 ms de mediana en `kof98-cpu-bench.z64` (antes 13,27 y
  26,57); el objetivo del combate es ≤ 12 ms. Lo que queda, por orden de
  peso en el perfil: el código de los trozos (45 %), las esperas de caché de
  instrucciones al entrar en la capa de memoria, la foto de VRAM y paletas de
  cada fotograma (`snapshot`, 3,6 %: si el vídeo del carril B lleva su propia
  copia con las escrituras del registro, sobra) y el grupo de superposición
  21 llamado en cada fotograma del combate (0,85 % solo en el stub).
  Antes de esta ronda: el combate tenía 25,4 ms de mediana y 35 ms
  de máximo, y el objetivo era ≤ 18 ms. Las cargas de ventana ya no cuentan
  (0,005 por IRQ en combate estable). Lo que queda es el propio código
  caliente: unos 83 bytes de MIPS por instrucción 68K (530 KB para 6370
  instrucciones) frente a 16 KB de caché de instrucciones. Además hay unos
  1070 despachos por fotograma, un `CHK` de unas 7 instrucciones y `mr16`
  de unas 35 en el camino de RAM. Pendiente:
  * código caliente más pequeño: `CHK` fuera de línea donde no lo cubre
    el salto del bucle de espera; accesos a RAM sin la cadena de `if` del
    mapa cuando la dirección es de a5/a6 con base fija; agrupar el código
    caliente por afinidad, como las superposiciones;
  * búsqueda de entrada a trozo directa (sin `handler_of` ni búsqueda
    binaria) para los destinos de RTS y JMP más frecuentes;
  * medir en ares por función (contador de ciclos) antes de elegir.

  Las banderas perezosas de MOVE ya están y apenas cambian el tiempo; el
  RAM en línea lo empeora (ver 7). El coste lo dominan las esperas de
  memoria y la caché de instrucciones, no el número de instrucciones.
* Planificador 68000↔Z80 (ver 5):
  * no se modela el `synchronize` de `ymfm_sync_check_interrupts`, que el
    YM2610 hace cuando un acceso del Z80 cambia su estado de IRQ. En las
    capturas no ha hecho falta.
  * en la N64 el intercalado tiene que usar el `snd_cpu` recompilado del
    carril C en vez del intérprete de `hwz80.c` cuando la sm1 esté
    recompilada.
  * se supone que el reinicio por watchdog reinicia el Z80 en el mismo
    instante que la 68000 (como un `synchronize` de 0). Cuadra con el
    registro de E/S, pero no se ha desensamblado esa ruta.
* Attract en vivo con vídeo y sonido (no hecho): unir `cpu_main.c` con el
  bucle de `main.c` (foto + escrituras de cada fotograma a `lspc_build` y
  `rdp_lspc_draw`) y el latch a `kof_audio_latch`; la respuesta del Z80
  (`sound_reply`) hoy sale de la captura.
* Capa de hardware (ver 6): el calendario uPD4990A (sus bits vienen hoy del
  exterior con AUDIO_COIN), el latch de respuesta del Z80 (lo da el carril
  C), qué botón de la N64 es cada mando del mueble (decisión de diseño; la
  composición de los puertos ya está), servicio/test/DIP solo comprobados en
  reposo, la IRQ2 por posición de pantalla y la toma de la IRQ3 (si el juego
  las activa la capa marca `unmodelled`), las listas de sprites que el LSPC
  escribe en la VRAM 0x8600-0x87ff. La regla del espacio sin mapear
  solo se ha visto con `clr.b $3a000f`.
* Excepciones no modeladas (CHK, TRAPV, división por cero, línea A/F) paran
  con `PC_FAULT`; no se han visto en las trazas.
* Banderas que el manual deja indefinidas (DIVU/DIVS con desbordamiento,
  N/V de BCD) siguen el comportamiento conocido del 68000 pero aún no se han
  ejercitado contra MAME.
* La lectura de `-(An)` larga y el orden de bus de otras instrucciones de
  lectura-modificación-escritura no se han comprobado (solo afecta a E/S).
* Cobertura de código: 158 sitios indirectos, 38 sin destinos vistos; hacen
  falta más trazas (modos de juego, finales, jefes) para ampliar el mapa.
* Partes del microcódigo que el recorrido no sigue (MOVE a SR, ANDI/ORI/EORI
  a SR, RTE, TAS, MOVE USP, STOP, RESET): si una IRQ se activa justo dentro
  de una de ellas el banco para (no ha ocurrido en las capturas).
