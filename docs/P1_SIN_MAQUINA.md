# P1: la lógica recompilada sin la máquina alrededor (carril P1)

Plan: `docs/PLAN_REESCRITURA.md`, paso P1. Las lecturas de hardware salen de `docs/ARQ_NATIVA.md` §1.1.

## Modelo

- **Código.** Con `native68k.py --notime`, el código no lleva ciclos (`g_left`), ni puntos de comprobación con
  salida al intérprete exacto, ni esperas aceleradas, ni horas de acceso.
- **Paso de lógica.** El paso es el del bucle principal 0x202e: `clr 0x101000`, `addq 0x101008` y las llamadas a
  0x15c8, 0x14b8 y 0x1da6. Después el bucle espera en 0x204c-0x2052 a que la IRQ1 ponga 0x101000 = 0xffff.
- **VBlank.** La espera llama a `nat_p1_vblank()`. Esa función cierra el paso (imagen y comparación), apila el marco
  de excepción y llama directamente al manejador de la IRQ1, 0x584, que termina en RTE. Si el juego armó la IRQ2,
  llama también a su manejador, 0x5b8. No hay nsched, ni Z80, ni YM.
- **Escrituras al latch del Z80** (0x320000). Se anotan en una lista por paso, que usará P3.
- **Arranque.** El arranque de la BIOS no se ejecuta.
  - El estado inicial (registros, RAM de trabajo y de respaldo, VRAM, paleta, banco y LSPC) sale del port exacto
    actual, que es igual a MAME. Se toma en una IRQ1 que cae en la espera 0x204c-0x2052.
  - Desde ahí, P1 hace esa IRQ1 y entra en `nf_00202E`.

## Lo que el juego lee y depende del ciclo, en partida

| Lectura | Cómo queda en P1 | Efecto en la RAM de trabajo |
|---|---|---|
| 0x3c0006 en 0xC966 y 0x2EC32 (attract y título, no en partida) | El bit 3 siempre es 0 en MAME (`(v_counter << 7) \| anim`), así que el camino es el mismo. La línea solo queda en d7 | La línea puede llegar a la pila en el `movem` de una IRQ. Se excluye esa copia en la pila |
| 0x3c0006 en la IRQ1 (0x1F20 y 0x1F72) | `btst #3`, mismo camino; d7 se pisa enseguida | Ninguno |
| 0x3c0002, lectura de VRAM (0x4880) | VRAM al día: todas las escrituras son inmediatas | Ninguno |
| 0x320000, respuesta del Z80 | En partida no se lee. En el attract, 0xC11FEA usa la respuesta de la captura. En el arranque no se ejecuta | Ninguno en partida |
| 0x320001, bit 6 (TP), en 0xC12768, una vez por IRQ1 | Cambia cada 1464 ciclos: sin ciclos no se puede saber. Se toma la paridad del número de VBlank | Va a la RAM de respaldo 0xD00021-22, que no es RAM de trabajo. Se compara aparte y se lista |
| Instrucción en la que entra la IRQ1 | Siempre en la espera, como MAME en un cuadro normal. MAME apila 0x204c o 0x2052 según el ciclo | Se excluye la palabra del PC apilado |
| Ralentización: la IRQ1 llega a mitad de un paso | P1 no se ralentiza; una IRQ1 por paso | Los contadores de la IRQ (0x101004 y los de la BIOS) quedan atrás una unidad por cada cuadro sin paso. Se listan por dirección |
| IRQ2 (0x5b8, la paleta a mitad de pantalla) | Una llamada por paso, tras la IRQ1, si está armada | Paleta, no RAM de trabajo; se comprueba en la comparación |
| Mandos (0x300000, en 0x14C2 dentro del paso) | Por paso: los del cuadro de MAME en que empezó ese paso (tabla de cadencia de `pul_cadence.py`) | Ninguno |
| DSW, sistema y monedas (BIOS, IRQ1) | Por paso, igual que los mandos | Ninguno |

## Comparación

- En MAME, `e{n}_ram.bin` se toma a la entrada de la IRQ1, en 0x584.
- En P1, el paso k se compara en el mismo punto: a la entrada de su llamada a 0x584.
- El paso k se empareja con la última IRQ n en que el contador 0x101008 de MAME vale k: el paso ya ha acabado y el
  juego espera. Si la IRQ llega antes a mitad del paso, también vale k, pero no es la última.
- Toda diferencia sale listada por dirección, con su causa de la tabla de arriba. Las que no estén en la tabla son
  errores.

## Cartucho de medida (`make pulstar-p1.z64`)

`P1_STATE` (estado de una ejecución exacta en la entrada de un IRQ1 en la espera 0x204c, `NATHOST_P1STATE`) y `P1_IN`
(las lecturas de mandos de la ejecución P1 del host desde ese estado, `p1host` `P1_INTAB`). El código nativo es el de
`NATIVE_NOTIME=1` con la división en superposiciones del producto (`build/p1/ovl`, `src/native/p1_ovl.c`), el dibujo y
el registro de cuadros de `kof_main.c` (`KOF_P1`: sin Z80, YM2610, planificador ni guardado). `P1_INTERP=1`: las
funciones frías por el intérprete (mide de más en w5: unos 13 ms por paso). Para el orden de `.text`, el del producto
reajustado con `tools/icache_refit.py` (sin él, la CPU sube unos 4 ms por cuadro en la fase 1).

Medido en ares (un paso por cuadro; trabajo = CPU + vídeo, en ms):

| Ventana | pasos | trabajo medio | p95 | peor | CPU media | vídeo medio | > 16,896 |
|---|---|---|---|---|---|---|---|
| fase 1 (pasos 2971-5771) | 2801 | 13,17 | 16,14 | 19,92 | 8,31 | 4,86 | 53 |
| w3 (pasos 14705-14880) | 176 | 14,47 | 19,89 | 21,40 | 8,95 | 5,53 | 31 |
| w5 (pasos 10559-10694) | 136 | 28,44 | 32,85 | 35,86 | 20,97 | 7,47 | 136 |

Con las copias a VRAM a mano también en la primera pasada, las ventanas de superposiciones recolocadas y los sprites
en LZ4 (ver "Picos"):

| Ventana | trabajo medio | p95 | peor | CPU media | vídeo medio | > 16,896 |
|---|---|---|---|---|---|---|
| fase 1 | 12,11 | 14,47 | 18,05 | 7,44 | 4,67 | 2 |
| w3 | 13,30 | 18,11 | 18,92 | 7,98 | 5,32 | 24 |
| w5 | 18,58 | 20,96 | 22,39 | 11,63 | 6,95 | 109 |

Con las filas iguales de esas copias entregadas en bloque (`nhw.c` `nhw_vram_rows`; la RAM y la VRAM en líneas de 16
bytes) y el recorrido de la lista de objetos (0xC174, 0xC2DC, 0xC392, 0xC39C, 0xC40E, 0xC560) en una sola pasada en C, sin
ciclos, puntos de control ni bus (`nat_hand_pulstar.h` NH_PIPE):

| Ventana | trabajo medio | p95 | peor | CPU media | vídeo medio | > 16,896 |
|---|---|---|---|---|---|---|
| fase 1 | 10,16 | 12,02 | 14,79 | 5,74 | 4,42 | 0 |
| w3 | 11,42 | 14,66 | 16,80 | 6,34 | 5,09 | 0 |
| w5 | 15,50 | 17,60 | 18,70 | 8,82 | 6,68 | 18 |

(Solo con las copias en bloque: w5 17,79 de media y 20,13 de p95; w3 12,44 y 17,34; fase 1 11,29 y 13,67.)

Con la lista de sprites de `src/lspc.c` en una sola pasada cuando nadie escribe la VRAM durante la imagen (8b36826):

| Ventana | trabajo medio | p95 | peor | > 16,896 |
|---|---|---|---|---|
| fase 1 | 9,61 | 10,94 | 13,73 | 0 |
| w3 | 10,33 | 12,28 | 16,33 | 0 |
| w5 | 12,94 | 14,48 | 15,62 | 0 |

Las medidas son en ares y sin sonido.

La carga por paso (objetos y sprites) coincide con la de MAME en los mismos pasos. En MAME, w3 hace 175 pasos en 300
cuadros y w5 135: el arcade se ralentiza allí, y P1, con un paso por VBlank, no.

Exactitud por tramos (chain_play_s1, `NATHOST_P1SEGS`): 233 tramos entre ralentizaciones, cada uno desde el estado de
MAME; 10199 pasos comparados, 2 con diferencias, solo en contadores del BIOS por interrupción (0x10FD99, 0x10FD9F,
0x10FE8B, 0x10FEE4, 0x10FEED, 0x10FEF3). La tabla de 0x101738 (8 entradas de 16 bytes, la 3.ª en 0x101768) es una cola
de copias a la capa fija: las crea 0x1588 (origen, dirección de VRAM 0x7000-0x74ff, filas, módulo 0x20) y las ejecuta
0x1528. En los pasos 1822-2000, P1 crea las mismas copias que MAME en 178 de 179 pasos. Las diferencias son de hueco: en
MAME las copias duran más durante la ralentización. En el paso 1889, P1 repite la copia de 0x10e60 (ROM) a 0x729c, que
MAME omite; escribe los mismos bytes que ya hay en VRAM. No se pierde ningún objeto ni ningún evento.

En chain_game_s5 (70 tramos, 949 pasos) hay 10 pasos con diferencias, todas en 0x101006 (P1 0, MAME 1) y en el
primer paso comparado del tramo. No es estado de la lógica, sino la fase de los colores de la IRQ2 de la fase 5: la rutina
del VBlank la pone a 0 (0x1FA2) y la de la IRQ2 (0x1EBC) alterna con ella las paletas 0x401480 (y le suma 1) y
0x4014A0. En todo el programa solo la nombran esas dos rutinas (0x1EBC, 0x1ED8 y 0x1FA2). El código de fc47e57 da los mismos 10 pasos.

### El cartucho contra el anfitrión (`P1_HASH=1`)

`make pulstar-p1.z64 ... P1_HASH=1` escribe en cada paso el hash de la VRAM y la paleta (el de `p1boot` P1_VID) y el CRC-32 de la
RAM de trabajo. Los de la N64 en ares son los del anfitrión en todos los pasos: fase 1, 3101; w3, 341; w5, 541.

### Picos

- **Intérprete.** En el cartucho, `nat_rq16` daba 0 si la página de la P-ROM no estaba en memoria; `nh_vread` lo
  tomaba por una instrucción desconocida y dejaba esa copia (0x9e02e, 0x9f782) al intérprete para siempre: 354
  instrucciones por paso en w5 y 24 en las demás. Ahora se trae la página. Quedan 0 por paso.
- **Superposiciones.** `ovl_place.txt` era de otra agrupación. `tools/gen_p1.sh` coloca los 610 grupos con los órdenes de
  las capturas (`NATHOST_OVLSEQ`, `build/meas/ovlseq`; los de la agrupación de 690, pasados a esta por funciones;
  desde P9 son los de esta misma agrupación) en 64 ventanas, con la memoria
  del planificador, que aquí no corre. Cargas contadas sobre esos órdenes: 261292 con la colocación anterior, 11399 con
  32 ventanas recolocadas, 3617 con 64.
- **Sprites.** Un bloque que falta costaba 238 us de media con aPLib y 180 con LZ4 (`build_game_romfs.py`, 3,5 MB más de
  cartucho; los 32768 bloques decodificados son iguales a los de antes).
- **Lógica.** Ventana desde el encendido, pasos 2300-6000 (`p1boot` P1_SAVE; título, START y comienzo de partida),
  pasos de más de 16,896 ms (sin los dos primeros del cartucho): 92, 34 con las superposiciones y 26 con LZ4. De los 21
  desde el tercero, 16 pasarían también sin ninguna carga: la inicialización de escena (31 ms en el peor) y otros pasos
  en los que el anfitrión también tarda de 2 a 7 veces la mediana.

## P2: cartucho jugable (`make pulstar-p1.z64 P1_PLAY=1`)

El método de Metal Slug X64: sin ciclos, sin Z80 ni YM2610. Un paso empieza en el primer VI de la N64 después del
fin del anterior (`src/native/p1_n64.c` `play_vblank`). Si un paso no cabe en un campo, la imagen anterior sigue un
campo más.

- **Arranque.** Desde el encendido, con la BIOS: la pantalla de DIP y la RAM de respaldo son las del producto, sin un
  estado capturado que las fije. La BIOS solo necesita el tiempo en VBlanks y en bucles de retardo; se da así:
  - **Reloj.** `p1_now` (ciclos desde el encendido) avanza a cada VBlank (a su cuadro) y en las esperas de abajo.
  - **TP del uPD4990A** (`src/neo/upd4990a.c`, el de MAME, sobre `p1_now`). La espera de un flanco (0xC11D94,
    `nat_hand.h`) salta al siguiente VBlank si la IRQ1 no está enmascarada y llega antes; si no, al siguiente cambio
    de TP. La prueba de la BIOS (0xC11BDC, VBlanks en un periodo de TP, entre 0x39 y 0x3f) pasa.
  - **Respuesta del sonido** (`src/audio/snd_proto.c`). Una lectura de 0x320000 con un cambio pendiente lleva el
    reloj hasta él: el Z80 ha contestado antes de la siguiente lectura.
  - **Watchdog** (1 622 014 ciclos tras la última escritura en 0x300001). Los bucles de retardo
    (`native68k.py` NOTIME, `nat_p1_delay`) suman sus ciclos al reloj. El del cartucho en 0xA94 (0x30d40 vueltas)
    supera el periodo. Se hace entonces el reinicio de MAME: hc259 a 0, sonido reiniciado y el 68000 desde los vectores.
    Igual que en `chain_boot` (reinicio en el fotograma 290), la segunda arrancada no llama a 0xAFE (0x10003a sigue
    a 0).
- **Mandos**: los de `kof_main.c` `read_pads` (vía `nhw_inputs`), leídos en cada acceso.
- **Sonido**: cada orden va a `p3_sound_cmd(uint8_t)`. Esa función es débil y vacía en `p1hw.c`; la define el carril
  P3.
- **IRQ2** (temporizador de posición; bandas de paleta de las fases 3 y 5). Se modela como en MAME (`nsched.c`):
  - La recarga DPV (572 ciclos dentro del cuadro) arma el temporizador con el control (0x40) y el periodo del paso
    anterior.
  - Dispara en DPV + k·periodo, con repetición si el control tiene 0x80, hasta la siguiente DPV. Con 0x10, levanta
    la IRQ2.
  - P2 hace esos disparos tras el paso, antes de la VBlank siguiente, cada uno en su ciclo del reloj de nhw. Así
    las escrituras de paleta del manejador caen en su línea: disparo + 354 ciclos hasta la primera palabra, y luego 4
    ciclos por palabra.
  - Lo que falta, y sin tiempo no se puede saber, es el resto de la instrucción en curso cuando llega el disparo. Se
    toma 0.

### Imagen contra MAME (`tools/p2_pics.c`, `tools/p2_mkpics.py`)

- Cada imagen de MAME de `frames_video` se dibuja dos veces con `src/lspc.c`:
  - con el estado inicial y las escrituras de MAME (control del renderizador);
  - con lo que dibuja P2: el estado tras el paso emparejado y, en la fase 5, las palabras de la IRQ2 en las líneas
    del modelo.
- Hashes de VRAM y paleta por paso (`p1boot` P1_STATE/P1_IN/P1_VID) frente a los cuadros de MAME. En la fase 1
  (cuadros 6000, 7000, 8000 y 9000 de `chain_play_s1`), el estado de MAME al empezar la imagen es el de P1 tras el
  paso k, y al acabarla el del paso k+1, bit a bit.

| Cuadros | Control | P2 |
|---|---|---|
| fase 1: 6000, 7000, 8000, 9000 | 4 iguales | 4 iguales, píxel a píxel |
| s3: 42000, 45000, 50000, 55000, 60000, 65000 | 6 iguales | 5 iguales; 45000: 122 píxeles (desgarro de MAME: la parte de arriba muestra aún el paso anterior) |
| s5: 92000, 100000 (sin IRQ2) | iguales | 108 y 12 píxeles (desgarro, filas de arriba) |
| s5: 104000, 105000 (IRQ2 en las líneas 75-76 y 174) | iguales | 33 y 9 píxeles, todos en la línea 75: las palabras de paleta en la frontera dependen del resto de instrucción no conocido |

- En s3 y s5, la parte "P2" es el estado final de MAME, no una ejecución emparejada de P1. Las tablas de
  esas ventanas no llegan a sus cuadros con imagen. En esas fases, P2 y MAME solo se han comparado por IRQ, con
  P1.
- `p1boot` desde el encendido, al pulsar START: 0xC560 se desbordaba (d1 = 0xffff) solo en el anfitrión. La causa era del
  arnés: `rom[]` tenía 2 MB y la P-ROM tiene 3 MB, así que el segundo banco (0x200000 de la imagen) se leía fuera de la
  tabla. Con el tamaño completo, START en 65 momentos (VBlank 700 a 6908, cada 97) da 4000 VBlanks más sin error. En la
  N64 no se puede dar: las páginas cubren los 3 MB (`GAME_PROM_SIZE`), y una lectura más allá para con error
  (`nhw.c`, `unmod`). `p1boot` ahora se niega a cargar una imagen que no quepa.

### Monedas (`tools/check_coin.sh`)

Sin partida, con créditos (DSW 0xff) o en juego libre (0xbf, el del cartucho), la BIOS atiende la moneda dentro de la IRQ1 del juego y no vuelve de ella: manda
7F (`COIN_SOUND`, 0x5F4), abre las interrupciones (0xC112F8), espera un VBlank (0xC18714), pone su pila (0xC11306
`lea $10f300,sp`) y entra otra vez en la rutina USER del juego (0x5D0). `nat_p1_take_r` volvía siempre a la espera
de 0x204C, con la pila nueva y la ejecución abandonada: el VBlank seguía, el juego no. Ahora, si el manejador no vuelve a
la dirección de la espera, la ejecución sigue en la que dejó, desde arriba (`native_rt.h`, `nat_p1_handler_r`).
Ninguna captura metía monedas.

- Tres capturas nuevas de MAME desde el encendido (4200 cuadros, fuera de git): moneda en el attract y en el
  título, START, monedas de las dos ranuras, START de 2P y servicio en partida; y servicio en el attract, ranura 2, las
  dos a la vez, START de 2P (DSW 0xff); y la primera otra vez con 0xbf. La ejecución con tiempo (`nathost`) sale igual que MAME.
- Por tramos: 3018, 3135 y 3018 pasos; 2, 1 y 2 con diferencias. Una es el PC apilado durante la espera de 0xC18714; las otras,
  los contadores de VBlank de la BIOS en un paso final de tramo que en MAME tomó dos interrupciones.
- A través de la moneda, desde el paso 377 del attract: 560 pasos seguidos, con el reinicio del USER dentro. La RAM del
  juego es igual salvo 0x101004 (cuenta de VBlanks) en su arranque; quedan los contadores de VBlank y teclas de la BIOS
  (0x10FD99, FD9F, FDDB, FE8A, FE8B, FEE1, FEE4, FEED, FEF3), porque el arranque toma en MAME dos interrupciones más.
- `tools/check_coin.sh`: 208 partidas (0xff y 0xbf) desde el encendido con moneda (ranura 1, ranura 2, servicio, las dos, dos seguidas)
  entre los VBlanks 845 y 6500 y START después; en todas empieza la partida del jugador que pulsa. Con el código anterior
  fallan todas (15 de 15 con `--quick`).
- 7F sí suena (driver: tipo 5, FM/SSG; MAME 0.264 con `-wavwrite`): solo, unos 65 cuadros. En la primera moneda del attract la
  BIOS manda 03 un cuadro y pico después y lo corta a los pocos cuadros; en el título y en partida suena entero.
- En ares (cartucho con sonido de a710be6): moneda en el attract, en el título y con la partida en marcha, START entre
  medias; créditos 1, 2 y 3 y la partida empieza.

Cartucho con sonido de 310e81a en ares: opciones cambiadas, dos monedas, START, fase 1 sin tocar los mandos hasta perder
las tres naves, moneda y START en la cuenta de continuar, otra vez hasta el final, GAME OVER y tabla guardada. En el
segundo encendido las opciones siguen. La música 80 pasó de la primera a la segunda vuelta en la fase 1 (cartucho de prueba con
los mandos por pasos y P3_LOOPCHK): las 8 muestras de la costura son las mismas.

### Pantalla de parada (`src/kof_crash.c`)

Antes, `P1_FAIL`, los errores de las superposiciones, `nat_fatal` y un `abort` dejaban la imagen quieta o en negro sin texto, y la
pantalla de libdragon para excepciones y aserciones pide memoria para otra pantalla, que este cartucho puede no tener. Ahora toda parada
del cartucho P1 dibuja, con la CPU y sobre el búfer que enseña el VI (sin heap, interrupciones, RSP ni RDP): el tipo, el motivo, PC, RA, SP,
el paso de lógica, la cadena de llamadas y el commit. Las direcciones se buscan en el ELF de ese commit (guardarlo con cada ROM entregada).

| tipo | de dónde |
|---|---|
| `ERROR` | `fail`, `P1_FAIL`, `nat_fatal` (con el PC del 68000), superposiciones |
| `EXCEPTION n` | excepción de la CPU, con BADV y CAUSE |
| `ASSERT`, `ABORT` | nuestras y de libdragon (`--wrap`) |
| `RSP` | RSP parado o sin acabar a tiempo: SP_STATUS, DP_STATUS y PC del RSP |
| `HANG` | 10 s sin un paso de lógica (`KOF_CRASH_HANG_S`); el PC es el interrumpido |

Probado en ares con cada parada provocada en el paso 400 (`P1_PLAY=1 KOF_CRASH_TEST=1..10`) y antes de abrir la pantalla (`11`): las 11 enseñan el texto.
Lo que no puede enseñar: un bucle con las interrupciones cerradas, un cuelgue antes del primer paso (la vigilancia empieza ahí) o que
la consola deje de ejecutar.

### Pila, RAM sin iniciar, y mezclador con el RDP ocupado

- `KOF_STACKTEST=1`: al encender llena de un patrón el heap y la pila sin usar, y mide la palabra más honda que cambia. En ares, la partida de
  la prueba final (opciones, monedas, fase 1, continuar, fin): 7080 bytes de 65536, alcanzados en el arranque;
  las ventanas de las fases 3 y 5 (con IRQ2), 5840. Con el patrón, los registros por cuadro (`P1_HASH`: vídeo, RAM y mandatos del RDP) son iguales a los de
  la ejecución normal en las tres ventanas (3101, 341 y 541 pasos). El IPL3 de libdragon borra la RAM en la consola: la prueba es más dura.
- `KOF_HWSTRESS=1`: hash de cada imagen acabada. Con `2`, además, listas de alta prioridad seguidas mientras trabajan el RSP y el RDP, y `rsp_rects.S`
  se para tres veces en cada envío. 3000 cuadros del attract con sonido: 414274 listas, 110786 de ellas pedidas con el RDP ocupado; las 2884 imágenes
  comunes a las dos ejecuciones son iguales. (Al cambiar el valor hay que borrar `build/src/rsp_rects.o`.)

### El coste del sonido (`P1_SND=orden`)

El cartucho de medida con el sonido puesto: `P1_SND` es la orden de música (hexadecimal) que sonaba en el estado, la última 80-BF de la captura antes de
su ciclo (8C en las ventanas de las fases 3 y 5). Trabajo por paso en ares, sonido incluido, en ms (media / p95 / peor; pasos de más de 16,896):

| ventana | sin sonido | con sonido, antes | con sonido, ahora |
|---|---|---|---|
| fase 5 (136 pasos) | 12,99 / 14,61 / 15,92; 0 | 14,72 / 17,46 / 19,14; 11 | 13,89 / 15,71 / 16,86; 0 |
| fase 3 (176 pasos) | 10,40 / 12,44 / 16,55; 0 | 11,69 / 14,91 / 18,99; 1 | 11,21 / 13,76 / 17,22; 1 |

- Antes se mezclaba un búfer entero (1/25 s) de una vez y la CPU esperaba al RSP en cada mezcla. Ahora cada paso mezcla el tiempo pasado y deja la última
  parte en cola; el paso siguiente recoge las posiciones (`tools/patch_mixer.py`, `src/audio/p3_sound.c`). Las órdenes entran al empezar la mezcla siguiente.
- `P3_PCMHASH=1|2` (con `P1_SND`): 233 búferes de la ventana de la fase 5, iguales con la espera de libdragon y sin ella.
- (Hasta 09e0496; desde 6e0411d la espera va aparte, P7.) `cpu68k` de KOF LIVE incluye la espera al VI de `play_vblank`. Tras un paso largo la cola de imágenes queda vacía y cada paso espera ahí: la cifra sube a
  unos 13 ms (`wait` baja a 18 us) con el juego a su velocidad. No es carga. La intro de cabina, por paso (KOF_FRAME_LOG), queda bajo 15 ms salvo su carga
  (39 ms).

## P5: el juego entero, fase a fase (método nuevo)

Capturas de ventana de MAME 0.264 (`build/cap`, una partida, Free Play): `chain_game_s2` a `chain_game_s9` y
`chain_ending`. Cada fase arranca desde su estado, como en P1, con los mandos grabados de la captura.

Herramientas:

- `tools/p1_phase.sh CAPTURA DIR NOMBRE`. Hace la ejecución exacta (`check_native.sh`, `NATIVE_NODIFF`) con su estado
  en la primera interrupción de espera de la ventana (`AT=n` para otra), su tabla de IRQ, sus lecturas de puertos y
  las escrituras del latch de sonido (`NATHOST_P1SND`). Después corre `p1host` hasta el final de la fase y compara con
  `tools/p1cmp.py` (RAM de trabajo en cada paso) y con `tools/p1snd.py` (órdenes de sonido).
- `tools/p1snd.py` comprueba dos cosas:
  - que los bytes de la ejecución exacta son los del `IOW 320000` de la captura;
  - que las órdenes de P1 son las mismas, con el mismo byte y el mismo contador de lógica (0x101008) al escribirlas.
- `tools/p1host.sh` construye `p1host` y `p1boot`.
- `tools/p1_window.py` y `tools/p1_bench_win.sh` eligen el tramo de 300 pasos más pesado de cada fase (el que más
  interrupciones de MAME tiene por paso: las ralentizaciones del arcade). Sacan el estado exacto de ese tramo y la
  tabla de mandos de P1.
- `tools/p1_ares_win.sh` ejecuta en ares el cartucho de medida (`KOF_FRAME_LOG=1`) y luego `tools/p1_work.py`.
  - Con `P1_ZPROF=3,300 P1_ZPROF_MIN=240` se hace el muestreo de rutinas (`tools/p1_zprof.py`). Solo cuenta los pasos
    con al menos 12 ms de CPU nativa.

### Anfitrión

En ninguna fase hay errores ni cuelgues. Cada ejecución llega al final de la captura o al cambio de fase: el contador
de lógica vuelve a 0 o 1, y ahí el emparejamiento por contador de `p1host` termina.

| Fase | Pasos P1 | Comparados (MAME en la espera) | Con diferencias fuera de la pila | Órdenes de sonido (P1, iguales en byte y paso) |
|---|---|---|---|---|
| 2 (`s2`) | 14743 | 2629 | 2439 | 7207 |
| 3 (`s3`) | 18156 | 1934 | 1932 | 4657 |
| 4 (`s4`) | 13259 | 969 | 959 | 5684 |
| 5 (`s5`) | 11927 | 898 | 828 | 4187 |
| 6 (`s6a`) | 19084 | 1847 | 1843 | 7360 |
| 6, final (`s6b`, desde la IRQ 142249) | 50 | 48 | 1 | 7 |
| 7 (`s7`) | 10595 | 1174 | 1155 | 3359 |
| 8 (`s8`) | 11323 | 1184 | 1169 | 4134 |
| 9 (`s9`, desde la IRQ 176963) | 8752 | 214 | 211 | 4095 |
| final (`chain_ending`) | 7381 | 6400 | 6220 | 11 |

- **Diferencias de RAM**, por dirección (`p1cmp.py --show 400`, salida en DIR/NOMBRE.cmp). Las direcciones que difieren en más
  pasos (cientos o miles por fase) son de dos clases, las dos debidas a la ralentización:
  - contadores por interrupción: 0x101004/5 y los del BIOS 0x10FD99, 0x10FD9F, 0x10FE89-0x10FE8B, 0x10FEE4, 0x10FEED,
    0x10FEF3;
  - la cola de copias a la capa fija, 0x101738-0x1017B7 (diferencias de hueco, ver "Exactitud por tramos").
- **Diferencias sin explicar** (para el carril P4), en pocos pasos por fase:
  - 0x103411-0x1034A1 (cada 0x10) y 0x105575-0x105775 (cada 0x40): de 1 a 71 pasos por fase, en las fases 2-8;
  - 0x10FD95-0x10FD98 y 0x10FEE9-0x10FEEC (BIOS): hasta 21 pasos;
  - 0x101000/1, 0x1013AB/AD y 0x10F2FB: de 1 a 5 pasos;
  - 0x101530/0x10153F (fase 3), 0x10158F/90 (fase 7);
  - en el final, 0x10150F-0x10151D y 0x101531 (12 pasos).

  No se ha comprobado si vienen también del hueco. La prueba sería la de "Exactitud por tramos" (`NATHOST_P1SEGS`):
  cada tramo desde el estado de MAME. Cuesta unos 217 KB de disco por tramo, y la fase 7 tiene unas 3000
  ralentizaciones.
- **`s6b`.** Arrancando en su primera espera (IRQ 142243), P1 se separa en unas 2900 direcciones desde el primer paso
  comparado. Las cinco IRQ siguientes de MAME no caen en la espera. Desde la siguiente espera (142249), solo queda la
  cola en el último paso. El punto de arranque cuenta: no debe tomarse una espera seguida de IRQ fuera de ella.
- **Sonido.** La ejecución exacta da los mismos bytes que el `IOW 320000` de MAME en toda la ventana. Cuando la captura
  termina, a MAME le queda como mucho una escritura más.
- **Ritmo.** En los tramos más pesados, MAME nunca está en la espera: tarda de 1,7 a 2,7 interrupciones por paso. P1
  hace un paso por VBlank. El ritmo del arcade en esas ralentizaciones no lo reproduce ni P1 ni P2 (abajo, columna
  "campos P2").

### ares (cartucho de medida, tramo más pesado de cada fase, 298 pasos)

Trabajo = CPU + vídeo, en ms. "Campos P2" estima los campos de 16,896 ms que tardaría P2 (sin el sonido, unos 0,5 ms
más): la suma de los techos de trabajo/16,896. "IRQ MAME" son las interrupciones de MAME en el mismo tramo.

| Fase | media | p95 | peor (paso) | CPU media | vídeo medio | > 16,896 | > 15 | campos P2 | IRQ MAME |
|---|---|---|---|---|---|---|---|---|---|
| 2 | 18,89 | 21,64 | 23,89 (61) | 12,40 | 6,49 | 254 | 276 | 552 | 580 |
| 3 | 16,26 | 19,14 | 20,86 (5) | 11,28 | 4,98 | 134 | 225 | 432 | 556 |
| 4 | 22,61 | 25,64 | 28,23 (22) | 16,71 | 5,90 | 279 | 281 | 577 | 725 |
| 5 | 18,75 | 22,75 | 26,55 (284) | 12,65 | 6,10 | 211 | 272 | 509 | 654 |
| 6 | 22,12 | 26,17 | 28,19 (61) | 16,37 | 5,75 | 295 | 298 | 593 | 800 |
| 7 | 15,58 | 18,99 | 21,86 (82) | 10,68 | 4,90 | 101 | 150 | 399 | 502 |
| 8 | 17,97 | 20,71 | 22,81 (61) | 12,98 | 4,99 | 208 | 290 | 506 | 658 |
| 9 | 19,33 | 20,90 | 25,25 (104) | 13,15 | 6,18 | 286 | 293 | 584 | 699 |
| final | 11,94 | 12,45 | 15,41 (3) | 6,23 | 5,71 | 0 | 1 | 298 | 355 |

- Ningún tramo tiene errores. Todos llegan a `KOF P1 END`.
- Los pasos de cada tramo son los de MAME: `p1host` da 0 diferencias en los 300 pasos de cada uno.
- Para comparar, el comienzo de la fase 7 (831 pasos desde el estado de la fase) da media 14,56, p95 16,73, peor 19,06
  y 32 pasos por encima de 16,896.

### Rutinas más caras en los pasos lentos

Muestreo cada 50 us, solo en los pasos con 12 ms o más de CPU nativa. Son ms por paso guardado. El muestreador suma su
propio coste, así que las cifras sirven para ordenar, no como tiempos. No incluye el vídeo, que se hace en la llamada de
cuadro.

| rutina | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | media |
|---|---|---|---|---|---|---|---|---|---|
| nf_00C39C | 1,82 | 1,54 | 2,79 | 2,23 | 3,10 | 1,62 | 1,84 | 2,58 | 2,19 |
| nf_00C40E | 1,72 | 1,64 | 2,37 | 1,80 | 2,51 | 1,58 | 1,86 | 2,02 | 1,94 |
| nh_vrun | 1,43 | 1,46 | 1,42 | 1,49 | 1,46 | 1,42 | 1,46 | 1,42 | 1,45 |
| nf_00C174 | 1,22 | 1,13 | 1,74 | 1,25 | 1,78 | 1,04 | 1,31 | 1,42 | 1,36 |
| nhw_vram_run_copy_x | 0,88 | 0,80 | 0,89 | 0,73 | 0,76 | 0,92 | 0,92 | 0,80 | 0,84 |
| nf_0045DA | 0,67 | 0,85 | 0,60 | 0,56 | 0,64 | 0,84 | 0,84 | 0,75 | 0,72 |
| nat_w16_bus_c | 0,52 | 0,45 | 0,66 | 0,54 | 0,55 | 0,51 | 0,48 | 0,51 | 0,53 |
| nf_00C2DC | 0,30 | 0,22 | 0,63 | 0,35 | 0,46 | 0,29 | 0,30 | 0,27 | 0,35 |
| nf_00C392 | 0,27 | 0,23 | 0,48 | 0,44 | 0,43 | 0,19 | 0,27 | 0,33 | 0,33 |
| nat_r32_bus_c | 0,24 | 0,42 | — | 0,34 | 0,51 | 0,42 | — | 0,07 | 0,25 |
| nf_014356 | 0,32 | 0,39 | 0,19 | — | 0,36 | 0,27 | 0,36 | — | 0,24 |
| nf_00BC88 | 0,14 | — | 0,61 | — | 0,24 | — | 0,44 | 0,17 | 0,20 |
| nf_00C1EC | 0,15 | 0,15 | 0,28 | 0,12 | 0,33 | 0,09 | 0,26 | 0,21 | 0,20 |
| nh_c5a0 | 0,19 | 0,25 | 0,16 | 0,24 | 0,24 | 0,21 | 0,12 | 0,15 | 0,20 |
| set_ccr | 0,18 | 0,17 | 0,22 | 0,19 | 0,23 | 0,16 | 0,19 | 0,20 | 0,19 |
| nf_011A7A | — | — | 0,10 | — | — | 0,09 | — | 1,09 | 0,16 |

- "—": la rutina no está entre las 30 primeras de esa fase.
- Las superposiciones (64 ventanas, por encima de los 2,5 MB del muestreo) se cuentan aparte: del 1 al 10 % de las
  muestras (fase 4: 10882 de 122744).
- En el final, ningún paso llega a 12 ms.

### Disposición de `.text` (`build/native/pulstar_p1_layout.ld`)

Una sola orden la hace entera desde la ROM y las capturas: `tools/p1_layout.sh` (ventanas de las diez fases y de la partida sola,
cartucho sin orden, trazas en ares y colocación). No parte de ninguna disposición anterior. Después se pone su md5 en `P1_LAY_MD5`.
Si el archivo falta o su md5 es otro, el Makefile se para; `P1_NOLAY=1` construye sin orden a propósito y `P1_LAY_MD5=` acepta otro
archivo. `build/p1/lay_in.ld`, la derivada del producto, ya no se usa.

### Guardado (ares)

Prueba con la ROM `f021044` montada con el paquete a 32 kHz. El paso `gameover` deja correr 1500 cuadros más,
porque ares tarda en volcar la FlashRAM. Resultado, en orden:

- `KOF SAVE request: sectors 5`;
- se escriben los sectores 0 y 2;
- no hay más peticiones de guardado después de la copia de la ranura;
- ningún error, assert ni parada.

El segundo encendido, con la FlashRAM guardada, se ha hecho con 6e0411d (P7).

## P6: lo que no cubre ninguna captura de fase (host)

Base: lane-p4 310e81a, que incluye a710be6 (la moneda), 47c54ee y a88853c (sonido).

### Sin tiempo, desde el encendido (`tools/check_cases.py`, p1boot, DSW 0xff y 0xbf)

Todas las ejecuciones llegan al final, sin error ni parada. Ninguna se queda quieta más que el logo de la BIOS
(474 VBlanks en MAME): la parada más larga fuera del logo es de 2 VBlanks.

- **Continuar tres veces** (moneda y START con 0xff, START con 0xbf). Sale la pantalla de continuar en los VBlanks
  7734, 9801, 11868 y 13935. Cada continuación vuelve a la partida 130 VBlanks después del START. A la cuarta se deja
  agotar la cuenta atrás (13935-14612): tabla de nombres (estado 3), GAME OVER en 15025 y vuelta al attract.
- **Cuenta atrás agotada sin continuar**: 7734-8411, nombre, GAME OVER en 8824 y attract.
- **Créditos sobrantes** (0xff): con dos créditos sin usar, la BIOS arranca la partida sola 1821 VBlanks después
  del attract (unos 30 s: el arranque forzado del MVS).
- **2.º jugador durante la partida del 1.º** (moneda 2 y START 2): no entra. MAME 0.264 tampoco lo deja entrar:
  captura nueva `p6_p2join`. En el host la RAM es igual a la de MAME, salvo los contadores de VBlank.
- **Interruptor TEST** en el attract (VBlank 1600) y en partida (4000): la BIOS se queda en su espera de VBlank
  (0xC18714) en cada cuadro, sin paradas.
  Captura nueva `p6_test`: la ejecución exacta acaba bien. P1 contra MAME no se puede comparar con este método:
  p1host empareja por pasos de la lógica del juego, y el menú de la BIOS no tiene ninguno. Queda pendiente.
- **Demo sin tocar nada**: 32 000 VBlanks, 15 reinicios del contador de pasos, ciclo de 4771 VBlanks. En MAME el
  ciclo es de 4837 cuadros: las ralentizaciones de las demos no están en P1. Parada más larga: 468 (el logo).

### Contra MAME, por tramos (`tools/p1_cases.sh`, p1host con las tablas de la ejecución exacta)

| Tramo | Captura | Pasos | Con diferencias |
|---|---|---|---|
| dos jugadores desde los dos START | chain_2p f2410 | 5422 | 4578 |
| GAME OVER del 1.º, sigue el 2.º | chain_2p f7000 | 956 | 737 |
| cuenta atrás del 2.º agotada | chain_2p f8000 | 1253 | 878 |
| continuar con START | chain_irq2 f14963 | 875 | 829 |
| GAME OVER sin continuar (opciones) | chain_opts_s1 f7700 | 939 | 532 |
| vuelta al attract | chain_opts_s1 f8600 | 302 | 0 |
| P2 intenta entrar | p6_p2join f3300 | 987 | 99 |
| naves perdidas después de 50 000 puntos | chain_best f22700 | 2209 | 1837 |

Las órdenes de sonido son iguales en byte y paso en todos los tramos menos en chain_best f22700. Allí la 153.ª orden
(EA) la manda P1 en el paso 710 y la ejecución exacta en el 736. La RAM del juego en esos pasos solo difiere en las
clases de abajo. Está sin explicar: puede ser la etiqueta de paso en un tramo que lleva la BIOS (el contador
0x101008 parado) o un adelanto real. Pendiente para lane-p4.

Sin hacer por falta de disco (la guarda de 3 GB de `check_native.sh`): chain_2p f9000 (vuelta al attract) y
chain_best f24500 (entrada del nombre). El nombre sí pasa en `check_cases.py` (estado 3 tras cada cuenta atrás).

Las diferencias de RAM son de las clases ya conocidas:

- los contadores de VBlank del juego (0x101005) y de la BIOS (0x10FD99, FD9F, FE8A, FE8B, FEE4, FEED, FEF3);
- la cola de copias de la capa fija (0x101738…, un paso);
- 0x103411… y 0x1055B5… (P5);
- 0x10FDBA (un paso, en el GAME OVER).

Un caso que parecía nuevo resultó ser del banco de pruebas: 0x10FDB0/1 (créditos que descontar) vale 00 en p1host
y 01 en MAME en chain_2p f8000. Lo escribe la llamada a CREDIT_CHECK (0xC00450 → 0xC117CE). Su lectura del DSW en
0xC117E0 no tiene pareja en la ejecución exacta (p1host lo avisa al pararse en el arranque). En p1boot, con el DSW
de verdad, vale 01/01 desde el VBlank 961, como en MAME.

### P6: el tramo más pesado de cada fase en ares, con el código de 230d1e4

Mismos tramos y columnas que en P5 ("ares", arriba); el código es el de 230d1e4 con e981570 (solo el muestreador).
Los estados de los tramos se sacaron otra vez con la ejecución exacta, en la interrupción de P5 de cada tramo.

| Fase | media | p95 | peor (paso) | CPU media | vídeo medio | > 16,896 | > 15 |
|---|---|---|---|---|---|---|---|
| 2 | 13,24 | 15,31 | 18,14 (61) | 8,66 | 4,58 | 3 | 23 |
| 3 | 12,12 | 13,88 | 15,52 (12) | 8,10 | 4,01 | 0 | 5 |
| 4 | 14,33 | 16,41 | 23,20 (22) | 10,25 | 4,09 | 7 | 89 |
| 5 | 12,73 | 15,15 | 18,13 (284) | 8,67 | 4,06 | 3 | 16 |
| 6 | 14,46 | 17,07 | 19,65 (61) | 10,44 | 4,02 | 22 | 120 |
| 7 | 11,01 | 12,61 | 16,59 (82) | 7,13 | 3,88 | 0 | 2 |
| 8 | 12,42 | 13,97 | 16,75 (3) | 8,43 | 3,99 | 0 | 5 |
| 9 | 12,80 | 13,98 | 18,27 (104) | 8,71 | 4,09 | 1 | 6 |
| final | 9,02 | 9,54 | 15,48 (3) | 5,18 | 3,84 | 0 | 1 |

Todos llegan a `KOF P1 END` sin errores. Con b45f1ff (310e81a más las herramientas de P5) los números son los mismos
con una diferencia de ±0,15 ms.

**Cuidado con `P1_ZPROF`.** Las banderas `P1_ZPROF*` no entraban en `KOF_FLAGS_STAMP`. Un `build/p1/p1_n64.o` hecho con
el muestreador se quedaba en las builds siguientes con su temporizador de 50 us. Una tabla medida así salió un 50 % más
lenta (fase 2: 19,79 ms). Ahora esas banderas (y las demás del cartucho P1) entran en el sello.

Vídeo por etapa (µs por imagen, media de los 300 cuadros; `KOF VIDEO` y `KOF VP`):

| Fase | copia | construcción | (SCB3) | (sprites) | (fija) | color | (espera TLUT) | decodif. | dibujo | envío |
|---|---|---|---|---|---|---|---|---|---|---|
| 2 | 187 | 2752 | 274 | 1934 | 302 | 788 | 505 | 707 | 97 | 197 |
| 3 | 184 | 2844 | 291 | 2008 | 308 | 732 | 418 | 122 | 98 | 199 |
| 4 | 160 | 3179 | 316 | 2302 | 330 | 446 | 192 | 157 | 97 | 203 |
| 5 | 186 | 3220 | 310 | 2336 | 335 | 410 | 139 | 115 | 97 | 200 |
| 6 | 154 | 3031 | 319 | 2139 | 340 | 547 | 264 | 149 | 97 | 209 |
| 7 | 160 | 2574 | 286 | 1743 | 321 | 917 | 708 | 63 | 97 | 198 |
| 8 | 159 | 2608 | 278 | 1784 | 323 | 973 | 677 | 148 | 99 | 200 |
| 9 | 164 | 3480 | 327 | 2588 | 334 | 217 | 24 | 198 | 97 | 200 |
| final | 183 | 3153 | 312 | 2344 | 257 | 256 | 95 | 21 | 98 | 194 |

Rutinas más caras de la CPU, con el mismo método que en P5 (`P1_ZPROF=3,1000 P1_ZPROF_MIN=240`, ms por paso
guardado). En el final no se guarda ningún paso.

| rutina | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | media |
|---|---|---|---|---|---|---|---|---|---|
| nhp_c39c | 1,20 | 0,98 | 1,77 | 1,47 | 1,75 | 1,06 | 1,25 | 1,39 | 1,36 |
| nhp_c40e | 1,02 | 1,11 | 1,41 | 1,32 | 1,65 | 1,16 | 1,15 | 1,18 | 1,25 |
| nf_00C174 | 0,93 | 0,88 | 0,74 | 0,97 | 0,96 | 0,69 | 0,67 | 0,94 | 0,85 |
| nf_0045DA | 0,72 | 0,90 | 0,58 | 0,60 | 0,66 | 0,84 | 1,00 | 0,74 | 0,76 |
| nhw_vram_rows | 0,61 | 0,61 | 0,61 | 0,61 | 0,61 | 0,63 | 0,62 | 0,63 | 0,62 |
| nat_w16_bus_c | 0,38 | 0,35 | 0,36 | 0,40 | 0,37 | 0,41 | 0,37 | 0,39 | 0,38 |
| nh_vrun | 0,30 | 0,26 | 0,28 | 0,31 | 0,28 | 0,27 | 0,28 | 0,29 | 0,28 |
| nat_r32_bus_c | 0,33 | 0,47 | — | 0,40 | 0,37 | 0,40 | — | 0,24 | 0,28 |
| nf_014356 | 0,33 | 0,38 | 0,19 | — | 0,33 | 0,40 | 0,40 | — | 0,25 |
| nf_00BC88 | 0,15 | 0,07 | 0,75 | — | 0,23 | — | 0,45 | 0,18 | 0,23 |
| nf_0053B2 | 0,24 | 0,15 | 0,14 | 0,35 | 0,31 | 0,27 | 0,15 | 0,16 | 0,22 |
| nf_011A7A | 0,09 | 0,09 | 0,11 | — | — | 0,17 | 0,10 | 1,21 | 0,22 |
| nhw_vram_run_copy_x | 0,20 | 0,23 | 0,23 | 0,19 | 0,22 | 0,23 | 0,23 | 0,19 | 0,21 |
| nf_00C1EC | 0,19 | 0,19 | 0,31 | 0,15 | 0,27 | 0,10 | 0,24 | 0,22 | 0,21 |
| nf_011584 | 0,21 | — | — | 0,60 | 0,36 | — | — | — | 0,15 |
| nf_0114E6 | 0,22 | — | — | 0,55 | 0,34 | — | — | — | 0,14 |

Pasos guardados (12 ms o más de CPU con el muestreador puesto), de 298: 181, 118, 280, 156, 273, 50, 158 y 251.

### P6: la orden EA adelantada en chain_best f22700

No es una etiqueta: es un suceso adelantado, causado por la ralentización.

- Durante los pasos 673-736, MAME tarda dos o tres interrupciones por paso. Se pierden naves y la lógica corre en
  0x5A.., con la CPU sin llegar a la espera.
- En el paso 710, el BIOS ve que se pulsa A (0x10FD96/97 = 0x10, cambio) en la IRQ 24412, igual en P1 y en MAME.
- En MAME, la siguiente IRQ (24413) llega antes de que la lógica del paso 710 lea la tecla y borra el bit de cambio.
  La pulsación se pierde. La lógica la toma después, en el paso 736, por la repetición del BIOS
  (0x10FD98, cada 9 interrupciones).
- En P1 no hay segunda interrupción dentro del paso. La lógica lee el cambio en el paso 710 y manda EA allí.
- Desde ahí todo va 26 pasos antes en P1: la letra del nombre (0x10126D, 'A' en P1 y espacio en MAME en el paso 870),
  las EA siguientes y el GAME OVER.

Lo mismo puede pasar con cualquier pulsación que caiga en una ralentización. Solo se evitaría si P1 hiciera las
interrupciones de VBlank del arcade mientras la lógica no ha terminado su paso, es decir, si reprodujera las
ralentizaciones (la columna "Ritmo" de P5).

**Desvío conocido del método (decisión del proyecto).** El método es un paso de lógica por VBlank, y no se reproducen
las ralentizaciones del arcade ni sus interrupciones dentro del paso. Consecuencia: el port atiende pulsaciones que el
arcade perdía durante una ralentización. Aquí, P1 toma en el paso 710 la pulsación que MAME pierde y solo toma en el
paso 736. La lógica no se toca.

### P6: las diferencias sin explicar de P5, tramo a tramo (`tools/p1_segs.py`)

`tools/p1_segs.py CAPTURA DIR --addr ...` es la prueba de "Exactitud por tramos". Primero hace la ejecución exacta
con `NATHOST_P1SEGS`. Luego corre `p1host` desde el estado de MAME de cada tramo y compara cada paso; cada estado se
borra al compararlo.

Cada diferencia se clasifica así:

- **cruce**: el paso que se compara con MAME en el comienzo del tramo siguiente o después, es decir, al otro lado de
  una ralentización;
- **dentro**: cualquier otro.

| Fase | Tramos | Pasos comparados | Con diferencias |
|---|---|---|---|
| 2 | 294 | 2805 | 103 |
| 3 | 404 | 2111 | 141 |
| 7 | 686 | 1454 | 58 |
| final | 886 | 6432 | 38 |

Las direcciones de P5 solo difieren en cruces, nunca dentro de un tramo:

- 0x103411… y 0x105575… (fases 2 y 3, una vez cada una). Van con 0x101005 (el contador de VBlank del juego,
  3 cuadros más en MAME) y la cola de copias;
- 0x101530/0x10153F (fase 3, 3 cruces) con 0x101000/1 y 0x1013AD;
- 0x10158F/90 (fase 7, 1 cruce);
- 0x101531 y 0x101511-13 en el final (13 cruces);
- 0x101000/1 y 0x1013AB/AD (fases 3 y 7).

Dentro de los tramos solo difieren:

- los contadores por interrupción (0x101004/5; 0x10FD99, FD9F, FE8A, FE8B, FEE4, FEED y FEF3 del BIOS);
- el estado de los mandos del BIOS (0x10FD95-98, 0x10FEE9-EC);
- la cola de copias 0x101738-0x1017B7.

Son arrastre de la ralentización. Desde el estado de MAME, P1 no tiene ningún error de lógica en ningún tramo de
estas cuatro fases. Lo que falta, como en la orden EA, es el ritmo. Las diferencias de P5 quedan cerradas como
arrastre. Las fases 4, 5, 6, 8 y 9 no se recorrieron tramo a tramo.

### P6: vídeo, primer lote (construcción de sprites, fases 6 y 4)

Puerta: los hashes de registros de dibujo por paso (`P1_HASH=1`, líneas `KOF PH`), iguales a los de la base en los
300 pasos de las dos fases. Base: 7392155 (main 09e0496 fusionada).

**Dónde va el tiempo.** Lo medí con tres métodos:

- `P1_ZPROF_CB=1 P1_ZPROF_SH=3`: muestreo dentro del callback, en cubetas de 8 bytes (`P1_ZPROF_SH` es nuevo);
- temporizadores provisionales;
- el ares con ciclos por instrucción (`/home/user/int-tools/ares-cprof`, volcados 11-16 de s6a).

Resultados en la fase 6:

- `lspc_build_path` cuesta 1,96 ms por cuadro: instrucciones 58,6 %, aciertos de dcache 15,1 %, rellenos 14,7 %,
  write-back 8,0 % e icache 3,7 %.
- La construcción de sprites (`KOF VP`) es de 2,19 ms. De eso, el bucle de tiles de `direct_sprites` (registros
  de tamaño completo) se lleva 1,31 ms, con 800 tiles y 178 trozos por cuadro, y el resto del recorrido de los 192
  sprites activos 0,6 ms.
- Los rellenos de dcache salen de leer SCB1 (0,15 ms por cuadro) y de comparar SCB3 con la copia (0,07 ms).
- `spr_cache_pin`: unas 117 llamadas por cuadro, unos 0,2 ms.

**Probado y revertido.** Ninguno cambia los hashes, pero ninguno ahorra:

| Cambio | vídeo s6a | vídeo s4 | CPU s6a | CPU s4 |
|---|---|---|---|---|
| base | 4,02 | 4,09 | 10,44 | 10,24 |
| bucle de tiles en función propia (punteros en registros) | 4,02 | 4,09 | (±0,5: posición del código) | |
| registros por la caché, con write-back antes del RSP | 5,00 | 5,21 | 10,19 | 10,42 |
| lo mismo, con las líneas creadas sucias (cache 0x0D) | 4,77 | 4,98 | 12,49 | 13,06 |

El búfer de registros no cacheado es lo mejor: con caché, sus ~19 KB por cuadro echan de la dcache de 8 KB los
datos del vídeo y de la CPU.

**Cuidado con ares para la memoria.** ares 1.46 no cobra los accesos no cacheados a RDRAM: solo la instrucción
(`n64/memory/bus.hpp`). En cambio, cobra 40 ciclos por relleno o write-back de dcache y 48 por relleno de icache.
Un cambio que pase escrituras no cacheadas a la caché sale peor en ares, y en la consola puede ser al revés. Esos
cambios hay que medirlos en la consola.

### P6: accesos no cacheados a RDRAM por cuadro (fase 6)

Medido con la traza de cargas y almacenamientos del ares de perfiles (`ARES_CPROF_DTRACE`, ms 13000-14000 del
cartucho P1 de s6a, 59 cuadros, 8,83 millones de accesos). Las direcciones de los búferes se imprimieron en una
build provisional. No convierto esto en ms: ares no cobra estos accesos, y su coste hay que medirlo en la consola.

| Origen | Tipo | Por cuadro |
|---|---|---|
| registros de dibujo (`rec_buf`, rdp_lspc.c) | escrituras | 3118 |
| registros del SP (0x0404…) | lecturas | 940 |
| registros del PI | lecturas | 158 |
| RDRAM 0x4f6000-0x4f7fff (cola del RSP, rspq) | escrituras | 142 |
| ISViewer 0x13F… (solo el registro del cartucho P1) | escrituras | 26 |
| registros del MI | lecturas | 14 |
| datos del microcódigo rdpq (0x801efe60, libdragon) | lecturas | 3 |
| tabla de offsets de sprites.blk (`blk_pack.c`) | lecturas | ~1 |
| TLUT | — | 0 (cacheado, con write-back) |

- Las lecturas del SP salen de las esperas: `rspq_syncpoint_wait` da vueltas en `RSP_WAIT_LOOP`, y cada vuelta lee
  SP_STATUS (`__rsp_check_assert`). Coinciden con los 0,26 ms por cuadro de espera del TLUT. La CPU ya está
  parada, así que no alargan el cuadro, y desaparecen con la espera (TLUT doble).
- Las lecturas del PI son las esperas de las DMA del cartucho (bloques de sprites, ventanas de código, sonido).
- La única lectura evitable de código nuestro era la tabla de offsets de los bloques: dos lecturas por bloque
  decodificado. Ahora está en memoria cacheada: se lee por DMA a través de su vista no cacheada después de sacar
  sus líneas de la dcache (`blk_pack.c` y `spr_cache.c`).

### P6: panel de velocidad en la ROM normal (L+R)

En la ROM jugable (no es una ROM de diagnóstico) está apagado por defecto. **L+R** en el mando 1 lo enciende y lo
apaga; es el modo DEBUG de siempre (`src/kof_debug.c`), y ni L, ni R, ni C-arriba llegan al Neo Geo. El menú de
opciones del arranque no usa L ni R. Ojo: L+R mantenidos durante los primeros 60 cuadros, en el arranque del BIOS,
siguen armando el banco antiguo (`perf_frame`).

En Pulstar el panel solo muestra las cifras de velocidad: las líneas y cajas de KOF98 no salen, y el panel no espera
al RSP para medirlo. Se rehace cada 30 cuadros:

```
PULSTAR <commit> FASE <0x101ADC>
MS      MEDIA  PEOR PEOR*
CPU      ...    código nativo del 68000 (con el Z80): el intervalo menos video_frame
VIDEO    ...    lado CPU de la imagen, sin la espera al VI
SONIDO   ...    p3_sound_update al final del paso (play_vblank) y la mezcla hecha en la espera al VI; la espera, fuera
TRABAJO  ...    CPU + VIDEO + SONIDO del cuadro, emparejados como tools/p1_work.py
>16.9MS <TRABAJO por encima, últimos cuadros>/<cuántos>  *<desde que se encendió>/<cuántos>
PERDIDOS* <cuadros de retraso frente a 59,185606 Hz>  PEOR* F<cuadro del peor TRABAJO>
```

- MEDIA y PEOR son de los últimos 30 cuadros. PEOR* es desde que se encendió el panel.
- Ninguna fila lleva la espera al VI. VIDEO sí lleva la espera al RDP de la imagen anterior antes de volver a
  escribir el TLUT (hasta que haya TLUT doble). SONIDO lleva la espera de la mezcla al RSP (`rspq_highpri_sync`).
- Al encender el panel sale "MIDIENDO..." y no se cuenta nada hasta 8 cuadros después. Así el primer cuadro con
  panel no entra en PEOR* ni en PERDIDOS*. Cada vez que se enciende, todo empieza de cero.
- El commit lo pone make (`KOF_PANEL_GIT`, con su propio sello, así que solo se recompila `kof_debug.o`). Lleva
  "-dirty" si hay cambios en src, tools o el Makefile.
- En ares, con el cartucho P1 de s6a, el panel da el mismo peor que la tabla de trabajo: TRABAJO 19,77 en el cuadro
  61, frente a 19,65 en el paso 61. En el cartucho de medida SONIDO sale 0: no lleva sonido. En la jugable
  el sonido no pasa por `audio_feed`, sino por `play_vblank` (`src/native/p1_n64.c`), que está dentro del intervalo del
  68000 junto con la espera al VI: `p1_play_snd` y `p1_play_wait` los sacan de CPU (`frame_cb`), y el primero es SONIDO.

**Coste.** Apagado, el panel cuesta una comprobación de bandera en `stat_add` (unas 7 por cuadro) y una llamada que
vuelve enseguida. En ares, s6a da 13,90 ms de trabajo medio (CPU 9,90, vídeo 4,00); la diferencia con la base, 14,46,
es de posición del código, que ya se vio que mueve la CPU ±0,5 ms. Encendido (`KOF_DEBUG_ON=1`) da 14,17 ms: +0,27
(CPU +0,17, vídeo +0,10), y 12 pasos por encima de 16,896 ms en vez de 7. Encendido, además, las imágenes fijas se
dibujan de nuevo para poder pintar el panel encima. En la consola cuesta algo más que en ares: el fondo negro y el texto
son unos 20 000 píxeles escritos en el framebuffer no cacheado en cada cuadro mostrado, y ares no los cobra.
Foto de ares: `/tmp/claude-0/-home-user-metal-slug-X64/804c143c-3a6f-5233-84b0-807dc4f0a010/scratchpad/p6/vid/panel_s6a.png`.

## P7: la CPU de las fases pesadas

Cartucho de medida, 298 pasos por fase (w5, 136), sin sonido, ms de trabajo por paso (CPU + vídeo). Antes: 09e0496.

| Fase | Media antes | Media | p95 antes | p95 | Peor antes | Peor (paso) | >16,896 antes | >16,896 |
|---|---|---|---|---|---|---|---|---|
| 1 (w5) | 12,98 | 11,62 | 14,49 | 12,75 | 15,91 | 14,61 | 0 | 0 |
| 2 | 13,24 | 11,38 | 15,31 | 12,65 | 18,14 | 15,21 (61) | 3 | 0 |
| 3 | 12,12 | 11,05 | 13,88 | 12,53 | 15,52 | 14,23 (61) | 0 | 0 |
| 4 | 14,32 | 11,67 | 16,30 | 12,90 | 23,24 | 21,75 (22) | 6 | 1 |
| 5 | 12,73 | 11,42 | 15,15 | 13,07 | 18,13 | 16,37 (284) | 3 | 0 |
| 6 | 14,46 | 12,32 | 17,05 | 14,19 | 19,69 | 16,65 (61) | 21 | 0 |
| 7 | 11,01 | 10,09 | 12,61 | 11,24 | 16,59 | 15,53 (82) | 0 | 0 |
| 8 | 12,42 | 11,46 | 13,98 | 12,68 | 16,72 | 15,34 (3) | 0 | 0 |
| 9 | 12,80 | 11,29 | 13,98 | 12,40 | 18,27 | 16,30 (104) | 1 | 0 |
| final | 9,02 | 8,25 | 9,54 | 8,70 | 15,48 | 14,80 (3) | 0 | 0 |

La mayor parte del tiempo eran fallos de la caché de instrucciones (16 KB, un solo camino), no instrucciones:

- **Dibujo del objeto en línea** (`nhp_draw`, 0xC2DC-0xC40E dentro del bucle de 0xC174): fase 6, 14,65 a 13,75 (las dos con
  los mismos cronómetros).
- **Lecturas de la P-ROM en una sola búsqueda de página** (`nat_romp`): fase 6, 13,08; fase 4, 14,12.
- **Ventanas de las superposiciones a un múltiplo de 16 KB** (`src/native/p1_ovl.c`). En la fase 4 los manejadores que van en
  superposiciones hacían 1800 rellenos por paso, casi uno por línea ejecutada: coincidían con el código residente. Fase 4,
  13,04; fase 6, 12,84. Así, además, no dependen de la longitud del resto en cada versión del cartucho.
- **Disposición de `.text` propia** (`tools/p1_layout.sh`, `build/native/pulstar_p1_layout.ld`, fuera de git como la
  otra). La anterior salía de trazas del producto con ciclos y de la fase 1. Esta sale de trazas de este cartucho en las doce
  ventanas (`tools/p1_itrace.py`), con las ventanas de las superposiciones fijas (`icache_layout.py place --fixed-from`).
  El Makefile comprueba su md5 (`P1_LAY_MD5`).

Ninguna de las dos últimas cambia lo que el código hace. `P1_HASH=1` compara la VRAM, la paleta y la RAM de trabajo de la N64
con las del host paso a paso.

Los tramos contra MAME (`tools/p1_segs.py`) de las fases 2, 4, 6 (`chain_game_s6b`) y 7 dan el mismo informe que 09e0496.

ROM con sonido de 6e0411d en ares, desde una FlashRAM en blanco: partida hasta GAME OVER sin tocar los mandos, panel encendido, apagado
y encendido otra vez en partida, SONIDO distinto de 0 (0,09-0,31 ms de media en esos momentos), guardado y segundo encendido, que lee
la FlashRAM. SONIDO es la actualización de cada paso; si al paso le sobra tiempo, el resto de la mezcla se hace en la espera al VI y ahí no se contaba (ya sí, P8).

**Tirones de los cambios de escena.** Los pasos de carga largos, contra lo que tarda MAME en el mismo punto (tiempo entre dos esperas
del juego al VBlank, `NATHOST_IRQTAB`):

| Paso | N64 (ares) | MAME |
|---|---|---|
| arranque de la rutina USER (pasos 589 y 590) | 47 + 93 ms | 186 ms |
| moneda en el attract, otra vez la USER (paso 1505) | 73 ms | 186 ms |
| cambio de escena del attract (paso 1749, contador 1160) | 48 ms | 68 ms |

Son paradas del original. La vuelta al attract tras GAME OVER y el paso de START están emparejados en P8.

### P6: TLUT doble

Antes, cada imagen esperaba al RDP y al pase de color de la anterior (`prev.sp`) antes de escribir el único TLUT
(`ftlut`): 0,2-0,7 ms por cuadro de CPU parada (`tl_wait`). Ahora:

- **Dos TLUT** (`ftlut[2]`, por la paridad `par` de la superficie de lápices). La imagen N escribe `ftlut[par]`, el
  que leyó la imagen N-2. Antes de escribirlo espera la valla de dibujo de N-2 (`inflight_wait_old`, la misma que
  protege su superficie de lápices; casi siempre ya está cumplida). Mientras tanto, el RDP de N-1 puede seguir
  leyendo `ftlut[par ^ 1]`.
- **Tablas de color**: ya había dos juegos (`colour.c`, `colour_table_sets = 2`). `colour_prepare` escribe el juego
  que leyó el pase de color de N-2, nunca el de N-1: la pasada completa cambia de juego, y la reutilización copia al
  otro juego antes de añadir colores. El pase de color de N-2 ya terminó: el `video_frame` de N-1 esperó su `prev.sp`
  antes de mostrar N-2, en t_w. Las palabras de paleta (`words`) también son dobles.
- **Orden de la CPU**: primero `colour_prepare`, que ahora se solapa con lo que le queda al RDP de N-1; luego la
  espera a N-1 (`prev.sp`), y después `audio_feed`. El sonido sigue encontrando el RSP libre para el mezclador
  (`rspq_highpri_sync`, ver el comentario de `audio_feed`), así que la espera no pasa a la fila SONIDO. Solo cambia el
  momento de la mezcla, no las muestras. Las bandas (`band_build`) usan su propio TLUT fijo (`btlut`) y no cambian.
- **Carreras posibles y por qué no pasan.**
  - (a) La CPU escribe un TLUT que el RDP aún lee: es el de N-2, cuya valla ya se esperó.
  - (b) La CPU escribe tablas que el RSP aún lee: son las de N-2, cuyo pase de color se esperó en el cuadro anterior.
  - (c) El RDP de N lee un TLUT a medio escribir: el write-back (`data_cache_hit_writeback(tl…)`) va antes de mandar
    los registros, como antes.

  ares no reproduce bien los tiempos del RDP, así que una carrera podría no verse en ares. Por eso el razonamiento va
  por escrito.

**Comprobación en ares**, encima de 5af4e87 (cartucho P1):
- Con `KOF_PIC_CRC_ALL=1`, el CRC de cada imagen mostrada: las 300 de s6a y las 300 de s4 son iguales a las de la base (5af4e87).
- Con `P1_HASH=1`: llega a KOF P1 END con los mismos hashes, rsp_wakes=0. Es el cartucho que antes se colgaba en el logo, por
  el aviso perdido del RSP (ver más abajo), no por el TLUT.

| | `tl_wait` (µs por cuadro) | vídeo medio | trabajo medio | > 16,896 ms |
|---|---|---|---|---|
| s6a, base (30072f0) | 263 | 4,00 | 13,90 | 7 |
| s6a, TLUT doble | 97 | 3,80 | 12,69 | 1 |
| s4, TLUT doble | 77 | 3,94 | 12,94 | 2 |

Ojo: entre la base y esta medida también entró la disposición de .text del cartucho de main (6e0411d), que mueve la CPU. La
mejora propia del TLUT es la del vídeo y la de `tl_wait`.

El attract está pendiente: `p1host` falla en sus tramos (una lectura de un manejador en C12A28 que la ejecución exacta
no hizo, en las interrupciones 4000 y 7600 de `chain_attract`), así que no hay cartucho P1 del attract.

### El cuelgue del logo: un aviso perdido del RSP

**Síntoma.** El cartucho P1 de a12c344 con `P1_HASH=1` se para siempre igual, en 6 de 6 ejecuciones, después del cuadro 330 del logo
3D de arranque, antes del primer paso del juego:

    KOF ERROR: RSP: SP 7003 DP e8 RSPPC 018 display.c:334 display_get wait loop timed out (200 ms)

La cadena de llamadas, con el .elf de esa build (que se reproduce byte a byte), es display_get ← kof_neogeo_logo
(neogeo_logo.c:211) ← main. El TLUT doble todavía no se ha ejecutado en ese punto.

**Estado.**
- SP_STATUS 0x7003: halt, broke, SIG5 y SIG6 (BUFDONE) y SIG7 (SIG_MORE).
- El PC del RSP es 0x018.

El ucode de rspq, desensamblado del propio .elf, empieza con la comprobación de inactividad: `mfc0 SP_STATUS; andi SIG_MORE; bnez;
lui; break` en IMEM 0x000–0x014. El PC 0x018 está justo después de ese break.

Cada escritura que pone SIG_MORE también quita el halt: `rspq_flush_internal` escribe 0x01000005 dos veces, con unos 10 ciclos
entre ambas. Así que este estado solo se da si el RSP leyó SP_STATUS antes de las dos escrituras y ejecutó el break después. El RSP
queda dormido con órdenes sin ejecutar hasta el siguiente flush.

Es la carrera que el propio libdragon describe en `rspq_flush_internal`. Su segunda escritura está para cerrarla, y libdragon dice
que en ares eso depende de que ares se resincronice en un salto.

**Por qué no se recupera.**
- Las esperas de libdragon (`rspq_syncpoint_wait`, `rspq_wait`, la del búfer de rspq) hacen un flush antes de esperar. Un aviso
  perdido antes se despierta ahí; uno perdido en ese mismo flush, no.
- `display_get` no hace flush. En el logo, el búfer que espera solo se libera cuando el RSP o el RDP ejecutan el SYNC_FULL de
  `rdpq_detach_show`, que llama a `display_show`. Durante los 200 ms nada más hace flush (el `audio_service` del logo va fuera del
  bucle).

En partida, un flush perdido a propósito en el pase de color se recupera en la siguiente espera, con hashes iguales.

**Depende de los tiempos, no del código del TLUT.** Cualquier cambio en la imagen hace que el fallo no salga:
- con el TLUT doble pero ftlut[0];
- con el volcado de estado;
- con una build cuyas direcciones, comprobadas con nm y objdump, son las mismas de la build que falla y solo cambia una función que
  nunca se ejecuta antes del fallo (la ROM comprimida cambia, y con ella el arranque);
- conectando el depurador GDB de ares.

Por eso el caso real no se puede volver a ejecutar con el arreglo puesto. La prueba provocada da la misma firma.

**Arreglo.** `kof_rsp_watch_init` (src/logo_credit.c) instala un manejador de VI que, si el RSP está en el estado que solo deja un
aviso perdido, hace la misma escritura que el flush. Ese estado es: halt y broke justo después del break de inactividad (PC 0x018 e
IMEM[5] = break), SIG_MORE puesto y ninguna DMA. No toca nada más.
- Lo llama el primer cuadro del logo, y kof_main después del logo por si se salta.
- Cubre `display_get` y también las esperas de libdragon cuyo propio flush pierda el aviso.
- `kof_rsp_kicks` cuenta los avisos despertados. El cartucho P1 lo escribe en `KOF P1 END ... rsp_wakes=`.
- En la ROM jugable no se registra, porque el manejador no escribe en el log.

**Prueba** (`make ... KOF_RSP_LOST_TEST=N`, en el cuadro N del logo): `rspq_wait`, una orden escrita sin flush, SIG_MORE sin quitar
el halt, y una espera que no hace flush.
- Con `KOF_NO_KICK=1`: `KOF ERROR: RSP: SP 7003 DP 80 RSPPC 018 neogeo_logo.c:218 ... wait loop timed out (200 ms)`. Es la misma
  firma del caso real.
- Con el arreglo: `KOF RSP LOST TEST frame 100: run after 6630 us, 1 wakes`. El logo y el cartucho siguen hasta el final, con los
  mismos hashes.

**Otras esperas revisadas.**
- Menú de opciones (kof_options.c): dibuja con la CPU y llama a `display_show` él mismo, después del `rspq_wait` del final del logo.
  Sus búferes solo dependen del VI.
- Pantallas de fin de partida y del banco (kof_main.c): van después de `rspq_wait`.
- Pantalla de parada (kof_crash.c): para el RSP y dibuja en su propia superficie.
- Guardado (kof_save.c): no espera al RSP.
- Las tres esperas de `display_get` en partida (late_poll, band_need_out, el pase de color por CPU) van después de un
  `rspq_syncpoint_wait`, que hace flush, y ahora también las cubre el manejador.

**En la consola.** El código afectado está en todas las ROM anteriores (09e0496, ed19e35, 6e0411d). Para que se cuelguen, el RSP
tendría que perder también la segunda escritura de libdragon, que está pensada para cerrar la carrera en el hardware real. No hay
prueba de que pase en la consola. Si pasara, se quedaría parada en el logo de arranque.

## P8: código interpretado, sonido en todas las fases y tirones

**Código que ninguna captura recorre.** Lo que no está en las trazas lo ejecutaba el intérprete. En la partida de fase 1 sin tocar los
mandos (START en el VBlank 2410), los pasos 4406-4448 gastaban de 12 a 19 ms de CPU por dos tipos de objeto así (0xDDB8, 0x103B4).
`tools/static_jumps.py` lee las tablas de saltos de la P-ROM: 295 tablas, 422 destinos y 1673 instrucciones que faltaban; ahora se
traducen. En esa partida ya no hay ninguna entrada al intérprete después del arranque. No cubre los saltos cuyo destino no sale de una
tabla: siguen dependiendo de las trazas (nueve, todos de la BIOS).

`KOF LIVE` da el contador, `interp_runs`: si sube durante la partida, falta código.

**Ventanas de las superposiciones.** Los grupos nuevos se colocan sin mover los que había (`ovl_place.py --keep`). Colocados todos de
nuevo, la fase 8 subía 1,2 ms por paso.

El panel cuenta en SONIDO también la mezcla hecha en la espera al VI (`p3_sound_busy`).

**Medida con sonido** (cartucho de medida, 298 pasos, ms de trabajo por paso; `P1_SND` con la música que sonaba en la captura,
`tools/p1_music.py`):

| Fase | Música | Media | p95 | Peor (paso) | >16,896 |
|---|---|---|---|---|---|
| 1 (w5, 136 pasos) | 8C | 12,58 | 14,48 | 15,90 | 0 |
| 2 | 8C | 12,28 | 14,19 | 16,50 (61) | 0 |
| 3 | 81 | 12,77 | 14,68 | 16,43 (241) | 0 |
| 4 | 8C | 12,50 | 13,97 | 22,77 (22) | 2 |
| 5 | 8C | 12,18 | 14,16 | 18,40 (3) | 2 |
| 6 | 8C | 13,18 | 15,52 | 18,29 (61) | 4 |
| 7 | 82 | 10,71 | 12,49 | 16,56 (82) | 0 |
| 8 | 87 | 12,16 | 14,17 | 17,47 (3) | 1 |
| 9 | 8E | 12,19 | 13,32 | 17,39 (104) | 1 |
| final | 8F | 8,53 | 8,96 | 13,91 (3) | 0 |

Partida entera de fase 1 sin tocar los mandos (10598 pasos): de 66 pasos por encima de 16,896 (6e0411d, sin sonido) a 28 (con sonido),
todos en cambios de escena o de pantalla.

**Paso 22 de la fase 4**: siete superposiciones (3,8 ms) y tres páginas de P-ROM (1,7 ms), todas en su primer uso. El cartucho de medida
empieza con las cachés vacías; en una partida pueden estar ya cargadas.

**Tirones contra MAME.** N64: intervalo entre pasos de la partida con sonido en ares (`KOF FT`, paso = cuadro + 699). MAME: tiempo entre
dos esperas del juego al VBlank.

| Paso | Qué hace | N64 | MAME |
|---|---|---|---|
| 2411 | START: 0x16C2, 0x4F40 y órdenes de sonido con las esperas de 0x2EF3A | 49 ms | 68 ms (chain_coin1, irq 1781-1785) |
| 9489 | fin de la partida: la BIOS vuelve a llamar a USER | 74 ms (el anterior, 9488, 43 ms) | 186 ms (la misma llamada, chain_coin1, irq 1087-1093) |
| 1748, 10648 | cambio de escena (0x4F40, 0x16C2) | 31 y 27 ms | 68 ms (chain_play_s1, contador 1159-1160) |
| 1749, 10649 | la imagen de ese cambio: 146 y 54 bloques de sprites nuevos | 42 y 22 ms | un paso normal |
| 4520, 6008, 7738 | los otros cambios de escena | 33, 27 y 30 ms | de 51 a 68 ms (las mismas rutinas, no el mismo cambio) |

Lo que tarda el 1749 es descomprimir los bloques. Sumado al 1748 son 73 ms, y en MAME el 1748 (68 ms) y el cuadro normal que le sigue son unos 85:
la escena nueva sale antes que en el arcade (lo mismo en 10648-10649: 49 ms). Por eso esos bloques no se cargan antes.

Las esperas DBF Dn,sí mismo (16 en el programa) se resuelven en un paso.

**Tramos contra MAME** de las fases 8, 9 y final (`chain_game_s8`, `chain_game_s9`, `chain_ending`): 1422, 332 y 6432 pasos comparados,
ninguna diferencia dentro de un tramo y el mismo informe que 09e0496. Las que hay (65, 19 y 38 pasos) están en el cruce de una ralentización.

## P9: ventanas de superposición exactas y precarga por fase

**Fase 3, +1,1 ms de CPU en 6c7e590.** No era la I-cache: los fallos son los mismos con las dos disposiciones (601 y 604 mil en la ventana).
Eran dos cargas de superposición por paso (1,13 ms) en 264 de los 300 pasos: los grupos 0xDDAC y 0x1CAC2 compartían la ventana 6. El reparto se
hacía con las órdenes de una compilación anterior, traducidas a los grupos nuevos. Ahora `tools/p1_ovlseq.sh` las saca de este mismo código en el
anfitrión: 18001 cargas en las series de reparto pasan a 3312.

**Precarga.** En el tiempo que le sobra a un paso antes del VI (`src/native/p1_ovl.c`, `p1_pre_idle`) entran las superposiciones y páginas de P-ROM
que usa la fase en curso (0x101ADC). La lista sale de esas mismas ejecuciones (`tools/p1_preload.py`). Se hace una carga por llamada, y solo si la
más lenta vista hasta entonces acabaría antes del VI; ninguna expulsa algo que la fase use. RAM, VRAM, paleta y mandatos del RDP
(`P1_HASH=1`) iguales con la lista y sin ella, 301 pasos de las fases 2, 4 y 9. Fase 4 entera (13256 pasos, con sonido): de 13 a 12 pasos por
encima de 16,896 ms; el 77 y el 555 dejan de pasarse, el peor (5185) baja de 20,86 a 19,93 ms. Ese sigue: cinco grupos seguidos que comparten ventanas.

**El pico cada 60 pasos** (61, 121... de cada ventana, 17,4 ms en la fase 6) era la línea `KOF LIVE` del registro, no el juego. Ahora solo se
prepara si hay un registro conectado; sin él el peor de la fase 6 es el paso 3, con las cachés recién vacías de la ventana.

**La disposición de `.text` se rehízo y se descartó**: con las trazas del código de hoy (02b8ffe9) salía peor que la 6236496c reajustada
(fase 9, 13,17 ms de media y 12,17; fase 2, 12,57 y 12,29). `KOF_SLOW_US` suma 0,7-1 ms por paso: sus tiempos no se comparan con los de un cartucho sin él.

Ventanas de 298 pasos en ares, con la música de la fase (media / p95 / peor, ms; pasos por encima de 16,896):

| ventana | 6c7e590 | P9 | P9, barra de energía encendida |
|---|---|---|---|
| fase 1 (w5, 136 pasos) | 12,58 / 14,48 / 15,90; 0 | 12,47 / 13,91 / 15,70; 0 | 12,57 / 13,95 / 15,81; 0 |
| fase 2 | 12,28 / 14,19 / 16,50; 0 | 12,29 / 13,86 / 15,90; 0 | 12,35 / 14,09 / 16,02; 0 |
| fase 3 | 12,77 / 14,68 / 16,43; 0 | 11,52 / 13,11 / 14,77; 0 | |
| fase 4 | 12,50 / 13,97 / 22,77; 2 | 12,50 / 13,98 / 18,31; 1 | 12,57 / 14,04 / 17,98; 1 |
| fase 5 | 12,18 / 14,16 / 18,40; 2 | 12,19 / 14,16 / 16,35; 0 | |
| fase 6 | 13,18 / 15,52 / 18,29; 4 | 13,07 / 15,19 / 17,38; 2 | 13,10 / 15,25 / 17,73; 2 |
| fase 7 | 10,71 / 12,49 / 16,56; 0 | 10,57 / 11,76 / 13,90; 0 | |
| fase 8 | 12,16 / 14,17 / 17,47; 1 | 12,00 / 13,29 / 17,48; 1 | 11,99 / 13,35 / 17,60; 1 |
| fase 9 | 12,19 / 13,32 / 17,39; 1 | 12,17 / 13,31 / 15,03; 0 | 12,25 / 13,32 / 15,48; 0 |
| final | 8,53 / 8,96 / 13,91; 0 | 8,55 / 8,88 / 15,91; 0 | |

La tabla es de antes de quitar la línea `KOF LIVE`. Partida de la fase 1 desde el encendido (10598 pasos): 28 pasos por encima de 16,896 ms en 6c7e590, 19 en P9;
los más largos son cambios de pantalla (8790, 1712, 1049).
