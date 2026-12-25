# Audio de Pulstar: driver Z80 (089-m1), inventario de órdenes y plan (carril B, F3)

Todo sale de `089-m1.m1` (128 KB) y de MAME 0.264 (BIOS euro, DSW 0xbf, home
limpio, `tools/mame/run_probe.sh`). Desensamblado con el depurador de MAME
(`dasm` del `:audiocpu` en el fotograma 1200, tras el cambio de slot; la
región 0000-7FFF es la del `m1`). Las secciones 1-9 de más abajo son de KOF98
(242-m1) y no valen para Pulstar: el driver es otro.

## P1. El driver: «Ver 2.0 by Mr.Pac h Ber.02/02/14» (texto en 0x003E, con ese espacio)

**NMI (`0066`).** `in a,($00)`:
- `01` → `0B9B`: `out ($0C),0`, `out ($00)`, y al `retn` sigue en `0BD1`
  (cambio de slot: silencia el YM, `out ($0C),0` dos veces, escribe
  `JP $FFFD` en la RAM, `FE96=1`, `out ($0C),1` en `0C5A` y salta a `FFFD`).
- `03` → `0BAA`: `out ($0C),0`, `out ($00)` y al `retn` sigue en `0D1F`
  (`FE98=1`, `out ($0C),0`, apaga el YM y salta a `0000`: reinicio).
- `10` → `0BB9`: al `retn` sigue en `0E5A` (suma de la ROM 0000-EFFF contra el
  byte de `0014`).
- `00` → nada.
- Cualquier otro: al anillo de 64 bytes `FE48` (escritura `FE47`, lectura
  `FE46`) y **respuesta `out ($0C),(FE99)|80`** (`0094`).

**Bucle principal (`0148`).** Saca un byte del anillo y lo despacha (`017D`).
Si `FE95≠0`, además escribe en cada vuelta `FE99 = R` (el registro de refresco
del Z80) y `out ($0C),R|80` (`0171`). Así que la respuesta al 68000 dependería del registro R, pero solo tras
la orden `15` (`0CC4`: `FE95=FF`), que no se ve en ninguna captura. Hasta
entonces, `FE99` vale 0 (la RAM se borra en `0000`) y **toda orden que no
sea `00`, `01`, `03` ni `10` responde 0x80**. Corrección: la BIOS **sí** lee
la respuesta en cada vuelta del attract. En `0xC11FB2` la lee justo antes
de mandar `01` (el cambio de slot del eyecatch), y luego la sondea en
`0xC11FEA` cada 70 ciclos. En `chain_attract` pasa en las IRQ 4961, 9798,
14623 y 19462, y MAME da 0x80 tras el `8A` del juego.

**Modelo de respuestas (`snd_proto.c`, `GAME_PULSTAR`).** Los ciclos del Z80
desde la NMI hasta cada `out ($0C)` salen de la ROM
(`tools/pulstar_proto_cycles.py`). Se cuentan los estados T del camino, con
11 para tomar la NMI y la escritura 7 ciclos dentro del `out`. El mismo
recuento da en 242-m1 los 230/218/178/227 medidos de kof98.
- eco 0x80 en `0099`: 251;
- `03`: `0BAC` 118 y `0D26` 213;
- `01`: `0B9D` 101, `0BD3` 176, `0BDA` 817 y `0C5A` 9938, los mismos que
  los de sm1.

El camino de `01` coincide instrucción a instrucción con una traza del Z80 en
MAME 0.264 (`tools/mame/probe_z80trace.lua`, fotogramas de pantalla
5371-5376: 979 instrucciones de `0066` a `0C5A`, sin IRQ en medio).

Resultado en `chain_attract`:
- la lectura de `C11FB2` y el `1` final del sondeo coinciden en las cuatro
  vueltas;
- la vuelta de la IRQ 14623 sale entera igual;
- en 4961, 9798 y 19462 el primer `0` llega un sondeo antes (70 ciclos) que
  en MAME.

Lo que falta es la latencia de la NMI: la NMI se toma al acabar la
instrucción del Z80 en curso cuando cae el latch. En la traza de MAME es
`ld a,($FE47)` (13 T) del bucle `0148`, así que la latencia está entre 0 y
39 ciclos del 68000. Según el sondeo de MAME, en 4961, 9798 y 19462 vale 10
o más, y en 14623 vale 9 o menos. Depende de la fase del bucle ocioso tras
la última IRQ del YM (timer A con el valor 1 y timer B con 0, registro 27 =
`1F`/`2F`), y la duración de esa IRQ depende del estado de la música. **No
se puede calcular sin el Z80.** Pendiente: la vía A, con el 089-m1
recompilado y los timers del YM en `sched_z80.next_timer`, que es terreno
del carril A. No se ha rellenado con ninguna constante.

**Z80 vivo en `check_native` (vía A, primer paso).** Con `GAME=pulstar`,
`tools/check_native.sh` monta `nathost` con `-DNATHOST_Z80`:
- `tools/recomp/hwz80.c`: el núcleo Z80 de MAME 0.264 sobre sm1 y 089-m1, y
  el YM2610 de `ym2610.c` con sus timers en
  `sched_z80.next_timer`/`fire_timer`;
- los V ROM para el ADPCM;
- `hwz80_m1_mask` = tamaño del m1 − 1 (en `neogeo.cpp`,
  `audio_cpu_banking_init`);
- en `nhw.c`, `latch_sync` y `audio_rom` pasan a los ganchos
  `NEO.sound_latch_sync` y `NEO.audio_rom` cuando están puestos. Son NULL por
  omisión, así que KOF y el N64 no cambian;
- `NATIVE_PROTO=1` vuelve a `snd_proto`.

Las capturas empaquetadas se comparan por bloques de `CHECK_CHUNK` IRQ (5000
por omisión), que se desempaquetan y se borran. Resultado: EQUAL BY FRAME en
- `chain_attract` (19 671 IRQ),
- `chain_boot`,
- `chain_warm`,
- `chain_play_s2`,
- `chain_opts_s1`,

con 0 instrucciones del Z80 sin modelar.

**Coste (medido en el anfitrión, `chain_attract`, 19 671 fotogramas):**
- `nathost` con el Z80 vivo tarda 11,72 s, y con `snd_proto` 8,87-9,00 s.
  El Z80 y el YM (con la síntesis de muestras de `ym2610.c`) cuestan unos
  2,8 s, es decir, **0,14 ms por fotograma en el anfitrión**;
- el Z80 corre 69 050 ciclos por fotograma (1 358 303 245 en total);
- traza de 600 fotogramas del attract (IRQ 5000-5600,
  `NATHOST_Z80_TRACE`): el 91 % de los ciclos (37 633 956 de 41 429 975) es
  el bucle ocioso `0148`-`0151` (50 T por vuelta). Quedan **6327 ciclos
  reales por fotograma**, frente a los 11 631 de 242-m1 en kof98.

**En el N64.** `snd_proto` no puede dar la fase de la NMI, que sale de la IRQ
del YM y de la música (arriba), así que el cartucho necesita el Z80. No hay
una derivación sin el Z80. Estimación a partir de medidas, no de supuestos:
- en ares, el 242-m1 recompilado de kof98 costó 234 ns por ciclo real con el
  salto del bucle ocioso (`Z80_IDLE_SKIP`, §7.7 c11);
- con los 6327 ciclos reales de 089-m1 da **unos 1,5 ms por fotograma** de
  Z80, si se salta también el bucle `0148`. Ese salto es válido mientras no
  haya NMI ni IRQ, igual que el de kof98;
- el YM en kof98 (ares, attract) costó 4,1 ms, con FM 0,5, ADPCM-A 1,5-2,6
  y ADPCM-B 0,8-1,0; aquí el FM solo suena en el eyecatch.

Medido en el cartucho de Pulstar: P4 (089-m1 recompilado con las trazas
de las partidas, el salto del bucle `0148` y la línea `KOF SOUND` en ares).

**Despacho (`0185`).** El tipo de cada orden está en `0x5175 + orden`:

| Tipo | Órdenes | Rutina | Qué es |
|---|---|---|---|
| 0 | `2A-2F`, `36-7E` | — | ignoradas |
| 1 | `00-1F` | `0B40` (tabla de saltos `0B4D`, 26 entradas) | sistema (abajo) |
| 2 | `20-29`, `30-35` | `01B6` → `0F14`, tabla `0x40EC` (índice orden − 0x20) | secuencias del secuenciador; no suenan si `FE30≠0`. **Las 16 tienen puntero 0**: la única secuencia de la tabla es la `5F` (0x41AC), la del eyecatch que pide `02` |
| 3 | `C0-FF` | `01F5` | ADPCM-A: mapa `0x52B5` (64 valores, todos < 0xC0) → registro de 11 bytes en `0x4507 + 11·n` (`0361`); ranuras `FBEC` (`0376`); no suenan si `FE31≠0`. Un valor ≥ 0xC0 iría a las secuencias de `03DB` (`0x47C7`): no hay ninguno |
| 4 | `80-BF` | `04C3` | ADPCM-B: mapa `0x5275` (64 valores, todos < 0xC0: ninguna secuencia de `0x4EE7`) → registro de 26 bytes en `0x4867 + 26·n`, ranura única `FCD0` con prioridad (byte 0) |
| 5 | `7F` (`[0x52F5]`) | `08AF`, tabla `0x416C` (índice orden − 0x60: 0x4445) | efecto con prioridad `FE19`; suena aunque los efectos estén apagados |

**Órdenes de sistema (`0B4D`).** Las que llevan parámetro lo leen con `01D4`
(espera el byte siguiente del anillo; si es 0, lo despacha como orden):

| Orden | Rutina | Efecto |
|---|---|---|
| `00` | `0BC2` | `ret` |
| `01` | `0BD1` | cambio de slot |
| `02` | `0BC3` | `FE95=0`, `FE23=0` y secuencia `5F` por `0F2C` (la que manda la BIOS en el 536) |
| `03` | `0D1F` | reinicio |
| `04` | `0D40` | para todo; `FE30=FE31=FF` (música y efectos apagados) |
| `05` | `0D7D` | para la música; `FE30=FF` |
| `06` | `0D92` | para los efectos; `FE31=FF` |
| `07` / `08` / `09` | `0DA3` / `0DAF` / `0DB9` | enciende música y efectos / la música / los efectos |
| `0A n` | `0DC2` | `(FAC0)=n`, `FE23=1`, `FE36=FE37=2` |
| `0B` / `0C` | `0DF2` / `0DFE` | `FC33=1` / `0` |
| `0D` | `0E28` | borra `FC07-FC30` |
| `0E n` | `0E4B` | `2924` con `n` |
| `0F` | `0E3C` | para el efecto `7F` (salvo `FE40=4`) |
| `10` | `0E5A` | suma de la ROM |
| `11` | `0DE1` | `FE23=0`, `(FABE) &= C7` |
| `12` / `13` | `0DF8` / `0E03` | `FC34=1` / `0` |
| `14 n` | `0CCF` | para el ADPCM-A `n` (mapa de bits `0x44E7`) |
| `15` / `16` | `0CC4` / `0CCA` | `FE95=FF` / `0`: respuestas con el registro R sí / no |
| `17` | `0CB7` | invierte `FE3E` |
| `18 n` | `0C5F` | ADPCM-A `n` (mapa `0x44E7`) por `01FF` |
| `19 n` | `0C9A` | ADPCM-B `n` (mapa `0x4847`) por `04CD` |
| `1A-1F` | — | fuera de la tabla: saltan a `0B9B` y siguientes (código de la NMI). El 68000 no las manda |

**Registros ADPCM-A (`0x4507`, 11 bytes, el formato del juego 7 de KOF98).**
Byte 0 prioridad; 1-2 inicio y 3-4 fin (unidades de 256 bytes); 5 repetición
(`FF`: bucle) y 6-9 inicio y fin del bucle; 10 nivel y pan (`CC`-`DF`). `C0`-`FE`
son 63 efectos de una vez en 0x000000-0x08F5FF (`D3` y `D2` se solapan un
bloque: 025A-025B); `FF` es un bucle en 0x7B4600-0x7D0FFF.

**Canales ADPCM-A (`0376`).** Tres ranuras de 9 bytes en `FBEC`, `FBF5` y
`FBFE`, para los canales 3, 4 y 5 del YM2610 (`C` = 0x0B-0x0D, el registro de
nivel y pan). Un efecto nuevo toma la primera ranura libre (bytes 0 y 7 a 0).
Si no hay, toma la primera cuya prioridad (byte 2; y byte 8 si el 7 está
activo) sea ≥ la suya (menor valor = más importante). Si no, se descarta
(acarreo). Al tomarla: byte 0 = FF, byte 1 = el índice del mapa (orden − 0xC0), byte 2 = la prioridad.

**Registros ADPCM-B (`0x4867`, 26 bytes).** Byte 0 prioridad; 1-2 inicio y
3-4 fin (unidades de 256 bytes de la V-ROM); 5 bucle (`FF`) y 6-9 su inicio y
fin; 10-11 delta-N; 12 volumen; 14 = 0x30. Hay 33 registros distintos; con sus bucles
cubren 6 tramos de V-ROM, 7 531 776 bytes, 0x085300-0x7B44FF. Los 18 primeros:

| Orden | V-ROM | Bucle | delta-N | Vol. | Duración a la tasa del delta-N (≈) |
|---|---|---|---|---|---|
| 80 | 10F000-17B8FF | sí | 5555 | E8 | 48,0 s |
| 81 | 446900-4B33FF | sí | 5555 | FF | 48,1 s |
| 82 | 20FF00-2616FF | sí | 5555 | F0 | 36,1 s |
| 83 | 320C00-388CFF | sí (desde 332000) | 5555 | C0 | 46,0 s |
| 84 | 261800-2C88FF | sí | 5555 | F0 | 45,6 s |
| 85 | 4B3400-52E6FF | sí | 5307 | FF | 56,0 s |
| 86 | 2C8A00-320AFF | sí | 5307 | D0 | 40,0 s |
| 87 | 388D00-4467FF | sí | 5307 | D0 | 86,2 s |
| 88 | 17B900-1F61FF | no | 5307 | F0 | 55,7 s |
| 89 | 52E700-5375FF | no | 5307 | F0 | 4,1 s |
| 8A | 537600-56F0FF | sí | 5307 | FF | 25,3 s |
| 8B | 1F6200-20FFFF | no | 5307 | FF | 11,8 s |
| 8C | 56F100-59C5FF | sí (59C600-6301FF) | 572E | FF | 19,6 s + bucle |
| 8D | 090000-09D9FF | sí (09DA00-0E98FF) | 5555 | FF | 6,0 s + bucle |
| 8E | 630300-6462FF | sí (646300-6BCEFF) | 5307 | FF | 10,0 s + bucle |
| 8F | 6BD000-76D2FF | no | 5307 | FF | 80,1 s |
| 90 | 76D300-7881FF | no | 5307 | F6 | 12,2 s |
| 91 | 788200-790EFF | sí (790F00-7B44FF) | 5307 | F6 | 4,0 s + bucle |

`92-9F`, `A4-AF`, `BA-BF` repiten el registro 218100-27F1FF; `A0-A3` y
`B0-B9` (1,5 s, volumen A0) se solapan con otros tramos. La música del juego es
**ADPCM-B**: muestras de la V-ROM, no FM.

## P2. Qué manda el 68000 y qué suena (MAME 0.264)

Órdenes con constante en el código (`move.b #n,d0; jsr $1218`, 66 distintas):
`03` (15), `07` (16), `88-90`, `C0-C6`, `C8-CF`, `D1-D3`, `D5`, `D6`, `D9-DC`,
`DE`, `E0-F3`, `F5`, `F6`, `F8-FF`. Ninguna de los tipos 2 y 5 (`20-35`,
`7F`). Algunas se calculan (`80` sale en la partida sin constante). La rutina
`0x1218` filtra la demo (0x101AB0 ≠ 0, 0x1234-0x127A): no manda nada si
DEMO SOUND es WITH OUT (0x10FD8C ≠ 0) o, en MVS, si el byte 0xD00046 de la RAM
de respaldo no es 0; si no, manda las órdenes `< C0` y `D8`-`DB`, `E1`, `E2`.

`tools/pulstar_sound_driver.py` saca de la ROM el catálogo
(`build/audio/pulstar_catalogue.json`): 32 de sistema, 16 secuencias (nulas),
64 ADPCM-A, 64 ADPCM-B, 1 de tipo 5 y 79 ignoradas.

Escrituras del latch (`tools/mame/probe_latch.lua`): attract de 12 000
fotogramas, 98; partida de dos jugadores de 7500, 157. Órdenes vistas: `01`
`02` `03` `07` `80` `88` `8A` `90` `C0` `C2` `C3` `C4` `C9` `CA` `CF` `D2`
`D8` `D9` `DA` `E0` `E2` `EB` `ED` `FB` `FC`.

Escrituras del Z80 en el YM2610 (`tools/mame/probe_ym.lua`, partida de dos,
7500 fotogramas): después del 1000 no hay ninguna nota FM (el registro 0x28
solo apaga los 4 canales en cada `03`/`07`). Las notas FM de 600-959 son la
secuencia `5F` de la orden `02` de la BIOS (el eyecatch, que el port ya trae
como `neogeo-jingle.wav64`). En la partida solo suenan **ADPCM-B** (0x10-0x1C:
inicios en 3954, 4803, 5417…) y **ADPCM-A** (canales 3-5: registros 0x0B-0x0D, 0x13-0x15, 0x1B-0x1D, 0x23-0x25 y 0x2B-0x2D del puerto B). El SSG
solo recibe volumen 0.

## P3. Plan

En la partida de Pulstar solo suenan ADPCM-A y ADPCM-B, que salen de la V-ROM
y no necesitan renders. El árbol ya tiene, de KOF98, las dos piezas exactas:
- `src/audio/ym2610.c`: el YM2610 de ymfm de MAME 0.264 traducido a C, con
  ADPCM-A y ADPCM-B (§7.1);
- `src/audio/snd_cpu.c` con `tools/recompz80.py`: el Z80 recompilado y
  comprobado contra MAME (§7.3-7.5).

Hay dos vías.

**Vía A (propuesta).** El driver 089-m1 recompilado y el YM2610 en C sin la
parte FM, salvo el eyecatch, que es el `neogeo-jingle.wav64` del logo:
1. Traza de PC del Z80 en MAME 0.264 (`tools/run_trace_z80*.sh` y
   `tools/z80_trace_pcs.py` pasados a `pulstar`) por el attract y las
   partidas. Estado: `tools/run_trace_z80_pcs.sh` ya acepta `GAME` y
   `KOF_DSW`. Una pasada sin entradas con Free Play (DSW bf, 126 s de máquina
   emulada) da 1444 PC distintos del Z80 (`build/z80trace/pcs_m1.txt`, dato
   derivado, fuera de git). Faltan las pasadas con partidas.
2. `recompz80.py` sobre 089-m1, y `snd_cpu.c` con la NMI y el bucle
   principal (`0148`) de este driver. El bucle lee el registro R (`0171`)
   solo con `FE95≠0`, que nadie pide.
3. Comprobación en el anfitrión, por orden del latch, contra MAME: escrituras
   del YM (`probe_ym.lua`, mismo formato) y respuestas en 0x320000. Después,
   la salida ADPCM de `ym2610.c` contra la de ymfm sin remuestrear.
4. Coste en ares: solo ADPCM-A/B (6 canales + 1) y el Z80. KOF98 lo
   descartó por el FM (§7.6-7.7), que aquí no suena.

**Vía B.** Traducir a C la lógica de órdenes del driver: ranuras ADPCM-A
`0376`, ranura ADPCM-B `04C3`, prioridades, bucles, volumen y pan, y
órdenes `04`-`09`, `14`, `18`, `19`. Decodificar con `adpcma.c` y la parte
ADPCM-B de `ym2610.c`. Gasta menos CPU, pero hay más código traducido que
comprobar.

En las dos vías:
- Las muestras van en el cartucho: los tramos de V-ROM que usa el driver,
  0x000000-0x08F5FF (ADPCM-A) y 0x085300-0x7D0FFF (ADPCM-B y el bucle `FF`),
  7,8 MB. Hoy el cartucho ocupa 14,6 MB.
- Las respuestas al 68000 (`snd_proto.c`, parte m1) se pasan a la NMI de
  089-m1: `0094` devuelve `(FE99)|80`, y `0B9B` y `0BAA` devuelven `0`. El
  cambio de slot va por `0C5A`. Los tiempos de cada `out ($0C)` se miden como
  en KOF98 (`tools/proto_events.py`). Hoy no cambian nada que lea el 68000.

**Renders largos:** no hacen falta con ninguna de las dos vías. Si se
quisieran renders de referencia de las 18 músicas ADPCM-B (unos 10 minutos de
audio), se coordinan antes por el disco.

## P4. Sonido del cartucho: 089-m1 recompilado, salto del bucle `0148` y YM2610 (vía A)

**Trazas de PC (MAME 0.264).** Las del Z80 se sacan con las entradas de las
pasadas de cobertura del carril C (`/home/user/pul-c/build/cov`: `play_s1`,
la partida que pasa la STAGE 1, 24 387 fotogramas; `tr_attract`, sin
entradas, 20 100), con su fecha fija (`fixtime.so`, `KOF_EPOCH`) y DSW `bf`,
por `tools/mame/trace_pcs.lua` con `KOF_TRACE_CPU=audiocpu` y
`tools/z80_trace_pcs.py`. La traza empieza en el fotograma 531: el último
paso a `m1` (escritura del latch de sistema, `NEO.audio_rom`) cae en el
ciclo 35 801 856 del Z80 (fotograma 530 de 67 584 ciclos), y antes corre
`sm1`, cuyos PC no son de `089-m1`. Resultado: 2168 PC distintos en
`play_s1` y 2206 en el attract, 2250 en total (dato derivado, fuera de git).
`tools/recompz80.py build/rom/089-m1.m1 build/z80/gen/pulstar_z80.c` con las
dos trazas: 4121 instrucciones, 1034 tramos rápidos, 0 PC sin decodificar.
Orden para la caché de instrucciones: `tools/z80_hot.sh` cuenta en el host las entradas por PC
(`chain_play_s1`, `chain_game_s3`, ambas EQUAL BY FRAME) en `build/z80/pulstar_z80hot/` y, si ese
directorio existe, el Makefile compila `build/z80/hot/pulstar_z80.c` (`tools/z80_hot_order.py`): los mismos
1034 tramos, los 489 que se ejecutan primero (de más a menos entradas) y los 545 restantes con `cold`.
Cada tramo acaba en un `goto`, así que solo cambia su sitio. En ares, sin disposición, cuadros 600-6000
de la repetición de `chain_play_s1`: el Z80 baja de 1747 a 1291 µs por cuadro y el cuadro de 19,14 a
18,38 ms; `pulstar-native-check.z64` con `chain_play_s1`: todo a 0 y latch 4176/4176.
En las seis capturas no queda **ninguna instrucción fuera del código
recompilado** (`hwsnd: 0 Z80 instructions outside`).

**Salto del bucle ocioso, sacado de la ROM.** El bucle `0148`-`0151`:
`ei / ld a,($FE47) / ld b,a / ld a,($FE46) / cp b / jr z,$0148`. `FE47` es
el índice de escritura del anillo de órdenes (solo lo escribe la NMI, en
`0091`) y `FE46` el de lectura (`0158`, `01E3`, fuera del bucle). Mientras
son iguales, una vuelta deja A, B, F, IFF1 = IFF2 = 1 y la RAM igual que la
anterior; solo cambian el reloj y R. A diferencia de 242-m1, **no hay
contador**: la entrada de `IDLE` en `recompz80.py` lleva `counter=None`, y
`Z80_IDLE_SKIP(-1, …)` (`src/z80/z80_rt.h`) solo descuenta el presupuesto y
suma R. El criterio es el de KOF98, sin cambios:
- se mide una vuelta real entre dos pasos por `0148` (`Z80_IDLE_MARK`), sin
  ninguna interrupción tomada entre medias (`z80_ints` igual);
- se saltan k = (presupuesto − 1) / ciclos de la vuelta vueltas, siempre
  dentro de la llamada a `z80_exec()`, en la que las líneas de NMI e IRQ
  no cambian (los timers del YM y el latch cortan las llamadas);
- el resto corre instrucción a instrucción hasta el final del presupuesto.

Por eso la instrucción en curso cuando llega la NMI y su ciclo son los de
MAME: **la fase de la NMI no cambia**. El `ei` de la cabeza no lo impide: la
vuelta medida pasa por él con IFF1 = 1, y una IRQ pendiente se habría tomado
en ella (y entonces no se salta).

**Comprobación bit a bit** (`tools/check_native.sh` con
`NATIVE_Z80_RECOMP=build/z80/gen/pulstar_z80.c`: `snd_cpu.c` con el m1
recompilado y el salto, sm1 por el intérprete de MAME, detrás de
`tools/recomp/hwsnd.c`):

| Captura | Resultado | Vueltas saltadas | Ciclos saltados / total |
|---|---|---|---|
| `chain_boot` | EQUAL BY FRAME | 3 123 881 | 156 194 050 / 202 616 842 |
| `chain_warm` | EQUAL BY FRAME | 3 481 788 | 174 089 400 / 202 616 843 |
| `chain_play_s2` | EQUAL BY FRAME | 5 669 698 | 283 484 900 / 337 784 849 |
| `chain_opts_s1` | EQUAL BY FRAME | 11 137 151 | 556 857 550 / 608 120 841 |
| `chain_attract` | EQUAL BY FRAME | 24 822 079 | 1 241 103 950 / 1 358 303 245 |
| `chain_irq2` (con el arreglo de `read_inputs` del carril A, 7e27f46, aplicado solo para la prueba) | EQUAL BY FRAME | 19 760 569 | 988 028 450 / 1 092 225 045 |

En el attract el salto cubre el 91,4 % de los ciclos: quedan 5831 ciclos
reales por fotograma (117 199 295 en 20 100).

**Entradas y salidas del Z80 contra MAME, con su tiempo.**
`tools/mame/probe_z80io.lua` (cada acceso de E/S del Z80 con
`machine.time`) frente a `NATHOST_IO_LOG` de `nathost`
(tiempo = ciclo × 250 000 000 000 as), `chain_play_s2` con sus entradas:
**47 363 accesos idénticos**, valor y tiempo, hasta el final de la captura.
Ojo: la pasada de MAME tiene que ir con el depurador como la captura
(`-debug -debugger none -debugscript tools/mame/start.cmd`). Sin él, las
entradas de `KOF_INPUTS` entran un fotograma más tarde (la primera
diferencia es el latch `07`, 17 ms después).

**Sonido contra la WAV de MAME 0.264** (`-samplerate 55555 -wavwrite`, la
tasa del stream del YM, sin remuestreo; `tools/mame/run_probe.sh` con
`probe_latch.lua` y el depurador). El modelo da las muestras de `snd_cpu`
desde el encendido (`NATHOST_SND_DUMP`); `tools/pulstar_wav_window.py`
las mezcla como MAME (rutas de `neogeo.cpp`, 0,28 / 0,98, `s16(x × 32767.0)`),
con el índice de `tools/ym2610/mame_wav_index.py`:

| Ventana | Muestras | Distintas | Correlación L / R |
|---|---|---|---|
| attract, eyecatch con FM (9-14 s) | 277 775 | 0 | 1,000000 / 1,000000 |
| attract, intro y demos (60-120 s) | 3 333 300 | 0 | 1,000000 / 1,000000 |
| attract entero (0-339,5 s, 20 100 fotogramas) | 18 860 922 | 0 | 1,000000 / 1,000000 |
| partida `chain_play_s2` (40,5-84,4 s: START, STAGE 2, ADPCM-A y ADPCM-B) | 2 438 865 | 0 | 1,000000 / 1,000000 |

`tools/ym2610/wav_check.py` sobre las dos pasadas enteras: 0 distintas
(18 864 706 y 4 691 066 muestras). En KOF98 la producción con renders Opus
daba una correlación mediana de 0,989; aquí no hay renders: es el mismo
cálculo que MAME.

**Por qué esta vía y no la de KOF98.** KOF98 lleva en producción la música
en Opus (renders de MAME), el ADPCM-A decodificado en vivo por
`kof_audio.c` y las respuestas de `snd_proto`. En Pulstar:
- la música es ADPCM-B de la V-ROM: no hay nada que renderizar, y un Opus
  sería más caro (decodificación y RSP) y no exacto;
- las respuestas al 68000 dependen de la fase de la NMI (P1), que
  `snd_proto` no puede dar: sin el Z80, el attract se aparta de MAME;
- el FM solo suena en el eyecatch (la secuencia `5F` de la orden `02`).

Así que el cartucho lleva el lado exacto: el 089-m1 recompilado con el
salto, el sm1 por el intérprete (solo corre hasta que el driver toma el
control), el YM2610 en C con el FM en la RSP (`KOF_FM_RSP`, exacto en
KOF98 con `KOF_FM_CHECK`) y la V-ROM (8 MB) en el cartucho, leída por PI DMA
en líneas de 256 bytes. Es `KOF_SOUND_EXACT`, que pasa a ser el valor por
omisión para cualquier juego que no sea kof98 (Makefile).

**Integración** (`src/kof_main.c`, `KOF_NATIVE` con `KOF_SOUND_EXACT`):
tras `nhw_init`, `hwz80_init` (con `hwz80_m1_mask` = tamaño de `m1.bin` − 1,
la máscara de `neogeo.cpp`), `sched_z80.idle_until = 0`,
`NEO.sound_reply` (el planificador hasta la lectura, como `nathost`),
`sound_latch_sync`, `audio_rom` y `sound_reset`. Sin cambios en `nhw.c`.
`tools/build_game_romfs.py` añade `m1.bin`, `sm1.bin` (sus primeros 32 KB) y
`vrom.bin` (089-v1 + 089-v2); `vrom_line` devuelve ceros más allá del
fichero. El cartucho pasa de 14,6 a 23,1 MB.

**Coste en ares** (línea `KOF SOUND`, media por fotograma de cada tramo de
60 fotogramas; `tools/run_ares.py`, sin entradas, Xvfb :92):

| Cartucho y tramo | Z80 + YM | de ello YM | Z80 solo | ciclos reales del Z80 | `audio_feed` (fm_poll + convert + ai) | Total |
|---|---|---|---|---|---|---|
| `pulstar.z64`, FM en la RSP, fotogramas 600-4140 (eyecatch, Aicom, intro, demo) | 4,29 ms (2,99-5,36) | 2,99 ms | 1,31 ms | 4185 | 2,52 ms (1,91 + 0,35 + 0,26) | **6,81 ms** (5,50-7,97) |
| `pulstar.z64`, FM en la RSP, arranque 0-600 (sm1 por el intérprete, sin salto) | 11,32 ms | 1,95 ms | 9,36 ms | 59 763 | 2,51 ms | 13,83 ms |
| `pulstar-native-check.z64` (`chain_attract`), fotogramas 600-20 100 | 4,38 ms (2,99-6,10) | 3,03 ms | 1,35 ms | 4172 | 2,44 ms | 6,81 ms (5,42-8,52) |
| `pulstar.z64` con `KOF_FM_RSP=` (todo el YM en la CPU), fotogramas 600-3780 | 23,28 ms | **21,64 ms** | 1,64 ms | 4248 | 1,44 ms | 24,72 ms |

- El Z80 de 089-m1 cuesta 1,3 ms por fotograma, por debajo de la estimación
  de 1,5 ms de P1 (sacada del coste por ciclo de kof98): 4185 ciclos
  reales, unos 312 ns por ciclo con el planificador incluido.
- Con todo el YM en la CPU, el FM cuesta unos 19 ms más aunque no suene:
  `ym2610.c` (ymfm) avanza fase y envolvente de los 4 canales en cada
  muestra. Por eso se queda **el FM en la RSP** (`KOF_FM_RSP=1`, por
  omisión), que además es lo único que hace falta para el eyecatch.
- En el arranque el sm1 va por el intérprete y sin salto del bucle: 9,4 ms
  de Z80 durante unos 530 fotogramas (y otra vez tras el reinicio del
  vigilante). Recompilarlo (`Z80_GEN_BIOS`, como kof98) costaría 319 KB de
  código (§7.5) para unos 9 segundos de logo y eyecatch; queda así.
- Ninguna muestra perdida: la línea `KOF SOUND dropped` no sale.

## P5. Presupuesto del sonido (carril B): de 6,7 a 4,8 ms por fotograma

Objetivo del coordinador: sonido ≤ 3 ms por fotograma sin salir de lo
exacto. Medido en ares (`tools/run_ares.py`, sin entradas, Xvfb :92), media
de las líneas `KOF SOUND` de los fotogramas 600-2640 (eyecatch, Aicom,
intro y demos); el reparto por función con `ares-cprof`
(`/home/user/int-tools/ares-cprof`, ventanas de los mismos fotogramas).

| Paso | Z80 solo | YM (con `fm_submit`) | de ello `fm_submit` | `audio_feed` (fm_poll + convert + ai) | Total |
|---|---|---|---|---|---|
| Antes (P4, 8 lotes) | 1,39 ms | 2,81 ms | 0,12 ms | 2,53 ms (1,92 + 0,35 + 0,26) | 6,72 ms |
| 1. Mezcla entera, `fm_complete` directo a `ai_buf`, CDE del anillo | 1,40 | 2,71 | 0,12 | 1,62 (1,39 + 0,01 + 0,23) | 5,74 |
| 2. CDE dentro de `ym2610_generate_ev_block` | 1,40 | 2,68 | 0,13 | 1,63 | 5,71 |
| 3. Mezcla en la RSP (`rsp_mix.S`) | 1,57 | 2,96 | 0,43 | 0,66 (0,41 + 0,01 + 0,24) | 5,19 |
| 4. Pares directos al búfer del AI, `FM_BATCHES` 4 | 1,59 | 3,05 | 0,80 | 0,39 | 5,03 |
| **5. Pares directos al AI, `FM_BATCHES` 8** | **1,55** | **2,91** | 0,43 | **0,34** (0,32 + 0,01 + 0,01) | **4,81** |

Qué hace cada paso:
- **Mezcla entera.** `(int)((float)x * 0.98f)` para x en [−32768, 32767]
  (la salida FM + ADPCM ya recortada a 16 bits) es
  `sign(x) * ((|x| * K) >> 32)` para todo K en [4 209 067 951, 4 209 070 572]
  (búsqueda exhaustiva en el host, `tools/ym2610/mix098_check.c`: producto
  IEEE de precisión simple redondeado al más cercano y truncado, como
  `mul.s` / `trunc.w.s` del VR4300); `mix098` usa el centro con `multu` /
  `mfhi`. Con la salida SSG distinta de 0 queda el cálculo en coma flotante.
- **CDE** (`cache 0x0d`, Create Dirty Exclusive del VR4300): las líneas de
  16 bytes que se van a escribir enteras antes de leerlas (las muestras de
  cada trozo de ADPCM-A en el anillo) se toman sin el relleno de un fallo
  de escritura. ares lo emula (`interpreter-ipu.cpp`, caso 0x0d).
- **`rsp_mix.S`** (overlay nuevo, tras `rsp_fmv` en cada lote): suma la
  parte de la CPU (ADPCM, int32, del anillo) y el FM (int32, de `rsp_fmv`),
  recorta a 16 bits en la unidad escalar y multiplica por 0,98 en vectores
  como `(15 |x| + ((|x| * 0xAE15) >> 16)) >> 4` (= `(|x| * 1 027 605) >> 20`,
  igual para los 65 536 valores: `mix098_check.c`), con el acumulador leído
  por `vsar`. Devuelve pares int16 L, R. La CPU escribe de vuelta las
  líneas del anillo del lote antes de mandarlo (`data_cache_hit_writeback`:
  esa es la subida de `fm_submit`) y ya no lee ni el anillo ni el FM. Un lote
  con alguna salida SSG distinta de 0 lo mezcla la CPU (`mix_sample`); en
  Pulstar el SSG solo recibe volumen 0 (P1), así que no pasa. Las muestras
  de un lote son consecutivas en el anillo (un lote nuevo al dar la vuelta).
- **Pares directos al AI**: `ai_put` escribe en el búfer de libdragon que se
  está llenando (no cacheado; abierto entre llamadas, como `audio_push`), y
  solo cuando los cuatro están llenos va a `ai_buf` (ahora 8 KB, antes 32 KB).
  En toda la medida `ai_buf` no se usó (pico 0).
- **`FM_BATCHES` 4** (−16,5 KB de RDRAM, pedido por el presupuesto de
  memoria): `fm_submit` espera a la RSP con cuatro lotes en vuelo (+0,37 ms).
  Se queda en 8.

**Lado del planificador** (tiempo del 68000, no está en las cifras de
arriba). `head()` de `neo_sched.c` preguntaba `sched_z80.next_timer()` en
cada tajada (unas 3200 veces por fotograma): `z_next_timer` 1,94 ms y
`snd_next_timer_clock` 0,36 ms por fotograma (cprof). Ahora el YM2610 lleva
`t_gen`, que cambia con `t_expire` (`update_timer` y el arranque o reinicio
del chip; el preescalador es fijo, 0x24-0x26 solo se leen al arrancar un
temporizador, los bits 4-5 de 0x27 y la IRQ solo tocan el estado), y
`head()` reutiliza el último valor mientras no cambia: `z_next_timer` 0,02
ms. `head()` en sí pasa de 2,79 a 3,10 ms (la comprobación); neto, unos
−1,9 ms por fotograma del lado del 68000. `head()` (3,1 ms) y
`execute_timers` (0,8 ms) son del planificador del 68000 (carril A).

**Exactitud.**
- Host: las 7 capturas `EQUAL BY FRAME` con el Z80 recompilado; volcados
  `NATHOST_SND_DUMP` del attract y de `chain_play_s2` idénticos byte a byte
  a los que daban 0 muestras distintas contra la WAV de MAME (P4);
  `NATHOST_IO_LOG` de `chain_play_s2` idéntico al `probe_z80io` de MAME
  (47 363 accesos).
- ares, `make KOF_FM_CHECK=1` (un segundo chip en la CPU comprueba cada
  muestra del FM de la RSP; cada par de `rsp_mix` contra la mezcla en coma
  flotante; y, en el paso 5, el orden de los pares que llegan a los búferes
  del AI): fotogramas 0-5100 del paso 3, **4 786 435 muestras, 0 distintas**
  en FM y en mezcla; del paso 5 (unos 5400 fotogramas), **5 012 173 muestras, 0
  distintas** en FM, en mezcla y en el orden de los pares del AI.
  (`KOF_FM_CHECK` no funcionaba en Pulstar: faltaban el arranque del chip
  de comprobación en la ruta nativa y los `--wrap` de escritura, lectura y
  temporizador en `GAME_SND_LDFLAGS`; arreglado.)

**Memoria** (pedida para el presupuesto del carril A). Estática del sonido
exacto: 089-m1 recompilado 315,7 KB, núcleo Z80 de MAME 136,3 KB, bss de
`snd_cpu` 54,8 KB (anillo 48 KB), `ym2610.o` 39,2 KB, microcódigo RSP
16,6 KB, lotes FM 33 KB, `fm_recs` 18 KB, caché de la V-ROM 33 KB, `ai_buf`
8 KB (antes 32). Montón: m1 + sm1 160 KB, búferes del AI 35 KB. La V-ROM no
está en RDRAM: se lee por PI DMA en líneas de 256 bytes (caché de 32 KB).
- Anillo de 2048 en vez de 4096: **no cabe**. Pico medido (`KOF SOUND ring
  peak`, desde el encendido hasta el fotograma 2700) 2222 muestras con 8
  lotes y 1923 con 4: una actualización de 20 ms (1111) más los lotes en
  vuelo. Se queda en 4096 (sin pérdidas: `dropped=0`).
- El mezclador de libdragon (`Mixer`, 4,3 KB, y su microcódigo) lo usa el
  jingle del logo (`neogeo_logo.c`): se queda.

**089-m1 parcial (medida, sin cambio).** Con `NATIVE_SND_CFLAGS=-DSND_READ_MAP`
y `NATHOST_M1_MAP` (nathost: cada lectura del m1, búsqueda, operandos y datos,
por líneas de 256 bytes): en `chain_attract` y `chain_play_s2` se leen 49
líneas distintas (12,25 KB, 11-12 tramos), todas por debajo de 0x5400; por
las ventanas con banco (m1 0x8000-0x1ffff) ninguna. Unos 47 cambios de línea
por fotograma; con una caché LRU de 32 líneas (8 KB) 0,01 lecturas por PI por
fotograma (13 como mucho, al empezar), con 16 líneas (4 KB) 1,0 (máx. 46).
En las partidas de C (`chain_game_s2`, `chain_game_s3` y `chain_game_s4`, que
siguen desde el encendido hasta la fase 2, 3 y 4) salen las mismas 48 líneas
por debajo de 0x5400 y ninguna por las ventanas con banco.

Hecho (decisión del coordinador): en RDRAM queda solo la ventana fija
0x0000-0x7fff (`m1.bin`, los primeros 32 KB). El m1 entero va crudo en el
cartucho (`m1far.bin`, `tools/build_game_romfs.py`) y lo que se lee por las
ventanas con banco (`snd_set_m1_far`) viene de 16 líneas de 256 bytes por PI
DMA (`m1_far_read` en `src/kof_main.c`). Es exacto lea lo que lea una fase
posterior. Montón de las ROM del Z80: de 163 856 a 65 552 bytes. En ares
(900 s): `m1 far lines read=0`. Z80 solo 1,69 ms (antes 1,55), con los
mismos ciclos del Z80 por fotograma y el mismo trabajo. Medida con
`ares-cprof` en P6: no es solo la disposición.

**Qué falta para 3 ms** (paso 5, 4,81 ms):
- YM 2,91 ms. `ym2610_generate_ev_block` 1,6-1,7 ms: escribir la parte
  ADPCM-A en el anillo (fallos de caché) y el bucle de ADPCM-B por muestra
  (interpolación con dos productos). Lo demás: escritura de vuelta del
  anillo 0,19, `cache_operator_data` 0,07, `fm_ev` 0,05, `ssg_resample_2_9`
  0,04, `ym_gen_to` 0,04, `ym_block_gen` 0,08.
- Z80 1,55 ms: `z80_exec` 0,58 (de ello 0,35 de fallos de icache; el
  `switch (PC)` de despacho 0,06; la prueba del bucle `0148` 0,02);
  `z_run_timed` 0,19 y `z_run` 0,14 (el reloj y la llamada), E/S y lecturas
  del Z80 0,1. Una disposición del código caliente podría ahorrar unos
  0,2-0,3 ms, no más.
- `audio_feed` 0,34 ms.
- Con solo la CPU no se llega: el mínimo razonable de este diseño ronda
  4,3-4,5 ms. **Llegar a ≤ 3 ms exige pasar ADPCM-A y ADPCM-B a la RSP**
  como el FM: la CPU llevaría solo las direcciones y el EOS (pasos
  deterministas por reloj, sin decodificar) y las líneas de la V-ROM que
  hagan falta. La RSP decodificaría, mezclaría y daría los pares int16 (ya lo
  hace `rsp_mix`). Estimación: YM unos 0,5 ms (eventos FM, contabilidad
  ADPCM, envío), sin anillo de la CPU ni escritura de vuelta; total unos
  2,4 ms (Z80 1,55 + YM 0,5 + feed 0,34). Coste en la RSP: unos 50 000 ciclos
  más por fotograma (unos 0,8 ms).

## P6. ADPCM-A y ADPCM-B en la RSP (carril B): 3,24 ms por fotograma

Pedido del coordinador: la CPU lleva las direcciones y las banderas del
ADPCM; la RSP decodifica, interpola, aplica volumen y panorama, y mezcla en
`rsp_mix`. Objetivo: sonido total ≤ 3 ms, con la RSP medida aparte (también
lleva la imagen). Medida como en P5: ares, sin entradas, media de las líneas
`KOF SOUND` de los fotogramas 600-2400, y `ares-cprof` para el reparto.

**Diseño.** El chip de la CPU (`ym2610.c`) sigue siendo el de siempre: el
mismo FM por eventos, los mismos temporizadores, direcciones, EOS y estado
que lee el Z80. Con `y->arec` puesto, en vez de decodificar escribe un
registro por lote (`ym_arec_t`, 960 bytes, en `ym2610.h`):
- **ADPCM-A**: una palabra por reloj (cada 3 muestras), con el nibble de
  cada canal (bits 4c..4c+3) y un bit por canal que pone el acumulador a 0
  (canal parado o al final).
- **ADPCM-B**: el código de cada avance de la posición. El bit 0x10 marca un
  reinicio antes del código y el 0x20 el final sin repetición.
- **Eventos**, en la muestra en que pasan: key-on (acumulador y paso a 0),
  parámetros de salida de un canal A (`mul`, `shift`, panorama, como
  `adpcma_value`) y el estado de B (reinicio, posición, tasa, volumen,
  panorama, en marcha). La primera muestra de cada lote lleva una foto de
  esos parámetros. Los decodificadores viven en la RSP.

`rsp_mix.S` (órdenes Run, Reset e Init):
- Repite ese registro como `ym2610_arec_run`, el intérprete en C de
  `ym2610.c`.
- Decodifica en la unidad escalar, muestra a muestra. Las seis salidas de A
  y sus sumas se hacen en vectores en cada reloj (`VSUMS`):
  `adpcma_value` = `(S * FACT) >> 16 & ~3`, con `S = (int16)(acc << 4)` y
  `FACT = mul << (16 - shift)`. Con `shift` 5-16 y `mul` 0-15, `FACT` es
  menor que 2^15, y la mitad alta de `vmudm` es el suelo, como el
  desplazamiento aritmético.
- La interpolación y el volumen de B van en vectores, de 8 en 8 muestras.
- Suma el FM de `rsp_fmv`, recorta y aplica el 0,98 de P5.
- Los DMA: el registro entero, el FM por trozos de 32 muestras y los pares
  de salida.

El lado del CPU (`fm_submit`) escribe el registro entero de vuelta,
invalida los pares de salida y manda las órdenes. La salida SSG sigue en la
CPU y solo se mezcla en la CPU si un lote la tiene distinta de 0 (P5).

**Lo demás en la CPU:**
- **SSG en silencio sin escribir**
  (`ssg_unwritten_ok`). En `ym2610_generate_ev_block`, un SSG en silencio
  avanza sus contadores en forma cerrada. De las k muestras desde s0,
  `(k + (s0 & 1)) / 2` tienen índice impar y suman 4 relojes; las demás
  suman 5. Además no escribe sus 0 en el anillo: el lote solo lee el SSG si
  alguna muestra es distinta de 0 (`b->ssg`). Al llegar la primera, `fm_ssg_on`
  pone los 0 de las muestras anteriores del lote. Era la línea más cara del
  bloque: 0,51 ms por fotograma de fallos de caché al escribir los 0 del
  anillo.
- **CDE de las palabras de reloj** de cada trozo (líneas enteras nuevas). Una
  primera versión hacía CDE de los 960 bytes del registro al empezar cada
  lote. Era peor (+0,12 ms): cada línea queda sucia y se escribe de vuelta
  entera, y desplaza otras líneas de la caché. Quitada.
- **089-m1**: la lectura por ventana con banco hace una sola comparación
  (`m1_near`), y la llamada a `m1_far` está fuera de línea (`m1_far_rd`).

| Paso (fotogramas 600-2400) | Z80 solo | YM (con `fm_submit`) | `fm_poll` | Total |
|---|---|---|---|---|
| P5 paso 5 (`cut5`) | 1,59 ms | 2,87 ms | 0,32 | 4,80 ms |
| 089-m1 parcial (1bf44d7) | 1,73 | 2,91 | 0,32 | 4,98 |
| ADPCM en la RSP (68c88e4) | 1,57 | 2,21 | 0,33 | 4,13 |
| + SSG en silencio sin escribir | 1,55 | 1,44 | 0,32 | 3,32 (600-2160) |
| + `m1_near`, CDE del reloj, `VSUMS` | **1,52** | **1,40** | **0,31** | **3,24** |

Lo que queda (cprof, por fotograma):
- `z80_exec` 0,74 ms, de ello 0,51 de fallos de icache. El Z80 corre en
  unas 29 tajadas por fotograma y entre ellas el código del 68000 vacía la
  icache.
- `ym2610_generate_ev_block` 0,44: los registros de reloj, el bucle de
  posición de B y el FM.
- `arec_bclk` 0,13, `fm_ev` 0,13, `fm_pack` 0,08.
- `fm_poll` 0,31, sobre todo `memcpy` de los pares al búfer del AI: 0,19,
  con fallos al leer los pares que escribió la RSP.

Por debajo de 3 ms haría falta, por ejemplo:
- que la RSP escriba los pares directamente en el búfer del AI (el DMA pide
  8 bytes de alineación y un lote puede empezar en un par impar);
- o menos tajadas del Z80.
No está hecho.

Probado y descartado: copiar en `ai_write` por el alias cacheado del búfer
del AI y luego `data_cache_hit_writeback_invalidate`, en vez de escribir
directamente en la memoria sin caché. Medido igual que arriba (fotogramas
600-2400, `sndstat`):
- `feed_fm_poll` sube de 313 a 578 µs por fotograma;
- el total del sonido, de 3,24 a 3,57 ms.

Cada línea de 16 bytes cuesta un relleno, porque la escritura reserva línea,
y además su vuelta a la memoria. Escribir directamente en la memoria sin
caché ya era más barato.

**Tiempo de la RSP** (`make KOF_SND_RSP_MEASURE=1`: uno de cada 16 lotes
corre solo, con la RSP parada antes, y se espera cada parte; los µs por
muestra × 938,7 muestras por fotograma: 55 555,6 Hz / 59,185 Hz):

| | µs por fotograma |
|---|---|
| FM (`rsp_fmeng` + `rsp_fmv`, ya en P5) | 8 993 |
| ADPCM + mezcla (`rsp_mix`, sin el cambio de overlay) | 3 320 (antes de `VSUMS` 3 360) |
| Cambio de overlay a `rsp_mix` | 45 por lote, unos 4 lotes por fotograma |

Total del sonido: unos **12,5 ms de RSP por fotograma de 16,9**. La imagen
(`make KOF_RSP_MEASURE=1`, `rsp_rdp`, espera por la RSP y el RDP de una
imagen de cada 8, que también incluye el sonido que haya en la cola) dio
3,5-8,3 ms de media por ventana entre los fotogramas 600 y 1920.

Hoy no se nota, porque el juego aún no va a velocidad completa en esas
fases (`cpu68k` de 26 a 250 ms por fotograma). **A 59,19 fotogramas por
segundo, sonido e imagen no caben juntos en la RSP.** `rsp_mix` cuesta unos
220 ciclos de RSP por muestra; la estimación de P5 era de unos 0,8 ms y la
medida es de 3,3. Casi todo es el marco escalar por muestra (los carriles
de la pasada 1, las sumas y recortes de la pasada 2, unas 100 instrucciones
por muestra) más los relojes de A: `VSUMS` solo ahorró unos 40 µs porque
suelen sonar pocos canales A.

Siguiente paso posible, no hecho: pasar a vectores las pasadas 1 y 2
(sumas de 32 bits por el acumulador y recorte con `vch`/`vcl`).

**Exactitud:**
- Host, `NATIVE_SND_CFLAGS=-DSND_AREC_CHECK` (`snd_cpu.c`). Dos chips más
  con las mismas escrituras, temporizadores y reinicios:
  - uno por bloques, como en el N64;
  - otro con registros, en lotes de longitud seudoaleatoria. Un cuarto de
    sus trozos va muestra a muestra. Lo repite `ym2610_arec_run`.
  - Se compara cada muestra (ADPCM y SSG) y los bytes de estado después de
    cada trozo, más el SSG del chip por bloques contra el del chip normal.
  - Cuando el chip de registros deja una muestra sin escribir, esa ranura
    tiene un valor centinela y debe ser la de un 0.
  - `chain_play_s2` 4 691 065 muestras, `chain_attract` 18 864 705,
    `chain_boot` 2 813 974 y `chain_game_s4` 84 238 853: **0 distintas, 0
    estados distintos, SSG 0 distintas**. Las cuatro EQUAL BY FRAME.
- ares, `make KOF_FM_CHECK=1`: el chip de la CPU como referencia, frente a
  cada muestra de la RSP (FM y mezcla) y al orden de los pares del AI.
  - Primera versión: 4 898 840 muestras (1200 s), 0 distintas.
  - Versión final: **3 604 409 muestras (1000 s, hasta el fotograma 3840),
    0 distintas** en FM, mezcla y AI.
  - Una versión intermedia de `VSUMS` dio diferencias desde la muestra
    2 355 633. Guardaba S en el registro que aún tenía el nibble. La
    comprobación lo encontró y está arreglado.

**Avisos de coherencia de `rsp_mix`.** Los de antes (249 avisos `RSP DMA`
en los PC 0x2f8, 0x328 y 0x36c en cada ejecución larga, hasta el tope de
ares) venían de la versión anterior. Leía por DMA el anillo de la CPU, con
líneas compartidas con el lote siguiente y aún sucias, y el redondeo de
salida caía en carriles fuera del lote. Ahora `rsp_mix` solo lee:
- el registro, escrito de vuelta entero;
- el FM, que escribe la propia RSP.

Los pares de salida van a líneas propias, invalidadas y con 4 de margen
(`mo[FMB + 4]`). Los carriles fuera del lote valen 0. En las ejecuciones de
1000 y 1200 s, **0 avisos de `rsp_mix`**. Quedan 5-8 avisos en el PC 0x0e8
durante el logo, antes de `audio_init` (otro microcódigo).

**Los +0,14 ms del 089-m1 parcial, medidos.** Se reconstruyeron db74962 y
1bf44d7 (los ELF; el de db74962 tiene los mismos símbolos y tamaños que el
de `cut5`). Con `ares-cprof` cada segundo emulado, en la ventana entre los
volcados que siguen a los fotogramas 720 y 1380, por fotograma:
- **Z80 entero +152 µs**, por clase:
  - instrucciones +16,5 µs;
  - relleno de icache +83;
  - relleno y escritura de vuelta de dcache +44;
  - aciertos +9.
- YM +47 (dcache).

La causa del código es esta. `z80_read` llama ahora a `m1_far`, así que deja
de ser una función hoja. GCC con `-fipa-ra` sabía qué registros tocaba la
versión hoja. Ahora quienes la llaman guardan más registros alrededor de la
llamada:
- el marco de `arg16` pasa de 40 a 48 bytes;
- los manejadores `op_*`, `dd_*` y `xycb_*` crecen de 4 a 16 bytes cada uno;
- `z80_exec` crece 3 416 bytes;
- `op_7e` deja de ir en línea.

De ahí salen las instrucciones de más y parte de los fallos de icache. Con
`m1_near` el efecto sigue: los tamaños son los mismos, porque la llamada
sigue en `z80_read`.

Lo demás es disposición, y también se midió. Todo lo que hay después de
`z80_exec` se desplaza 8 128 bytes. `ix_decode` (el intérprete del 68000)
cae en la icache (16 KB, de correspondencia directa) sobre `memset` y
`opcode_at`:
- `ix_decode` pasa de 19,8 a 46,3 ms por fotograma en esa fase interpretada;
- `opcode_at` +13,8 ms y `memset` +10,9 ms;
- el `cpu68k` de ares en producción, en el fotograma 1320, pasa de 230 a
  333 ms.

Es un riesgo del carril A: cualquier cambio de tamaño antes de `ix_decode`
lo mueve. En las compilaciones siguientes (ADPCM en la RSP), con el mismo
código del m1, el Z80 solo vuelve a 1,52-1,57 ms (`cut5`: 1,59). Así que el
coste neto del m1 parcial depende de dónde caiga el código. Lo fijo son los
16,5 µs de instrucciones.

# Audio de kof98: driver Z80, órdenes de sonido y empaquetado

Carril C. El N64 no emula el Z80 ni el YM2610. La lógica del driver (órdenes,
prioridades, canales) se traduce a C. Los efectos ADPCM-A se reproducen con
**los datos originales de la V-ROM**, decodificados en la CPU con el algoritmo
ADPCM-A del YM2610 (bit a bit igual que MAME 0.264, §6). La música y los
efectos FM, que necesitarían emular el FM, se graban aislados en MAME 0.264 con la ROM del
usuario y se reproducen como WAV64, como en el port de Metal Slug X. A
diferencia de aquel port, aquí la lista de órdenes,
sus parámetros, prioridades y canales **se leen del driver Z80**: no se
miden con pares de sonidos. El audio derivado de la ROM queda fuera de git,
en `build/` y `filesystem/`. En git solo hay herramientas, números y código.

## 1. El driver (`242-m1.m1`, «Sound Driver(ROM)Ver 1.7 98/06/16 To SNK»)

Se desensambló con el depurador de MAME 0.264 (`dasm`, tras el cambio de
slot de la BIOS, en el fotograma 900). Las direcciones son del Z80 (los
primeros 32 KB del `m1` coinciden con el mapa en ejecución).

**Recepción.** En la NMI (`0066`) se lee el puerto `00`. Un `03` salta a
`0DC9` (reinicio), y un `01` a `0DBB` (cambio de slot) si el driver no está
esperando un parámetro (`FDBA=0`). Cualquier otro byte entra en un anillo de
64 bytes (`FD25`, escritura `FD67`) y se devuelve por los puertos `0C`/`00`. El bucle principal
(`011D`) saca un byte cada vez (`012B`, lectura `FD66`) y lo pasa a `0175`.

**Despacho (`0175`).** Los bytes `< 0x20` van por la tabla de saltos `0D7B`.
Los demás miran su tipo en `0x3038 + (orden − 0x20)`:

| Tipo | Órdenes | Rutina | Qué es |
|---|---|---|---|
| 0 | `4C–4F`, `57–64`, `66–6F`, `74–79`, `7B–7E`, `80–BF` | — | ignoradas |
| 2 | `20–56` | `01A4` → `10E5` | música. Tabla de canciones `0x329E`: 50 con puntero; `27`, `4C–4F` son nulas |
| 5 | `65`, `70`, `71`, `72`, `73`, `7A`, `7F` | `0AC0` | efecto FM/SSG (tabla `[0x2E00]`, índice orden − `[0x3118]`=0x60). `73` es nula: quedan 6 |
| 3 | `C0–FF` | `01D3` | efecto ADPCM-A del juego 0. Índice `[0x2E04][orden − 0xC0]`. Los índices `≥ [0x311B]`=F0 son secuencias (`0618`), todas nulas en kof98 |

**Órdenes de sistema (`0D7B`).** Las que leen parámetros los toman con `01AC`,
que espera el siguiente byte del anillo:

| Orden | Rutina | Efecto |
|---|---|---|
| `01` | `0DBB` | cambio de slot (BIOS) |
| `02` | `0DD8` | arranca las cinco secuencias de `0x2724` |
| `03` | `0FFE` | apaga todo y salta a `0000`; al reiniciar, `FD11=FD12=FF`: música y efectos **desactivados** |
| `04` | `1019` | para todo, desactiva música y efectos |
| `05` | `104A` | para la música, la desactiva (`FD11`) |
| `06` | `1057` | para los efectos, los desactiva (`FD12`) |
| `07` / `08` / `09` | `1064` / `1070` / `1079` | activa música y efectos / solo música / solo efectos |
| `0A n` | `1082` | `F8B1=n`, `FD0E=1` (`n=0` ignorado) |
| `0D` | `10A2` | borra la tabla de ranuras ADPCM-A `F9EF` |
| `0E n` | `10D8` | `2656` con `B=n` (paso de tempo) |
| `0F` | `10B2` | para el efecto FM |
| `11` | `1096` | `FD0E=0`, `F8AF &= C7` |
| `14 p n` | `0F43` | para el efecto ADPCM-A en curso de (juego de `p`, índice `n`); `p=FF`: secuencias |
| `15 n` | `0FC7` | mapa del juego 8 vacío: no hace nada |
| `16..1E n` | `0E7A..0F0D` | efecto ADPCM-A `n` del juego del prefijo (abajo) |
| resto | `0DD7` | `ret` |

**Juegos ADPCM-A.** Cada prefijo comprueba `n` en un mapa de 256 bits
(`[0x2E20 + 2·juego]`, `0F1A`). Si el bit es 0, la orden no hace nada. La
entrada se lee en la tabla `[0x2E0E + 2·juego]`: 6 bytes
(prioridad, inicio, fin en unidades de 256 bytes, nivel/pan) o, en el
juego 7, 11 bytes con repetición y bucle (ver más abajo).

| Prefijo | `16` | `17` | `18` | `19` | `1A` | `1B` | `1C` | `1D` | `1E` |
|---|---|---|---|---|---|---|---|---|---|
| Juego | 6 | 5 | 0 | 8 | 1 | 4 | 2 | 7 | 3 |
| Códigos válidos | 164 | 247 | 0 | 0 | 229 | 227 | 224 | 239 | 232 |

Las órdenes de un byte `C0–FF` usan el juego 0. Son 52 con entrada: 34 con
muestra y 18 (`C0–D0`, `FE`) con inicio y fin 0. Estas tocan los primeros
256 bytes de la V-ROM: se renderizan igual, porque es lo que hace el driver.

**Juego 7 (`1D n`, `0296`/`024D`/`0306`).** La repetición `r` del byte 5
decide cómo suena la muestra:

- `r=0`: una vez, de inicio a fin.
- `r=FF`: de inicio a fin de bucle, y luego del inicio al fin del bucle sin fin.
  Son `1D11`, `1D13`, `1D14`, `1D15` y `1D19`; los para `14 1D n`.
- `r=k`: de inicio a fin de bucle, otras `k−1` veces el bucle y la cola
  (fin de bucle + 1 .. fin).

**Total:** 50 músicas, 6 efectos FM/SSG, 52 ADPCM-A de un byte y 1562 de
dos bytes: **1670 órdenes**. Lo genera `tools/sound_driver.py` (→
`build/audio/catalogue.json`).

## 2. Política de canales (leída del driver)

**ADPCM-A (`0439` → `0463`).** Los efectos usan los canales ADPCM-A 3, 4 y 5
del YM2610, que corresponden a las ranuras `F9E0`, `F9E5` y `F9EA` (activa,
prioridad, juego, índice).

Cada código tiene una prioridad (byte 0 de la entrada; menor valor = más
importante) y un grupo de 2 bits (`0x2E38 + 64·juego + n/4`, desplazado
`2·(n&3)`). Grupo 0: cualquiera de los tres canales. Grupos 1/2/3: solo el
canal 3/4/5.

Un efecto nuevo funciona así:

1. Toma el primer canal libre de su grupo.
2. Si no hay ninguno libre, sustituye al canal ocupado con el mayor valor de
   prioridad que sea ≥ el suyo. En los empates gana el canal posterior.
   (El tercer canal no sube el umbral, `051B`, lo que no cambia el
   resultado.)
3. Si no, se descarta.

La ranura se libera cuando el YM2610 marca el fin de la muestra (IRQ `194C` →
`0306` → `0354`). Con `06` o `03` (efectos desactivados) los efectos se
ignoran. 1585 códigos son del grupo 0 y 29 de un canal fijo; de ellos,
`1A2C/1A2D/1A2F/1A30` salen estéreo panoramizados.

**FM/SSG (`0AC0`).** Hay una sola ranura (`FD0A`, `FD0B`). Un efecto nuevo
suena si la ranura está libre o si su prioridad (byte 4) es ≤ la actual.
Prioridades: `65`:1, `70`:2, `71`:1, `72`:5, `7A`:5, `7F`:0. `7F` suena
aunque los efectos estén desactivados y marca `FD23=4`.

**Música (`10E5`).** No suena si `FD11≠0` (desactivada). Una canción nueva
sustituye a la anterior. El secuenciador la avanza en la IRQ del
temporizador A: `FD8B += FD89` y avanza un paso cuando la suma llega a
`0xD0` (`2605`). Usa 11 bloques de canal de `0x27` bytes en `FA24..FBD0`
(`117C`).

## 3. Captura de las órdenes del 68000 (attract, selección, combate)

`tools/mame/run_capture.sh ROMS build/cap1` lanza
`tools/mame/capture_sound_latch.lua`. Usa solo entradas: no escribe RAM. Anota
cada escritura del 68000 en `0x320000` con un *watchpoint* del depurador
(como en Metal Slug X: los *taps* de Lua sobre ese rango se pierden en
0.264), con el fotograma y el PC. También graba `-wavwrite` y un PNG cada
100 fotogramas.

El script se protege contra el reinicio de la BIOS, que lo relanzaría en el
mismo estado Lua y duplicaría los *watchpoints*. Plan de entradas: attract
hasta el fotograma 4200; moneda y START; A cada 40 fotogramas (modo,
equipo, orden) hasta el 6200; después, un patrón fijo de 600 fotogramas
hasta el 14000.

`tools/summarize_capture.py` divide los bytes en órdenes con el número de
parámetros del driver y las compara con el catálogo. Las fases se toman de
las capturas PNG:

- attract: 0–4200 (4200 = «HOW TO PLAY»);
- selección: 4200–4900 (4300 = selección de personajes, 4600 = «ORDER
  SELECT», 4900 = «ROUND 1»);
- combate: desde 4900 (5000 = «READY»).

| Fase | Órdenes | Distintas | Detalle |
|---|---|---|---|
| attract | 15 | 7 | sistema `01 03 07`; música `21 20 23`; FM `71` |
| selección | 27 | 12 | `01 03 07 09 0A2C`; música `20 22 23 28`; FM `71 7F`; ADPCM-A `1633` |
| combate | 638 | 85 | `06 09`; música `20 32`; FM `65`; 75 ADPCM-A; paradas `141C99 141C9A 141C9E 141CB2 141D11` |

En total hay 1312 escrituras y 680 órdenes, todas presentes en el catálogo.
El arranque del juego es `03` y, 6 fotogramas después, `07` (fotogramas 533
y 539), luego la música `21`. El 68000 escribe un byte por fotograma. Al
pasar a combate envía `06 09 09`.

## 4. Render aislado de cada orden

`tools/render_sound_commands.py --rom-dir ROMS` (con
`tools/mame/render_sound_commands.lua`) arranca kof98 sin entradas. En el
fotograma 700 suspende el 68000 con el depurador y patea el *watchdog*. Para
cada orden escribe en el latch `03`, `07` 6 fotogramas después (como el
juego), espera 40 fotogramas de silencio comprobado (`gap_peak`) y envía los
bytes de la orden, uno por fotograma. Graba a 48 kHz en estéreo.

La ventana de cada orden:

- **ADPCM-A:** la longitud de la tabla. Son (bytes reproducidos) × 2 a
  8 MHz/432, pasado a fotogramas de 59,185606 Hz y redondeado hacia arriba,
  más 30 fotogramas. En el juego 7 se aplica la regla de repetición; los
  bucles sin fin cuentan introducción + 2 bucles.
- **FM:** 600 fotogramas.
- **Música:** 14400 fotogramas (243 s).

El corte va del primer al último sample por encima de 48 (+10 ms), como en
Metal Slug X. Salida: `filesystem/audio-src/<etiqueta>.wav` y `render.json`.
Las etiquetas son `m`/`f`/`a` + código.

**Resultados de los efectos** (1620 órdenes, 1 min 15 s con 2 procesos a
~10× tiempo real): 1615 `OK` y 5 `ACTIVE_AT_WINDOW_END`, exactamente los
cinco bucles sin fin del juego 7. Ninguna sale muda y ningún hueco tiene
ruido. Comparados con la longitud de su tabla, mediana +9 ms (los 10 ms de
cola) y extremos −191/+99 ms (muestras con cola por debajo del umbral). La
latencia orden→sonido es de 1 ms en 1578 casos.

Dos entradas idénticas de la tabla no dan el mismo render bit a bit: la
fase del remuestreo de MAME a 48 kHz cambia. Desde §6 los efectos ADPCM-A se
reproducen con los datos originales. Estos renders quedan como referencia
(`tools/compare_adpcma_render.py`) y solo se empaquetan los 12 del juego 7
con repetición.

**Bucle de la música (`KOF_TICK_LOG`).** No se mide con espectrogramas. En
cada IRQ del secuenciador (escritura de `FD9B=1` en `19B4`, con un *tap* de
escritura Lua sobre el Z80), el script compara los 11 bloques de canal y el
acumulador de tempo `FD89..FD8C` con todos los pasos anteriores de la misma
canción:

- El primer estado repetido da el bucle exacto: los pasos y sus tiempos
  emulados.
- Si los 11 canales quedan inactivos, la canción ha terminado.

Resultado sobre las 50 canciones (ventana de 243 s):

| Estado | Canciones | Duración empaquetada |
|---|---|---|
| Bucle exacto (`LOOP_POINTS_FROM_SEQUENCER`) | 33 | 3890 s (introducción + un bucle) |
| Termina (`END_FROM_SEQUENCER`) | 11: `21 24 26 2C 2D 2E 2F 49 4B 50 56` | 188 s |
| Sin repetición en 243 s (`LOOP_PENDING`) | 5: `29 51 53 54 55` | 1216 s (ventana entera) |
| Muda | `20` (la orden de silencio) | — |

El estado repetido incluye el acumulador de tempo. En varias canciones, el
primer estado idéntico llega tras más de una vuelta musical: `m35` da
101 s de introducción y 122 s de bucle. Esas vueltas tienen notas iguales,
pero la fase del acumulador cambia (≤ 1 IRQ). Si se ignora esa fase, los
bucles salen más cortos y el paquete más pequeño. Eso sería una decisión del
port y no está tomada.

## 5. Empaquetado y tamaño

**Efectos ADPCM-A: datos originales.** `tools/build_audio_index.py` escribe
`filesystem/audio/vrom.bin`: la unión de los tramos de la V-ROM que usan las
entradas de efecto, 37 tramos y 11 765 504 B. También escribe `index.bin`
con, para cada código, tipo, prioridad, grupo, juego, índice, inicio, fin,
nivel/pan y desplazamiento en `vrom.bin`. Los 12 códigos del juego 7 con repetición o bucle
(`r≠0`) siguen como WAV64 VADPCM renderizados. Su reproducción nativa
necesita la lógica de `0296`/`024D`/`0306`, que aún no está traducida.

**Música y FM: renders de MAME.** `tools/pack_audio.py --check` convierte
con `audioconv64` (`filesystem/audio/<etiqueta>.wav64` + `manifest.json`).
Decisiones del port: VADPCM (formato 1) a 24 kHz, como en Metal Slug X;
mono si el render es mono (L = R) y estéreo la música. Cada paquete se
decodifica con `tools/wav64_vadpcm.py`, el decodificador de referencia que
viene del port de Metal Slug X. Si alguna ventana de 10 ms falla (fallo del
codificador B43), el paquete se guarda en PCM16 (`f65`, `a1D15`). La música
se empaqueta de 0 al fin del primer bucle, y los puntos del bucle van en el
manifiesto.

| Concepto | Valor |
|---|---|
| ADPCM original (V-ROM entera, música y efectos) | 16 777 216 B |
| Efectos ADPCM-A nativos (`vrom.bin`, 1602 entradas) | 11 765 504 B |
| Efectos ADPCM-A del juego 7 con repetición (12 WAV64) | 1 269 764 B |
| Efectos FM (6 WAV64) | 162 538 B |
| Música (49 WAV64 VADPCM estéreo 24 kHz, 5294 s) | **142 969 432 B** |
| Total `filesystem/audio` (con índice y manifiesto) | 156 235 402 B |
| Antes: efectos ADPCM-A como VADPCM (1614 WAV64) | 20 907 496 B |

**La música renderizada no cabe en el cartucho.** 143 MB, a unos
27 KB/s, para 5294 s. 1216 s son de las 5 canciones sin bucle encontrado y
3890 s de introducciones + bucles largos (ver §4). Las opciones posibles son
bucles sin la fase del acumulador, otra tasa o códec, o traducir el
secuenciador y sintetizar FM. Es una decisión de ingeniero jefe, pendiente.

## 6. Reproductor N64 (`src/audio/`)

`kof_audio.c`/`.h` es autocontenido; se juntará con el esqueleto del carril B.
`kof_audio_latch(byte)` recibe cada byte que el 68000 escribiría en
`0x320000`. Lo divide en órdenes con los parámetros del driver y aplica las
reglas de §2:

- tres ranuras ADPCM-A (canales 4, 6 y 8 del mezclador), con la entrada leída de `index.bin`;
- una ranura FM (canal 2);
- la música (canales 0 y 1);
- `03`/`04`/`05`/`06`/`07`/`08`/`09`/`0F`/`14`.

**Decodificador ADPCM-A (`adpcma.c`).** Es la traducción de
`ymfm_adpcm.cpp` de MAME 0.264 (canal ADPCM-A):

- acumulador de 12 bits, 49 pasos, incrementos `{−1,−1,−1,−1,2,5,7,9}`;
- fin cuando la dirección de 20 bits llega a `(fin+1)<<8`;
- salida `((int16)(acc<<4) · mul) >> shift & ~3`, con el nivel total del
  canal y el de la entrada;
- frecuencia nativa 8 MHz/432 = 18 518,5 Hz.

La tabla de pasos se calcula una vez como `delta[paso][nibble]`, con la misma
aritmética. Cada ranura es un `waveform_t` del mezclador de libdragon. Su
`read` lleva por DMA los bytes de `vrom.bin` (con la paridad de dirección
que exige `dma_read`) y los decodifica. El mezclador lo pasa a la
frecuencia de salida, con volumen 0,98 en cada lado según los bits de pan
7/6 (la ganancia de la ruta FM→altavoz del Neo Geo en MAME).

**Prueba bit a bit en el host.** `tools/check_adpcma.py --ymfm
<mame0264>/3rdparty/ymfm/src` compila `ymfm_adpcm.cpp` de MAME 0.264 sin
cambios (`tools/ymfm_check/adpcma_ref.cpp`) y `adpcma.c` para el host. Los
decodifica a los dos con todas las entradas de efecto: **1435 entradas
distintas de 1602, las 1435 idénticas, 24 406 528 muestras**. Con
`tools/compare_adpcma_render.py`, la salida decodificada (×0,98) frente a
los renders de MAME a 48 kHz da una correlación mediana de 0,989 (mínimo
0,919) en 60 códigos. Estos renders pasan por el remuestreo de MAME a 48 kHz, así que no se comparan bit a bit.

**Prueba en ares** (`make -C src/audio`, luego
`tools/test_audio_ares.py src/audio/kof-audio-test.z64`; resultado en
`build/audio-ares/validation.json`; tasa del AI 23 998 Hz):

| Prueba | Resultado |
|---|---|
| Hash FNV de 10 códigos (`1A1E 1C90 1A11 1D28 1B6B 1696 C4 17F7 1A2C 1E5A`) decodificados en el N64 desde `vrom.bin` frente a ymfm | **10/10 idénticos** |
| Coste de decodificación, 1 voz | 0,80 µs por muestra; 14,9 ms por segundo de audio (1,5 % de CPU) |
| Mezclador 1 s, 0 voces | 15,3 ms |
| Mezclador 1 s, 6 voces nativas (5 sonando al final) | 120,0 ms, de ellos 82,4 ms de decodificación (8,2 % de CPU) |
| Política: `03 07`, luego `1A1E 1C90 1A11 1A26 1DAE` | ranuras 0, 1, 2, descartado, 0: igual que el modelo del driver |
| Salida del mezclador `1A1E` (nativo, a la tasa del AI) | correlación 1,0 con ymfm × 0,98; 2954/3072 muestras a ≤ 1 LSB, máx. 8,8 (redondeo del volumen) |

El driver solo usa tres canales ADPCM-A para efectos, así que el caso real
cuesta unos 45 ms por segundo (≈ 4,5 % de CPU). El decodificador es C sin
optimizar. Pasarlo al RSP sería una optimización posterior.

**VADPCM en el RSP de ares.** Los WAV64 VADPCM salen mal en ares con el
decodificador RSP de libdragon:

| Flujo | RSP (`kof-audio-test.z64`) | Decodificador C de libdragon (`kof-audio-test-cref.z64`) |
|---|---|---|
| `a1D12` mono VADPCM | corr. 0,320 | corr. 0,997 (0,995 con MAME) |
| `m24` estéreo VADPCM | corr. 0,483, picos de 32 758 | corr. 0,9997 (0,999 con MAME) |
| `f65` PCM16 | corr. 0,996 (0,99971 con el búfer de salida sin caché, §9.2) | corr. 0,994 |

`make -C src/audio kof-audio-test-cref.z64` compila el mismo test con
`wav64_vadpcm.c` de libdragon y su decodificador C de referencia
(`VADPCM_REFERENCE_DECODER=1`). El fallo está, por tanto, en el
decodificador RSP bajo ares (ares avisa de DMA del RSP «unusual»), no en los
datos. El port de Metal Slug X midió lo mismo (0,524 en VADPCM, 0,992 en
PCM; `INTRO_AUDIO.md`). Falta medirlo en hardware. Los efectos nativos no
usan el RSP.

Repetido con el búfer de salida de la prueba sin caché (antes la CPU
podía leer líneas viejas, §9.2): `a1D12` 0,3215 y `m24` 0,4828 con el
RSP, los mismos valores. El fallo del VADPCM no venía de la prueba.

## 7. Síntesis en el N64: driver Z80 recompilado y YM2610

La música no cabe pre-renderizada (143 MB, §5), así que se sintetiza como
en el original: el driver Z80 de `242-m1` recompilado a C escribe en un
YM2610 traducido de ymfm. Todo se compara con MAME 0.264.

### 7.1 YM2610 en C (`src/audio/ym2610.c`)

Es la traducción de ymfm (MAME 0.264, fidelidad `OPN_FIDELITY_MED`, salida a
reloj/144 = 55 555 Hz) para el YM2610: FM (canales 1, 2, 4 y 5), SSG con su
remuestreo 2:9, ADPCM-A y ADPCM-B. Los atajos son exactos: el SSG en
silencio solo cuenta relojes y los aplica después en forma cerrada, el
ADPCM-B no genera salida con `prev == acc == 0` y el ADPCM-A usa tablas
`delta/next`. No modela los temporizadores ni el CSM del registro `27`.

- Registro de escrituras: `render_sound_commands.lua` con `KOF_YM_LOG=1`
  guarda cada escritura del Z80 en los puertos 04–07 con su tiempo emulado.
  `tools/ym2610_replay.py` la pasa a número de muestra (el mismo redondeo
  que `time_to_buffer_index` de MAME). Después la reproduce con el ymfm sin
  cambios de MAME (`tools/ym2610/ym2610_ref.cpp`) y con `ym2610.c`
  (`tools/ym2610/ym2610_host.c`).
- Host: **idéntico muestra a muestra** en la canción 32 (4 081 282
  muestras) y en una mezcla de efectos FM/SSG y 6 canciones (11 314 575
  muestras, 248 144 de ellas con SSG distinto de cero).
- ares (`kof-ymc-test.z64`, `tools/test_ym_ares.py`): 73/73 segundos
  idénticos al host. CPU por segundo de audio: mediana 1,72 s, máximo
  1,92 s, 0,64 s en silencio. El ymfm de MAME sin cambios
  (`kof-ym-test.z64`) cuesta 3,95 s. Ninguno cabe en la CPU.

### 7.2 FM en el RSP: prototipo (`src/audio/rsp/rsp_fm.S`)

Decisión: el FM pasa al RSP. El overlay ejecuta `output_4op` de
`ym2610.c` para los 4 canales FM y guarda el historial de realimentación
del operador 1. La CPU hace `fm_clock` (fases, envolventes, LFO), ADPCM y
SSG, y le pasa a la RSP un registro de 72 bytes por muestra
(`ym2610_generate_split`):

- una palabra de control por canal (activo, algoritmo, realimentación, pan);
- por operador, la fase `(phase >> 10) & 0x3ff` (bit 15 = envolvente por
  encima de `EG_QUIET`) y `env << 2`.

La RSP devuelve las sumas FM izquierda y derecha. La CPU suma el ADPCM y
recorta.

- Host: `tools/ym2610/fm_split_host.c` es el modelo en C del overlay,
  instrucción a instrucción. Con `ym2610_generate_split` da exactamente la
  misma salida que `ym2610_generate` y que ymfm: canción 32 y la mezcla,
  todas las muestras.
- ares (`kof-ymrsp-test.z64`, bloques de 256 muestras, mismas sumas de
  control que §7.1): **73/73 segundos idénticos**. Tiempo de la RSP por
  segundo de audio (incluye cola y DMA): 0,13 s en silencio, 0,33 s con
  2–3 canales sonando y **0,94 s con los 4 canales** (desde el segundo
  28). La CPU (preparación + ADPCM + SSG) gasta 1,71 s de mediana, casi lo
  mismo que todo `ym2610.c` (1,72 s). **Así no cabe**: la versión escalar
  ocupa la RSP entera.
- Versión vectorial (`src/audio/rsp/rsp_fmv.S`, `kof-ymrspv-test.z64`):
  los 4 canales van en los carriles 0–3 de los vectores.
  - El reparto del algoritmo usa máscaras por carril (tabla `ALGMASK` de
    `ym2610_rsp_tables`), que se recalculan solo cuando cambia la palabra
    de control.
  - Realimentación y `>> 1` con `vmudm` por 0x8000/2^(6+fb); las sumas
    con `vadd` saturado (el `clampi` de C).
  - Los índices de las tablas (espejo del seno, `att & 0xff`) se calculan
    en vectores; la RSP no tiene lectura indexada por carril, así que las
    32 consultas por muestra (seno y potencia) siguen siendo `lhu`
    escalares.
  - Signo y silencio: máscaras `S`/`K` calculadas mientras corren las
    cargas escalares, y `(x ^ S) - S) & K`.

  El modelo C del host (`rsp_sample_vec` en `fm_split_host.c`) da 0
  diferencias en la canción 32 (4 081 282 muestras) y en la mezcla
  (11 314 575). En ares: **73/73 segundos idénticos** a ymfm, y un tiempo
  de RSP **constante, 0,529 s por segundo de audio** (no depende de
  cuántos canales suenan; la escalar daba 0,94 s con 4 canales).
  Desglose medido en ares con variantes de prueba (salida incorrecta, solo
  para medir):
  - DMA, cola y bucle, sin el cuerpo: 0,043 s;
  - cuerpo sin las consultas escalares: 0,415 s;
  - consultas escalares: unos 0,114 s (1 ciclo por instrucción).

  La parte vectorial (~420 ciclos por muestra para ~140 instrucciones de
  vector) está dominada por las dependencias en cadena de cada operador.
  Agrupar las cargas escalares bajó el coste de 0,629 a 0,537 s, y mover
  las máscaras de signo y silencio bajo las cargas lo dejó en 0,529 s.
- Dos muestras a la vez (lanes 0–3 = muestra n, 4–7 = n + 1): el
  operador 1 va primero para n y luego para n + 1 (la realimentación los
  encadena); los operadores 2–4 y la mezcla, para las dos a la vez. Con un
  número impar se calcula una n + 1 de relleno y se conserva el estado de
  realimentación de n. ares: **73/73 idénticos, 0,429 s de RSP por segundo
  de audio**. Con el color del vídeo en 7,2 ms por fotograma (43 %, carril
  B) queda ~0,50 s/s para el audio: cabe.

### 7.2b FM por eventos (modelo del motor FM en el RSP)

Coste en la CPU del camino de §7.2 (`ym2610_generate_split`, ares,
canción 32, `YM_PROFILE=1`, mediana / máx. en s por segundo de audio):
`fm_clock` 0,84 / 0,87, registro 0,78 / 0,81, ADPCM-A 0,37 / 0,96,
ADPCM-B 0,09 / 0,16, SSG 0,13. El trabajo por operador y muestra en la
CPU no cabe: hay que quitarlo entero.

- `ym2610_generate_ev` (CPU) deja en la CPU solo los registros, la caché
  de cada operador (`cache_operator_data`), los latches de key-on y el
  LFO. Emite un evento cuando:
  - corre un `prepare` (escritura o cada 4096 muestras): datos de los 16
    operadores, bit de key-on y control de los 4 canales;
  - cambia `lfo_am`;
  - cambia `lfo_raw_pm` (pasos de fase con PM).

  Los registros que `output_4op` y `op_clock` leen en vivo (`b0`, `b4`,
  `60`, `90`) solo cambian por escritura, y toda escritura pone
  `modified`: van con el `prepare`.
- `ym2610_fmeng_sample` (motor) lleva fases, envolventes, SSG-EG,
  realimentación, `active` y `output_4op`, alimentado solo por esos
  eventos. Es el modelo de lo que pasa a la RSP.
- Host frente a ymfm: 0 diferencias en la canción 32 (4 081 282 muestras,
  eventos en 14 884) y en la mezcla (11 314 575, eventos en 44 803).
- ares (`kof-ymev-test.z64`, el motor también en la CPU para comprobar):
  **73/73 idénticos**. El lado CPU (escrituras + `ym2610_generate_ev`)
  cuesta **0,25 s/s mín., 0,47 mediana, 1,08 máx.**; el motor en C,
  1,29 s/s (es lo que va a la RSP). Desglose del lado CPU (mín. /
  mediana / máx.):

  | parte | s/s |
  |---|---|
  | FM en la CPU (LFO, eventos, `prepare`) | 0,053 / 0,059 / 0,065 |
  | ADPCM-A (con lecturas de la V-ROM) | 0,067 / 0,19 / 0,85 |
  | ADPCM-B | 0,024 / 0,091 / 0,154 |
  | SSG (en esta canción, siempre en silencio) | 0,062 |
  | escrituras y bucle | ~0,08 |

  El máximo del ADPCM-A coincide con los fallos de la caché de la V-ROM
  (11 373 lecturas PI de 256 bytes en ese segundo).
- Recomendación: el **ADPCM-A a la RSP** (6 canales en lanes; la CPU solo
  programa el DMA de la V-ROM a RDRAM por bloques, porque la RSP no lee
  el cartucho). El ADPCM-B (0,09) puede ir también. El SSG (0,06) se queda
  en la CPU.
- Objetivo de la coordinación: ≤0,15 s/s de CPU para todo el audio. Solo
  el Z80 recompilado ya cuesta 0,277 s/s (§7.3); sin bajar el Z80 no se
  llega, aunque todo lo demás vaya a la RSP.
- Motor en la RSP (`src/audio/rsp/rsp_fmeng.S`, `kof-ymrspe-test.z64`):
  un overlay propio que escribe los registros de 72 bytes que lee
  `rsp_fmv.S`. La CPU empaqueta los eventos por bloque (formato en la
  cabecera del `.S`; el bloque se corta antes de llenar los 1024 bytes
  de DMEM).
  - Operadores en el carril `k * 4 + s`. Suma de fase (módulo 2^20: solo
    se leen los bits 10–19, y la fase solo se suma o se pone a 0),
    palabra de fase con el bit de silencio y palabra de envolvente: en
    vectores, los 16 operadores en cada muestra.
  - El reloj de envolvente (cada 3 muestras) y el SSG-EG son escalares y
    recorren solo la lista de operadores vivos. Un operador en release a
    0x3ff sin SSG-EG queda aparcado hasta el siguiente `prepare`.
  - Máscara de salto por operador: tras un reloj sin incremento, los
    relojes con `c & (0x7ff >> rate_shift) != 0` tampoco hacen nada,
    hasta que algo de fuera (`prepare`, SSG-EG, `start_attack`) cambie
    att, el estado o las tasas.
  - `ssg_inv` se pone a 0 en el `prepare` para los operadores sin SSG-EG
    (`op_clock` lo haría antes de que nadie lo lea).

  ares, canción 32: **73/73 idénticos** a ymfm. Tiempos (mín. / mediana /
  máx., s por segundo de audio):

  | versión | motor | motor + salida |
  |---|---|---|
  | escalar | — | 0,93 / 1,63 / 1,66 |
  | escalar, aparcados fuera | — | 0,70 / 1,70 / 1,74 |
  | vectores (fase y palabras) | 0,264 / 0,434 / 0,448 | 0,69 / 0,86 / 0,87 |
  | + grupos intercalados | 0,238 / 0,409 / 0,423 | 0,665 / 0,836 / 0,851 |
  | + lista de vivos, control solo si cambia | 0,141 / 0,379 / 0,395 | 0,568 / 0,806 / 0,823 |
  | + máscara de salto de envolvente | **0,142 / 0,292 / 0,318** | **0,569 / 0,720 / 0,746** |

  La CPU con el motor en la RSP: 0,27 / 0,48 / 0,56 s/s (eventos, ADPCM,
  SSG y escrituras; Z80 aparte). Después, con `ym2610_generate_ev_block`
  (ver abajo): 0,074 / 0,291 / 0,333. La mezcla (efectos FM/SSG y 6 canciones,
  203 s) también da **203/203 idénticos**: RSP 0,57 / 0,61 / 0,76, motor
  0,14 / 0,18 / 0,33, CPU 0,27 / 0,47 / 0,82. Con bloques de 1024 muestras
  en vez de 256 la RSP apenas baja (0,559 mín.): el cambio de overlay no
  pesa.
- **La RSP no cabe todavía**: 0,75 de máximo frente a los ~0,50 libres.
  La salida (`rsp_fmv.S`, 0,43) es ahora la mayor parte. Ideas sin medir:
  - saltar la muestra entera cuando ningún canal está activo (salida 0;
    solo se desplaza la realimentación), que solo ayuda en silencio;
  - juntar motor y salida en un overlay para ahorrar la ida y vuelta de
    los registros por RDRAM (DMEM justa);
  - reducir las 32 consultas escalares de tabla por muestra.

#### 7.2c Bajar el FM en la RSP: estimación y medida

Presupuesto (coordinador, tras bajar la pasada de color a 3,24 ms): ~0,65 s/s
libres para audio en combate. Objetivo: **FM ≤ 0,60 s/s de máximo**. Hoy:
motor 0,14 / 0,29 / 0,32 (mín / mediana / máx), salida `rsp_fmv` 0,43
constante, total 0,57 / 0,72 / 0,75. Hay que quitar **≥ 0,15 s/s del
máximo**, y casi todo debe salir de `rsp_fmv`, que no depende de la carga.

Coste de `rsp_fmv` por par de muestras: 0,429 × 62,5 MHz / 27 778 pares ≈
**965 ciclos**. De ellos, las consultas de tabla son escalares (cuentas
sobre `SINQ`/`POWQ`):

| parte (por par, 4 operadores × 8 carriles) | instr. escalares hoy |
|---|---|
| seno: `lhu` índice, `lhu` tabla, `sh` (3 por carril) | 96 |
| potencia: 2 `lhu`, `lhu` tabla, `srl`, `srlv`, `sh` (6 por carril) | 192 |
| total | 288 (≈ 30 % de los ciclos, más los bloqueos de carga) |

Lo que se puede cambiar, sin aproximar nada (las tablas siguen siendo las de
ymfm):

1. **Recoger con `lsv` en vez de `lhu` + `sh` + `lqv`.** `lsv $vX[e], 0(t)`
   carga una media palabra de la DMEM en un elemento del vector. Si el
   índice que se guarda con `sqv` ya lleva sumada la dirección de la tabla
   (un `vadd` con una constante), cada carril queda en `lhu` índice +
   `lsv`: 2 instrucciones en vez de 3 para el seno, y desaparecen los
   `sqv`/`lqv` de vuelta. Ahorro estimado: ~32 instr./par en el seno.
2. **El desplazamiento de la potencia en vectores.** `pow >> (att >> 8)`
   se hace hoy con `srl` + `srlv` por carril. Con una tabla de 32 entradas
   de 2^(16−s) recogida igual con `lsv` y `vmudl` (sin signo × sin signo
   >> 16), el carril queda en 2 `lhu` + 2 `lsv`: 4 en vez de 6. Para
   s = 0, 2^16 no cabe en 16 bits: ese caso necesita otra forma (por ejemplo
   `vmudn`/`vmadn` con la parte alta), y hay que comprobar que da el mismo
   resultado que `srlv` en las 32 × 256 combinaciones (prueba exhaustiva en
   el host antes de usarlo). Ahorro
   estimado: ~64 instr./par.
3. **Una sola tabla seno + exp no es posible:** entre las dos consultas se
   suma la envolvente (atenuación de 13 bits), y una tabla por atenuación
   completa tendría 8192 entradas (16 KB), más que toda la DMEM (4 KB).
   Tampoco sirve indexar 8 carriles a la vez: la RSP no tiene carga
   indexada por elemento.
4. **Motor y salida en un overlay.** Hoy el motor escribe 4 × 72 bytes de
   registro por grupo de muestras en RDRAM y `rsp_fmv` los vuelve a leer,
   además del cambio de overlay en cada bloque. Juntos ahorran ese DMA y el
   cambio. DMEM: estado del motor 1220 B + estado de la salida 1632 B +
   tablas; no cabe con los búferes actuales sin reducir RECBUF/EVBUF.
   Ahorro estimado: pequeño (0,01–0,03 s/s).
5. **Saltar la muestra sin canales activos** (salida 0): no baja el máximo.

Suma estimada de 1 + 2: ~96 de 288 instrucciones escalares por par, unos
**0,09–0,11 s/s** contando los bloqueos de carga que desaparecen. Con 4,
unos 0,11–0,14 s/s: **0,75 → ~0,61–0,64 de máximo**. Queda al borde de
0,60. El resto tendría que salir del motor (0,32 de máximo): su pasada
escalar de envolventes sobre la lista LIVE en las muestras de reloj de
envolvente. Son cifras estimadas por recuento de instrucciones, no medidas.


**Medido (ares, canción 32, 73/73 idénticos en cada paso):**

| cambio | salida `rsp_fmv` | motor (mín / med / máx) | total máx |
|---|---|---|---|
| antes | 0,429 | 0,142 / 0,292 / 0,318 | 0,746 |
| 1 + 2: lecturas con `lsv`, desplazamiento con `vmudl` (`ym2610_rspv_tables`) | 0,426 | — | — |
| + registros de 16 muestras por DMA en la salida | 0,413 | — | 0,730 |
| + 16 registros por DMA en el motor | 0,413 | 0,139 / 0,290 / 0,316 | 0,727 |
| salida: cadenas más cortas (`vaddc` para la fase, sin `vmrg`) | 0,389 | — | — |
| salida: tabla del seno espejada a 512 entradas (sin el mínimo de la cadena; comprobada en las 1024 fases en el host) | **0,367** | 0,139 / 0,290 / 0,316 | 0,683 |
| motor: bucle de envolventes y `clock_envelope` con los huecos de retardo rellenos (antes `reorder`: un `nop` tras cada carga y salto), ataque sin saltos | 0,367 | 0,136 / 0,215 / 0,237 | 0,604 |
| motor: grupos vectoriales sin la inversión SSG-EG cuando `ANYSSG` = 0 (26 operaciones en vez de 46) | 0,367 | 0,117 / 0,196 / 0,219 | 0,585 |
| motor: registros en dos mitades de 8 con DMA asíncrona | 0,367 | 0,114 / 0,193 / 0,215 | 0,582 |
| salida: suma de los 4 canales en vectores (acumulador: `vmudh`/`vmadh` con selectores `h0`–`h3` y `vsar` alto/medio = la palabra int32) en vez de 16 `lh` + 12 `addu`; KV ya no se recarga en cada par | 0,356–0,358 | 0,114 / 0,193 / 0,215 | **0,571** |

Mezcla de efectos y 6 canciones (203 s, `build/ym/mix`), **203/203
idénticos**: total 0,469 / 0,493 / **0,595** (antes 0,605 y, al
principio, 0,757). La salida es casi constante (0,356–0,359, con 16
operadores siempre); el motor llega a 0,236 en el peor segundo.
**Objetivo ≤ 0,60 cumplido** en la canción 32 (0,571) y en la mezcla
(0,595).

- `ANYSSG` = 0 implica todos los INV a 0: el `prepare` pone `ANYSSG` a 0,
  lo vuelve a sumar por operador y borra INV en los operadores sin SSG-EG;
  solo el SSG-EG lo pone a 1. Ninguna captura usa SSG-EG (registros
  0x90–0x9F siempre a 0 en la mezcla), así que el camino SSG-EG del RSP no
  tiene prueba bit a bit: **pendiente** de una captura que lo use.
- Sondas (salida incorrecta, solo para medir): el mando del motor sin
  trabajo cuesta 0,012 s/s; los grupos vectoriales, unos 113 ciclos por
  muestra; el bucle de envolventes con 16 operadores vivos, ~0,17 s/s
  antes del cambio de los huecos de retardo.
- Probado y descartado: aparcar también los operadores en sostenimiento a
  0x3ff (ninguno lo está en las capturas: mismas cifras); DMA de entrada
  asíncrona en dos mitades en `rsp_fmv` (0,5815 → 0,5817).

- El desplazamiento `power[x] >> s` = `vmudl(power[x] << 3, mul[s])`, con
  mul[s] = 2^(13−s) (0 si s > 13), da lo mismo en las 8192 atenuaciones
  (s = 0 incluido). Prueba exhaustiva en el host del cálculo de `vmudl`
  (u16 × u16 >> 16): todos los productos >> 16 quedan por debajo de
  0x8000, así que no hay saturación. En ares, las 73 s son idénticas.
- **La estimación de arriba falló:** las cargas escalares se emiten en
  paralelo con las instrucciones vectoriales y quedaban ocultas detrás de
  las cadenas de dependencias de cada operador. Prueba en ares (salida
  incorrecta, solo para medir): quitar la etapa del operador 1 de la
  muestra n + 1 (medio vector) ahorra **0,054 s/s, unos 121 ciclos por
  par**. Las 5 etapas (2 medias y 3 completas) son casi todo el coste.
- **Juntar motor y salida en un overlay no cabe:** el código de las dos
  partes (3224 y 3400 bytes de texto con rspq) no entra en los 4 KB de
  IMEM, y los datos (3536 y 3952 bytes) tampoco caben juntos en la DMEM.
  Habría que convertir `OPSTAGE` en subrutina y reducir `EVBUF`.
- **Lo que queda, por medir** (pendiente):
  1. Segmentar `rsp_fmv`: el operador 1 del par siguiente solo depende del
     operador 1 de este par, así que puede ir intercalado con los
     operadores 2 y 3 del par actual. Ocultaría las dos etapas del
     operador 1 (~240 ciclos por par según la prueba): unos
     −0,05/−0,07 s/s. Hace falta duplicar `MASKBUF` y recargar las máscaras
     con `lqv` para liberar registros.
  2. Reloj de envolvente en vectores en el motor: la pasada escalar es como
     mucho 0,177 s/s (máximo − mínimo del motor); en vectores costaría unos
     0,05–0,09. Ahorro de unos −0,08/−0,12.

  Con la suma en vectores, la canción 32 queda en 0,571 y la mezcla en
  0,595, por debajo de 0,60. Los dos puntos siguen siendo el margen
  disponible si el presupuesto baja.

#### 7.2e Presupuesto de la RSP en Pulstar: medida y cambios (lane B)

Medida: un ares propio (copia de `ares-cprof` en `build/ares-rsp`, derivado y fuera de git) con
`ARES_RSPPROF=1`. Imprime en cada campo de VI los ciclos de RSP ocupados por microcódigo. El microcódigo se
identifica por la dirección de RDRAM de la que se cargó la IMEM, que es el `rsp_*_text_start` del ELF. Con
`ARES_RSPPROF_PC` y `ARES_RSPPROF_PC_FIELDS` además reparte esos ciclos por PC. Las líneas KOF LIVE son
idénticas a las del ares sin el parche.

ROM de la medida: `pulstar.z64` con `KOF_REPLAY` de `chain_play_s1` y `KOF_FULL_RATE=1`, es decir, el
intérprete y todas las imágenes. Los resultados están en ms de RSP por fotograma del 68K, en ventanas de 60
fotogramas.

Fase 1 entera (fotogramas 2401-24000, 360 ventanas), antes de los cambios:

| parte | mín. | mediana | máx. |
|---|---|---|---|
| total | 14,20 | 18,48 | 19,29 |
| sonido (fmeng + fmv + mix) | 10,02 | 11,39 | 11,65 |
| `rsp_fmeng` | 1,65 | 1,76 | 1,86 |
| `rsp_fmv` | 5,61 | 5,72 | 5,86 |
| `rsp_mix` | 2,67 | 3,92 | 4,04 |
| imagen (colour + rects + rdpq) | 3,48 | 6,21 | 7,39 |
| bucle de rspq (cambios de overlay, DMA, espera al RDP) | 0,65 | 0,83 | 0,91 |

- El campo de VI más cargado llega a 16,90 ms: hay campos saturados.
- Las esperas de la CPU en esta ROM son de unos 20 µs. No sirven como medida, porque aquí la CPU del intérprete
  tarda unos 350 ms emulados por fotograma.
- s3 y s4 no se pueden medir así en este árbol. La ROM `pulstar-native-check` se queda sin memoria para la caché
  de sprites, porque el código nativo queda residente sin `build/native/ovl`. Quedan pendientes.

Perfil por PC (fotogramas 4020-4200):
- `rsp_fmv`: el 97 % del tiempo está en las cinco etapas de operador.
- `rsp_mix`:
  - paso 1, el reparto por muestra: 0,95 ms;
  - paso 2, la suma y el clamp: 0,89 ms;
  - reloj de ADPCM-A: 1,38 ms;
  - acarreo de ADPCM-B: 0,52 ms.
- `rsp_fmeng`: los grupos vectoriales suman 0,95 ms; las envolventes, 0,03 ms.

Cambios (KOF_FM_CHECK en ares, attract hasta el fotograma 3840: 3 604 409 muestras, 0 distintas en FM, mezcla
y AI en cada uno):

1. **`rsp_fmv` segmentado.** El operador 1 del par siguiente (la cadena de realimentación) se calcula
   intercalado con los operadores 2-4 del par actual.
   - `tools/ym2610/fmv_sched.py` escribe `rsp_fmv_sched.inc`. Intercala las dos listas de instrucciones sin
     cambiar el orden de cada una, con registros y DMEM separados. VCO y VCC quedan bloqueados en cada tramo
     que los usa.
   - El orden lo elige el modelo de la RSP de ares: las esperas de `Pipeline` y los pares de `canDualIssue`.
   - El último par de cada bloque de 16 muestras calcula esa mitad sobre datos que se descartan. El estado de
     realimentación se guarda en FBV y se recupera después.
   - **5,72 → 5,05 ms.**
2. Dos pares a la vez en los operadores 2-4: descartado. Los dos flujos A y el flujo B necesitan más de 32
   registros vectoriales.
3. **`rsp_mix`, paso 2 en vectores.** Las sumas int32 se hacen como mitades alta y baja con vaddc y vadd. El
   clamp y |x| se hacen para 8 muestras a la vez. `tools/ym2610/mix_clamp_check.py` lo comprueba para todas
   las sumas en [-2^20, 2^20) y da 0 distintas. Mezcla en attract: **3,33 → 2,81 ms**.
4. Paso 1 por tramos (los valores de los carriles fundidos solo cuando cambian): descartado. Es más lento:
   total +0,25 ms en attract, por el coste de fundir en cada acarreo de ADPCM-B y en cada reloj.
5. **Reloj de ADPCM-A de los seis canales en vectores.**
   - El escalar solo reparte el nibble, `s_step_inc_a`, `s_steps_a` y la máscara de reset.
   - Con los seis canales en reset solo se escriben ceros.
   - Sin ese atajo era más lento en attract (+0,47 ms en total).
   - Mezcla en attract: **2,81 → 2,06 ms** de mediana, el máximo igual.
   - En partida cuesta lo mismo que antes: 1,39 ms frente a 1,38.
6. `rsp_fmeng`: no se toca. Los grupos vectoriales ya van intercalados de dos en dos, y las envolventes cuestan
   0,03 ms en Pulstar.

Resultado en partida, en ms por fotograma (`chain_play_s1`, fotogramas 2400-4440, misma ROM y mismo ares):

| parte | antes (mín. / med. / máx.) | después |
|---|---|---|
| total | 14,20 / 17,94 / 18,51 | 12,33 / 16,77 / 17,25 |
| sonido | 10,02 / 11,17 / 11,53 | 8,14 / 9,94 / 10,25 |
| `rsp_fmv` | 5,64 / 5,72 / 5,79 | 4,98 / 5,05 / 5,11 |
| `rsp_mix` | 2,68 / 3,67 / 3,97 | 1,43 / 3,22 / 3,36 |
| imagen | 3,48 / 5,91 / 6,20 | 3,45 / 5,90 / 6,22 |

Con todas las imágenes, el máximo (17,25 ms) sigue por encima del campo de 16,9 ms. La estimación del esquema
(sonido en 7,0-8,3 ms) era demasiado optimista. Las etapas de `rsp_fmv` las limitan las cargas escalares de las
tablas, unas 190 instrucciones de la unidad escalar por par, más que las cadenas.

Segunda ronda (objetivo: máximo total ≤ 15,5 ms):

7. **`fmv_sched.py` con recocido simulado** (semilla fija 1, ventana de 24, unos 4,5 min) en vez del voraz con
   intercambios locales: 504 → 474 ciclos por par en el modelo. **En ares no se nota** (5,05 ms antes y
   después): el modelo de `fmv_sched.py` no predice el tiempo real de estas etapas.
8. **`rsp_mix`, acarreo de ADPCM-B:** los dos productos (step·(2(d&7)+1) y step·escala) en la unidad
   vectorial (`vmudn` y `vsar` de las partes baja y media del acumulador) en vez de dos `mult` escalares.
9. **`rsp_mix`, reloj de ADPCM-A:** la parte escalar escribe primero la máscara de reset y salta las
   escrituras de nibble, `inc` y `step` de los canales en reset.

Pruebas:
- `chain_play_s1` entera con `KOF_FM_CHECK` en ares (fotograma 24 060): **22 583 878 muestras, 0 distintas** en
  FM, mezcla y AI.
- WAV de MAME 0.264 de `chain_play_s1` (`run_probe.sh` con `probe_latch.lua`, `-samplerate 55555 -wavwrite`,
  el depurador y las entradas de la captura, hasta el fotograma 24 387) frente a `NATHOST_SND_DUMP` del host
  (`chain_play_s1` EQUAL BY FRAME, 22 888 660 muestras, 0 perdidas): `wav_check.py` **0 distintas**;
  `pulstar_wav_window.py` 0-420 s: 22 888 661 muestras, **0 distintas**, correlación 1,000000 en L y R.

Tiempo, `chain_play_s1` con `KOF_FULL_RATE`, fotogramas 2400-3540 (la pasada nueva se cortó en el 3540 por
tiempo; las dos ROMs, en la misma ventana):

| parte | antes de 7-9 (mín. / med. / máx.) | después |
|---|---|---|
| total | 12,33 / 15,23 / 16,95 | 12,33 / 15,15 / 16,66 |
| sonido | 8,14 / 9,42 / 10,13 | 8,19 / 9,19 / 9,84 |
| `rsp_fmv` | 4,98 / 5,04 / 5,11 | 4,98 / 5,05 / 5,08 |
| `rsp_mix` | 1,43 / 2,63 / 3,32 | 1,43 / 2,44 / 3,04 |
| imagen | 3,45 / 5,45 / 6,01 | 3,45 / 5,46 / 6,01 |

El máximo baja 0,29 ms, todo de `rsp_mix`. **El objetivo de 15,5 ms no se alcanza con el sonido**: faltan unos
1,2 ms en esta ventana.

s3 y s4: `pulstar-native-check` no sirve para ellas. Compara desde el encendido, y estas capturas empiezan en
el fotograma 41 391 (s3) y 67 541 (s4): la primera lectura de E/S ya difiere en el fotograma 76. Se miden con
`KOF_REPLAY` de las entradas de `chain_game_s4` (las de s3 son su principio), `KOF_FULL_RATE` y el código
nativo de `build/native` del carril A.
Resultado (ms por fotograma, ventanas de 60):

| parte | s3 (41 391-67 541) mín. / med. / máx. | s4 (67 541-89 746) |
|---|---|---|
| total | 12,68 / 16,59 / 17,94 | 12,88 / 15,27 / 17,77 |
| sonido | 8,14 / 9,74 / 10,49 | 8,12 / 8,89 / 10,49 |
| `rsp_fmv` | 4,93 / 5,05 / 5,18 | 4,95 / 5,05 / 5,17 |
| `rsp_mix` | 1,41 / 2,97 / 3,10 | 1,42 / 1,92 / 3,07 |
| imagen | 3,71 / 6,09 / 7,42 | 3,74 / 5,63 / 7,03 |
| campo de VI más cargado | 16,89 | 16,89 |

Las ventanas más cargadas (s3 en el 54 900: 17,94 ms con 7,31 de imagen; s4 en el 83 820: 17,76 ms con 7,03)
superan el objetivo de 15,5 ms en unos 2,4 ms. La imagen sube hasta 1,4 ms por encima de `chain_play_s1`.

### 7.2d Lado de eventos por bloques (`ym2610_generate_ev_block`)

Entre dos escrituras el chip avanza por partes, sobre todo el tramo de
muestras. Cada parte es exacta frente al camino muestra a muestra:
`tools/ym2610/ev_block_host.c` compara las salidas, los eventos y el
estado final en la canción 32 y la mezcla, con bloques de longitud
aleatoria y cortes por búfer lleno. `ym2610_host` sigue idéntico al
`ref.bin` de MAME.
- **FM**: eventos muestra a muestra; una llamada empaqueta y corta el
  bloque. Con el LFO apagado y nada modificado no hay evento hasta el
  `prepare` de 4096 muestras: los contadores avanzan en forma cerrada.
  `env_counter` recorre 0, 1, 2 en los bits bajos; probado en 20 000
  casos con el desbordamiento de 2³². kof98 nunca escribe el registro
  0x22.
- **ADPCM-A**: canal por canal sobre el bloque (los canales solo
  comparten los bits de EOS, que se combinan con OR).
  - Cada reloj suma el valor del canal a una suma por reloj; hay una suma
    por clase de panorama (izquierda, derecha, ambos). Cada muestra se
    escribe una vez desde las sumas.
  - Un byte da dos relojes (nibble alto y bajo). `a_tab[16·paso + dato]`
    junta `a_delta` y `16·a_next` en una sola lectura.
  - Los bytes llegan por `ym2610_set_read_line` (opcional): una llamada
    por línea de 256 bytes de la V-ROM, en vez de una por byte. Sin ella,
    `read()` byte a byte.
  - Volumen, desplazamiento y panorama se calculan una vez por bloque.
- **ADPCM-B**: si no suena, una salida constante. Si suena, el estado va
  en locales. El reloj completo, cuando la posición pasa de 0x10000,
  corre en línea si usa la memoria externa y no está en la dirección de
  fin ni en la de límite. Los pasos son los de `adpcmb_clock`; el paso es
  siempre positivo, así que /8 y /64 son desplazamientos. Cualquier otro
  reloj va por `adpcmb_clock`, con la misma línea de V-ROM.
- **SSG**:
  - en silencio solo se cuentan relojes;
  - si suena, los relojes entre reinicios de contador dan la misma
    salida: se calcula una vez por tramo;
  - el ruido (los tres canales lo tienen apagado) y la envolvente (ningún
    canal la usa, o está fija en 32) son perezosos: sus relojes se
    aplican en forma cerrada en la siguiente escritura al SSG;
  - el LFSR del ruido avanza k pasos con potencias de su matriz en GF(2).
    Es maximal (periodo 131 071, comprobado iterando) y se probaron 3000
    saltos frente a paso a paso;
  - las muestras cuyos relojes (5 y 4, alternos) caen todos antes del
    siguiente reinicio se escriben de una vez: los pesos suman 9 en ambas;
  - con ruido y envolvente perezosos a la vez, cada canal es una onda
    cuadrada de amplitud fija. Se suma canal por canal con los pesos de
    `ssg_resample_2_9` (`ssg_tone_block`).

ares, `kof-ymrspe-test`, s por segundo de audio (mín. / mediana / máx.):

| | mezcla (203/203 idénticos) | canción 32 (73/73) |
|---|---|---|
| antes | 0,298 / 0,508 / 0,850 | 0,30 / 0,53 / 0,586 |
| bloques + SSG por tramos | 0,146 / 0,374 / 0,834 | |
| + ruido / envolvente perezosos, salto del LFSR | 0,139 / 0,337 / 0,572 | |
| + ADPCM-A juntos | 0,141 / 0,317 / 0,482 | 0,141 / 0,372 / 0,401 |
| + ADPCM-B por bloque | 0,141 / 0,307 / 0,464 | |
| + FM en forma cerrada | 0,074 / 0,250 / 0,424 | 0,074 / 0,291 / 0,333 |
| + ADPCM-A por canal con lector de línea, SSG por muestras enteras y por canal | 0,079 / 0,173 / 0,284 | 0,079 / 0,211 / **0,240** |
| + reloj ADPCM-B en línea | **0,081 / 0,173 / 0,260** | |

Por partes, con el perfilado (`YM_PROFILE=1`, que añade algo), en s/s:

| Parte | Antes (máx.) | Ahora (máx.) |
|---|---|---|
| ADPCM-A | 0,24 | 0,135 (segundo 92) |
| ADPCM-B | 0,125 | 0,068 (segundo 174) |
| SSG | 0,224 (segundos 13–14) | 0,09 |

- Sin perfilado, el máximo de la mezcla es el segundo 174: ADPCM-A +
  ADPCM-B sonando a la vez, más FM.
- Probado en ares y descartado (más lento o igual), sin perfilado:
  - ADPCM-B con la interpolación incremental en 64 bits: máximo 0,299;
  - ADPCM-A por tramos de bytes sin pruebas de fin ni de línea por byte:
    0,261.
- Experimentos de tiempo, no exactos y no guardados: ADPCM-A sin calcular
  el valor baja solo un 10 %, y sin la suma por reloj un 3 %. Los ~100
  ciclos de ares por reloj de canal (unas 30 instrucciones MIPS) no salen
  de esas partes; falta ver de dónde.

### 7.3 Driver Z80 recompilado (`src/z80/`, `tools/recompz80.py`)

Se usa el mismo método que el 68000 del carril A (`docs/CPU.md`).

- **Núcleo.** `tools/z80_core_from_mame.py` pasa a C, de forma mecánica,
  el núcleo Z80 de MAME 0.264 (`z80.cpp`): auxiliares de memoria y ciclos
  (`T()` por acceso), tablas de flags y los 1536 cuerpos `OP(prefijo,xx)`.
  Resultado: `src/z80/z80_core.h`, código de MAME, licencia BSD-3. Solo
  cambia la sintaxis: `PAIR&` pasa a `PAIR*`, los callbacks no hacen nada y
  la memoria y la E/S pasan por cuatro funciones.
  `src/z80/z80_rt.h` añade lo que `execute_run` hace entre instrucciones:
  presupuesto de ciclos, `check_interrupts`/`take_interrupt` (IM 1 en el
  Neo Geo) y HALT.
- **Decodificador.** `tools/z80.py` da la misma longitud que el
  desensamblador de MAME en las 22 297 instrucciones del barrido lineal.
  No se comparan las 178 combinaciones de prefijo indefinidas, que MAME
  muestra como `db`.
- **Mapa de código.** Descenso recursivo desde 0x0000, 0x0038 y 0x0066,
  más los PC de las trazas de MAME, que dan los destinos de `JP (HL)`.
  `tools/z80_cover.py` reproduce en MAME las 1670 órdenes del catálogo con
  la traza del Z80 pasando por un FIFO: 3074 PC distintos. Resultado:
  4089 instrucciones (7897 bytes). Un PC no traducido llama a
  `z80_fault()`; nada se supone.
- **Recompilador.** Una etiqueta por instrucción, que llama directamente
  al cuerpo de MAME de su código de operación (no hay decodificación ni
  despacho). Los saltos directos van a su etiqueta; los indirectos pasan
  por un `switch` sobre el PC.
- **Banco de pruebas** (`tools/z80bench/z80_bench.c`,
  `tools/test_z80_recomp.py`, trazas de `tools/mame/run_trace_z80.sh`).
  Parte de una instantánea de MAME y compara antes de cada instrucción:
  - todos los registros, R, I, IM, IFF1/2, HALT y `totalcycles`, con la
    traza del depurador de MAME;
  - las lecturas de E/S salen del registro de MAME, en orden;
  - cada escritura de E/S debe coincidir en orden, puerto y dato, y su
    tiempo emulado debe ser ciclos × 250 000 000 000 as más una constante;
  - al final, los registros y la vista de 64 KB deben ser los de MAME.

  Ventanas: attract, fotogramas 545–605 (arranque de la canción 21), y
  4170–4290 (efectos `71`, reinicio `03 01 07` y música `20`), con 338
  IRQ del temporizador y 4 NMI. **1 331 914 instrucciones, todas
  idénticas.**
- **Salto exacto del bucle de espera.** El 77 % de las instrucciones son el
  bucle de espera 0x012B–0x0144, que solo incrementa `FDCA` mientras
  `FDDB == FDDC` y `FD66 == FD67`. `Z80_IDLE_SKIP` mide una vuelta (ciclos
  y R). Si no hubo interrupción, aplica k vueltas más en forma cerrada,
  dejando el presupuesto positivo. El banco en modo de reproducción
  (`-DBENCH_REPLAY`) funciona como un planificador: ejecuta hasta cada
  evento de interrupción con el salto activo. Las dos ventanas son idénticas
  a MAME en E/S, tiempos de escritura, ciclos de los eventos y estado final.
- **N64** (`kof-z80-test.z64`, `src/z80/test/z80_cost.c`,
  `tools/test_z80_ares.py`). Reproduce la ventana 2 (2,03 s) y da PASS en
  ares: estado final, 3503 escrituras, 853 lecturas y 343 interrupciones
  en su ciclo exacto. CPU por segundo emulado: **0,277 s** con el salto y el mapa completo
  de cobertura (0,286 s con el mapa de las dos ventanas; 0,609 s sin el
  salto; 0,283 s con `-Os`). Es demasiado
  para el presupuesto. El código es grande: unos 560 KB, unas
  34 instrucciones MIPS por instrucción Z80. Sacar de línea los cuerpos
  (`Z80_OP_ATTR`) no lo mejora (0,309 s). Falta el perfil en hardware o en
  ares y optimizar (constantes de operando, estado en registros, despacho
  del secuenciador).
- **Optimización (carril A: comprobaciones por bloque, flags vivos, lecturas
  constantes).** Todo con PASS en el banco de trazas (camino exacto,
  instrucción a instrucción), en el de reproducción (eventos en su ciclo,
  E/S, estado final) y en ares:

  | paso | s/s |
  |---|---|
  | base (una etiqueta por instrucción) | 0,283 |
  | tramos rectos rápidos (sin `Z80_END` entre instrucciones; solo si el presupuesto supera 32 ciclos por instrucción) + lecturas de código directas de la ROM | 0,188 |
  | `rop()` en línea con PC conocido + encadenar tramos que acaban en salto | 0,150 |
  | copia rápida de saltos sueltos + encadenar al caer al siguiente tramo | 0,142 |
  | quitar actualizaciones muertas de Q/qtemp (vivacidad hacia atrás) y sumar las de R; ROM fija como tabla constante del archivo generado (los operandos se pliegan) e inline completo | **0,114** |

  Encadenar es exacto porque la prueba de interrupción era falsa al entrar
  en el tramo y nada dentro la cambia: EI/DI/HALT/LD A,I/LD A,R y RETN/RETI
  acaban el tramo con el `Z80_END` normal, y las líneas solo cambian entre
  llamadas a `z80_exec()`. Lo que manda es el tamaño de código que se
  recorre (caché de instrucciones de 16 KB): llevar en línea `z80_read`
  entero (1,27 MB de código) da 0,135, y solo la RAM, 0,126; las dos se
  descartan. Faltan 0,034 s/s hasta 0,08.
- **Camino exacto por tipo de instrucción** (`tools/recompz80.py`,
  por defecto; `RECOMPZ80_EXACT=labels` da el anterior). El camino de una
  instrucción cada vez ya no son 4089 etiquetas: lee el PC y salta, con un
  `switch`, a uno de los 261 tipos de instrucción del mapa (búsquedas `m1`
  + cuerpo de MAME, las mismas sentencias). El tipo sale de una tabla
  generada `z80_kind` (u16, 20 KB). Detalles exactos:
  - tras EI, DI, HALT y LD A,I/R, la instrucción siguiente también va por
    el camino exacto. En el camino de etiquetas se caía en la etiqueta
    siguiente; un tramo rápido no puede empezar donde la prueba de
    interrupción era falsa solo por la sombra de EI. El bucle cerrado de
    la ventana 1 lo detectó (IRQ no tomada tras 0x14F1);
  - `z80_exec()` borra la marca del bucle de espera al entrar: una vuelta
    medida entre dos llamadas mezclaría dos presupuestos.

  Ventanas tr1/tr2 (traza instrucción a instrucción), reproducción y bucle
  Z80 + YM: **PASS**. En ares, PASS: `z80_exec` pasa de 1 011 KB a
  **291 KB** y el coste de 0,1121 a **0,1037 s/s** (menos código recorrido).
- **Banderas SZHVC calculadas** (`tools/z80_core_from_mame.py`): las tablas
  `SZHVC_add`/`SZHVC_sub` (256 KB) se sustituyen por `SZHVC_ADD(i)` /
  `SZHVC_SUB(i)`. Son las sentencias del bucle de MAME que construye la
  tabla, aplicadas a esa entrada (`-DZ80_SZHVC_TABLES` deja las tablas).
  Probado en el host con las 2 × 131 072 entradas: 0 distintas. Coste en
  ares: +0,009 s/s con el camino de etiquetas.
- **m1 desde el cartucho** (`Z80_M1_CACHE`, por defecto 32 líneas de
  256 bytes, asociativa de 4 vías, LRU, `dma_read` de `z80/m1.bin`). Las
  ventanas de banco leen de la caché; la ROM fija sale de la copia
  constante del código generado. Desaparece el `m1` de 256 KB. En ares, en
  la ventana 2: PASS, **5 fallos** en 2,03 s y 0,1037 → **0,1193 s/s**.
  Probado y descartado: un `z80_read` fuera de línea, o con una copia de
  32 KB de la ROM fija para los datos (más código en `z80_exec`: 326–411
  KB, 0,122–0,125 s/s).
- **Contabilidad de ciclos.** Con el presupuesto `m_icount` en un registro
  (`Z80_ICOUNT_REG`, `$23`), cada `T()` es una sola instrucción: 0,1135 →
  0,1121 s/s, dentro del ruido de colocación del código. Sumar los ciclos
  por tramo ahorraría como mucho eso, así que no se hace. Lo que pesa es el
  código recorrido por instrucción. El siguiente paso es quitar la copia
  exacta de las instrucciones que siempre van por el camino rápido.

### 7.4 Temporizadores del YM2610 y bucle Z80 + YM

- **Modelo** (`src/audio/ym2610.c`). Traducción de ymfm:
  - `update_timer`, `engine_timer_expired` (con el CSM: tecla del canal 2),
    `engine_mode_write` (registro 27, con el ajuste de `total_clocks & 15`
    del temporizador B), `check_interrupts`;
  - `read_status` (sin ocupado: el YM2610 de ymfm no lo usa) y
    `read_status_hi`;
  - el registro 1C de banderas EOS y su seguimiento en
    `clock_fm_and_adpcm`.

  Del pegamento de MAME (`ym_generic_device`): los temporizadores se
  programan en ciclos de entrada (8 MHz), y la comprobación de IRQ se hace
  en el momento cuando no hay CPU ejecutando (callback de temporizador o
  escritura sincronizada). El llamador mantiene `y->now` y genera las
  muestras debidas antes de cada acceso, como `update_streams()`.
  `ym2610_samples_due` reproduce el redondeo del stream de MAME: 55555 Hz
  (división entera), `HZ_TO_ATTOSECONDS`, índice que vuelve a 0 en cada
  segundo y se redondea hacia arriba. La salida de audio no cambia: m32 y
  mezcla siguen idénticos, también por los caminos de reparto y eventos.
- **Captura desde el encendido** (`tools/mame/capture_z80_io.lua`,
  `run_capture_z80_io.sh`): cada acceso de E/S del Z80 con su tiempo
  durante 72 s (69 036 accesos), con las mismas opciones que las trazas.
  Dentro de las dos ventanas coincide línea a línea con su registro.
- **Lecturas de estado** (`tools/ym2610/ym_io_check.c`): el modelo frente a
  las 22 402 lecturas de los puertos 4 y 6 de la captura (banderas de
  temporizador A/B, 105 lecturas con EOS distinto de 0): **0 distintas**.
- **Bucle cerrado** (`z80_bench.c -DBENCH_REPLAY -DBENCH_LOOP`):
  - El YM llega al inicio de la ventana desde la captura del encendido
    (escrituras en su tiempo y temporizadores entre medias).
  - Después, el Z80 lee el YM del modelo y le escribe en su tiempo. La
    línea IRQ es la del modelo.
  - Un temporizador que vence en T se toma antes de la primera instrucción
    que empieza en el ciclo floor(T) o después: MAME ejecuta el Z80 hasta
    el temporizador y lo dispara entre porciones de tiempo.
  - De la captura solo sale el lado del 68000: las lecturas del latch
    (puerto 00) y las NMI. Las lecturas de banco devuelven 0, como
    `audio_cpu_bank_select_r`.

  Resultados en las dos ventanas:
  - **170 y 342 interrupciones en el mismo ciclo** que la traza de MAME;
  - **338 y 849 lecturas del YM idénticas**;
  - todas las escrituras (YM y la respuesta al 68000 en el puerto 0C)
    idénticas en orden, valor y tiempo;
  - estado final y vista de 64 KB idénticos.

  El audio es el de ymfm porque el YM recibe las mismas escrituras en los
  mismos tiempos (§7.1).

### 7.5 Lado de sonido completo (`src/audio/snd_cpu.c`) y BIOS sm1

- **Interfaz** (`src/audio/snd_cpu.h`), para el intercalador 68000 ↔ Z80
  del carril A: `snd_init`, `snd_run_until`, `snd_next_event`,
  `snd_latch_write`, `snd_reply`, `snd_samples`. Desde el encendido:
  `snd_set_bios` (sm1), `snd_set_cart_audio` (bit 5 del latch de sistema,
  0x3A001B / 0x3A000B) y `snd_reset` (reset de máquina: Z80
  `device_reset`, `ym2610_reset` = `reset()` de ymfm sin el constructor,
  bandera «escrito» del latch y habilitación de NMI a 0, sm1 otra vez;
  bancos, RAM y valores de latch se conservan, como en MAME).
- **Planificación**, como el planificador de MAME:
  - tras cada tramo se vuelven a mirar los temporizadores del YM (el Z80
    puede haberlos parado o recargado);
  - una escritura al YM que arranca un temporizador que vence dentro del
    tramo quita el resto del presupuesto (`synchronize()` aborta la
    porción de tiempo), y por eso un OUT cierra el recorrido rápido;
  - un `z80_exec()` que empieza justo tras EI / LD A,I / LD A,R ejecuta su
    primera instrucción por el camino exacto (la sombra de EI cruza la
    llamada).
- **sm1**: la BIOS euro deja sm1 en 0x0000–0x7FFF desde el encendido. El
  cambio de ranura sigue este protocolo:
  1. el 68000 envía la orden 01;
  2. el Z80 escribe `JP $FFFD` en RAM, responde 01 y se queda en ese
     bucle;
  3. el 68000 conmuta la ROM (1, 0, 0, 1 en el bit 5) y envía 03;
  4. la NMI entra en m1@0066.

  Con NVRAM nueva, la BIOS lo hace en el fotograma 276. Hacia el 289 el
  watchdog reinicia la máquina (se vuelve a sm1) y la BIOS lo repite en el
  527–530. Desde ahí queda m1.
  - Recompilado: `recompz80.py --name z80b` (3918 instrucciones).
  - El código en RAM corre por `z80_run_ram` (el `EXEC(op, rop())` de MAME).
- **Traza desde el encendido** (`run_trace_z80.sh ROMS DIR -1 560`):
  - un punto de ruptura de un solo uso en la primera instrucción del Z80
    hace que `tracelog` siga al Z80;
  - `z80sys.log` registra las escrituras del bit 5 y los resets;
  - `tools/z80_boot_split.py` reparte los PC de la traza entre sm1 y m1.
- **Resultados**:
  - Banco de traza (`test_z80_recomp.py ... --bios sm1 --boot DIR`):
    4 337 510 instrucciones, 6 cambios de ROM y 1 reset, **PASS**;
    tr1/tr2 PASS.
  - Bucle cerrado desde el encendido (`snd_loop --bios`, pasos de 0, 997 y
    13 ciclos): 9 escrituras de latch, **696/696 interrupciones**,
    1377 lecturas del YM y **6620/6620 accesos de E/S** idénticos, estado
    final y vista de 64 KB idénticos: **PASS**. Las ventanas tr1/tr2 dan
    PASS con `snd_loop` en los mismos tres pasos.
  - N64 (`kof-z80-test`): PASS, 0,122 s/s (antes 0,119; los OUT cortan
    recorridos) y ELF de 555 KB (antes 548).
- `z80_bench -DBENCH_LOOP` conserva la planificación anterior, válida en
  tr1/tr2. `snd_cpu` es la de referencia.
- **Para el planificador del carril A** (aaf5bee):
  - `snd_run_slice(ciclo)`: un tramo de `execute_run` sin partir en los
    temporizadores del YM;
  - `snd_next_timer_clock()`: la expiración exacta en el reloj de entrada
    de 8 MHz (impar = medio ciclo Z80 más tarde);
  - `snd_fire_timer()` y `snd_reply_cycle()`.

  `out ($0C)` y la escritura al registro de modo 0x27 abortan siempre el
  tramo tras la instrucción, como `synchronize()` en MAME
  (`budget -= icount; icount = 0`). Con su intercalador
  (`tools/recomp/hwsnd.c`, lane-a), chain_pv, chain_pv_cmb y chain_live
  dan IDENTICAL.
- **Código sin traducir** (abdba23): un PC de la ROM fuera del mapa corre
  por el núcleo de MAME (`EXEC(op, rop())`, como el bucle en RAM) y se
  cuenta en `snd_untranslated()`. `Z80_UNTRANSLATED_FAULT` lo hace fallo,
  y el banco de trazas lo usa. Prueba: m1 generado solo con tr1 corriendo
  la ventana tr2: 43 instrucciones por el núcleo, PASS. El carril A vio
  PCs sin traducir en combate (1079) y en el attract largo (1082).
- **Cobertura del m1 recompilado** (192047f): semillas de PCs del Z80
  trazado en MAME con `tools/run_trace_z80_pcs.sh` (`trace_pcs.lua` con
  `KOF_TRACE_CPU=audiocpu`, desde el cuadro 600, tras el último cambio a
  m1 del arranque), más el catálogo de órdenes (`build/z80/cover`):
  - attract largo, cuadros 600-6000: 3277 PCs;
  - combate con `tools/inputs_combat.py`, cuadros 600-9000: 3264 PCs.

  Son 1086 PCs nuevos, con 1079 y 1082. m1 pasa de 4124 a 4364
  instrucciones (`snd_cpu.o` en el N64: 678 748 → 706 924).

  Instrucciones por el núcleo de MAME, antes → ahora: chain_pv 0 → 0,
  chain_pv_cmb 167 → 0, chain_live 2098 → 0; tr1, tr2 y el encendido 0.
  Las tres chain dan IDENTICAL con `hwsnd.c` del carril A sobre este
  `snd_cpu` (sm1 interpretado), compilado aparte en `build/achk`.
- **Generación de muestras como MAME** (393bbd4): MAME pone al día el
  stream del YM solo en cada acceso al YM y en la actualización periódica
  del gestor de sonido (50 Hz desde t = 0: cada 160 000 relojes de
  entrada), nunca en un reset de máquina. `snd_samples` y `snd_reset`
  generan hasta el último de esos puntos. Así, las muestras que MAME
  genera con el chip ya reseteado salen también del chip reseteado.
- **Audio del arranque frente a MAME** (`tools/ym2610/wav_check.py`):
  - MAME con `-samplerate 55555 -wavwrite` y NVRAM nueva, 12 s. A
    55 555 Hz no hay remuestreador (`optimize_resampler`). La mezcla es
    `put_int` (× 2⁻¹⁵), ganancias de ruta 0,28 (SSG) y 0,98 (FM) en float,
    `s16(x × 32767.0)` (sound.cpp, disound.cpp, neogeo.cpp).
  - El modelo es `snd_loop --bios` con `SND_LOOP_DUMP`, paso de 997
    ciclos.
  - **Índice de la WAV** (`tools/ym2610/mame_wav_index.py`, de sound.cpp):
    - la actualización de 50 Hz mezcla `periodo / HZ_TO_ATTOSECONDS(55555)`
      muestras. Ese periodo se trunca: 18 000 180 001 800 as;
    - la vista del altavoz empieza en `time_to_buffer_index(m_last_update)`
      con el periodo de `stream_buffer`, que se redondea hacia arriba:
      18 000 180 001 801 as;
    - por eso la segunda actualización (20 ms) empieza en la muestra 1110
      en vez de la 1111, y la WAV repite la 1110.

    Desde ahí, la muestra j de la WAV es la j − 1 del stream. La
    simulación de esa aritmética da ese único salto en los 73 s, sin
    deriva. `wav_check.py` compara con ese índice, sin desfase a mano.
  - Resultado, **0 muestras distintas**:
    - encendido a 9,48 s, con el reset del watchdog (4,9 s) dentro:
      526 477 muestras;
    - canción 32 (`render_sound_commands.lua`, el plan de `build/ym/m32`
      a 55 555 Hz; registro de escrituras idéntico al de la captura
      anterior): `ref.bin`, ymfm sin cambios, contra 4 081 070 muestras
      (73 s, 3,5 M distintas de 0).

    La síntesis y la mezcla son bit a bit las de MAME. En el reset el YM
    está en silencio: no comprueba qué pasa con las muestras
    pendientes cuando suena.
  - **Pendiente:**
    - Comprobar un reset con el YM sonando: no hay captura de eso.

### 7.6 Coste del Z80 dentro de `kof98` (tramos del planificador)

- **Causa.** El planificador del carril A corta los tramos en el
  temporizador de línea (768 ciclos del 68000, unos 256 del Z80): unos 540
  tramos por fotograma, de 180 ciclos de media. Con tramos así:
  - el salto del bucle de espera (§7.3) no se aplicaba nunca, porque la
    vuelta (117 ciclos) se medía dentro de una sola llamada;
  - casi ningún tramo rápido se podía usar, porque exigían 32 ciclos por
    instrucción de presupuesto.

  Se ejecutan 3,3 veces más instrucciones Z80 que con tramos largos: en tr2,
  702 989 frente a 211 212.
- **Reproducción en el N64.** `kof-z80-test` acepta `-DZ80_STEP=N`, que
  reproduce la ventana 2 en tramos de N ciclos, como `kof98`. Con 180:
  **0,767 s/s**, unos 13 ms por fotograma, del orden de los 17 ms medidos
  en `kof98`.
- **Cambios** (d5541f6, exactos):
  - **Umbral de los tramos rápidos.** Es la suma de los ciclos máximos de
    sus instrucciones salvo la última, en lugar de 32 por instrucción.
    - Los máximos se miden con el propio código Z80 de MAME
      (`tools/z80bench/z80_maxcyc.c`, llamado por `recompz80.py`): cada
      instrucción de la ROM se ejecuta con todo lo que decide una rama
      dentro de ella (F completo; B y C en 0, 1 y 2; A igual o distinto
      de (HL)).
    - Por ejemplo, la cabeza del bucle de espera pasa de 224 a 64.
  - **Vuelta del bucle de espera en ciclos absolutos**
    (`Z80_IDLE_NOW` / `Z80_IDLE_ENTRY` en `z80_rt.h`; `snd_cpu.c` las
    define con `cyc_base`). Una vuelta que cruza tramos cuenta.
    - Las k vueltas saltadas siguen dentro de la llamada actual.
    - Entre llamadas nadie toca la RAM del Z80, y una interrupción tomada
      cambia `z80_ints`.
    - La marca se olvida en `snd_init`, `snd_reset`, el cambio de ROM y
      `snd_test_start`.
- **Resultado:**

  | ares, ventana 2 | antes | ahora |
  |---|---|---|
  | tramos de 180 ciclos | 0,767 s/s | **0,532 s/s** |
  | sin tramos | 0,122 s/s | 0,121 s/s |

- **Pruebas:** todo sale igual que antes.
  - Banco de trazas: PASS.
  - Bucles cerrados tr1/tr2 con pasos de 0, 997, 13, 180, 256 y 61: PASS.
  - Encendido con pasos de 0, 997, 13 y 180: PASS.
  - `hwchain_snd` privado: `chain_pv` y `chain_pv_cmb` IDÉNTICAS; en
    `chain_live`, 1533/1533 respuestas.
- **Lo que queda está en el planificador.** Con tramos de 180 ciclos,
  cada tramo ejecuta al menos una vuelta del bucle, que es más larga que
  medio tramo. Sin tramos el coste es 0,121 s/s.
  - Entre dos interacciones con el 68000 (latch y NMI, lectura de la
    respuesta, reset, cambio de ROM, temporizador del YM, fin de
    fotograma), el resultado del Z80 no depende de dónde se corten sus
    tramos: las líneas de interrupción no cambian.
  - El carril A podría correr el Z80 solo hasta la siguiente interacción.
  - Hay que comprobar con el planificador de MAME que el aborto de tramo
    del Z80 (escritura al YM que arranca un temporizador) no cambie los
    tramos del 68000.

- **Para el Z80 en tramos largos del carril A** (da9866e):
  - `snd_abort_start()` da el ciclo de inicio de la instrucción que abortó
    la última ejecución, sea `out ($0C)` o la escritura al 0x27 del YM.
  - El código generado lo apunta antes de los fetches de cada instrucción
    que escribe E/S (`Z80_OUT_START`), y `z80_run_ram` lo hace en toda
    instrucción.
  - Prueba (`SND_LOOP_ABORTS` y `tools/z80bench/abort_start_check.py`):
    iguales a los ciclos de inicio de la traza de MAME en tr1 (171/171) y
    tr2 (342/342), con pasos de 0, 13, 180 y 997.

### 7.7 Coste del sonido dentro de `kof98.z64` (YM2610, V-ROM, FM, AI)

El carril B medía en `kof98` 14-20 ms por fotograma para el YM2610 en la CPU
con el FM en la RSP, cuando el lado de eventos aislado (`kof-ymrspe-test`)
cuesta 0,17-0,26 s/s (unos 3-4,4 ms por fotograma).

- **Medida.** Es `kof98.z64` en ares, sin entradas, desde el encendido.
  - La línea `KOF SOUND` sale cada 60 fotogramas, en µs por fotograma:
    - `z80+ym`: tramos del Z80 con sus muestras;
    - `ym`: el generador del YM;
    - `fm_wait`: espera a la RSP;
    - `vrom`: tiempo de los fallos de la V-ROM.
  - También da por fotograma muestras, fallos y líneas de V-ROM, tramos y
    ciclos del Z80, y tramos del YM.
  - `KOF SOUND feed` reparte `audio_feed` en tres partes:
    - `fm_poll`: completar los lotes FM y pasar a pares del AI;
    - `convert`: copiar al búfer;
    - `ai`: entregarlo al AI.
  - Con `ym2610.c` compilado con `-DYM2610_PROFILE`, `KOF SOUND ym_parts`
    da FM, ADPCM-A, ADPCM-B y SSG.
- **Ojo con la build.** Si se copian objetos de otro worktree, hay que
  recompilar `build/cpu/neo_sched.o`. Uno anterior a 4ea494e deja el Z80
  sin el modo perezoso, y el Z80 costaba 13-17 ms en lugar de 2,7.
- **Causas y cambios** (exactos):
  1. **Caché de la V-ROM** (`kof_main.c`). La de correspondencia directa,
     de 64 líneas × 512 B, se vaciaba sola: los 6 canales ADPCM-A y el
     ADPCM-B leen de sitios distintos.
     - Tenía hasta 114 fallos por fotograma, a unos 110 µs cada uno en ares
       (PI DMA): hasta 12 ms por fotograma.
     - Ahora es asociativa de 4 vías, LRU, de 32 × 4 líneas de 256 B
       (la de `ym_rspe_cost.c`), con `ym2610_set_read_line`: 0-1 fallos por
       fotograma.
     - `ym2610_reset` conserva `read_line`: es el acceso del anfitrión, no
       estado del chip.
  2. **Muestra a muestra.** `snd_cpu` llamaba a `ym2610_generate` por cada
     muestra; en `kof98`, a `ym2610_generate_ev`, unos 10 µs por muestra.
     - `snd_set_ym_block` da al anfitrión cada tramo sin accesos al YM, en
       trozos que no dan la vuelta al anillo.
     - `kof_main` lo genera con `ym2610_generate_ev_block` en los lotes FM.
     - Las muestras que se tiran son las mismas que tiraba el bucle.
     - Sin generador, `snd_cpu` hace lo mismo que antes, y el host
       (`hwchain`) no cambia.
  3. **Espera a la RSP.** `audio_feed` esperaba todos los lotes FM, que
     van en la cola de la RSP detrás del vídeo: unos 4 ms por fotograma.
     - Ahora `fm_poll` completa solo los lotes que la RSP ha terminado.
     - Las muestras de los demás quedan en el anillo (`snd_take` con
       `keep`).
  4. **Segunda pasada por el anillo.** `fm_complete` hace ya el par del
     AI de cada muestra que termina (`mix_sample`, la misma ruta en float).
     `audio_feed` solo copia los pares, por tramos (`snd_take`).
- **Prueba de exactitud** (`tools/z80bench/ym_block_check.c`, enlazado en
  `snd_loop` con `-DSND_LOOP_BLOCK`).
  - Prueba del generador por bloques, como `kof98`:
    - trozos de hasta 256 muestras, cortados con el búfer de eventos casi
      lleno;
    - el FM del modelo del motor (`ym2610_fmeng_sample`, que se reinicia
      con el chip);
    - la V-ROM por líneas.
  - Desde el encendido, con pasos de 0, 997 y 13: 526 476 muestras y 927
    líneas de V-ROM, con el reset del watchdog dentro.
  - Resultado: **idéntico byte a byte** a `ym2610_generate` muestra a
    muestra. E/S, interrupciones y estado final: PASS frente a MAME.
  - **En ares**, con `kof98-check.z64` hasta el fotograma 1200 y sin
    `KOF_FM_CHECK`, que no cabe (§8), todo sale igual que en MAME:
    - 792 IRQ con `cycles_bad=0`;
    - 14 CRC de la RAM, sin ninguno distinto;
    - 8/8 imágenes;
    - **17 242/17 242 accesos de E/S del Z80** iguales a los de MAME, con
      las lecturas de estado del YM;
    - 1097 respuestas;
    - 738 307 lecturas de puerto;
    - 0 muestras perdidas.

    La V-ROM tuvo 532 fallos en total, frente a 80 650 de la pasada 28 del
    carril B.
- **Resultado** (ares, attract, fotogramas 600-3000, media de 41 ventanas de
  60 fotogramas, µs por fotograma):

  | | antes (c0) | YM en bloques (c3) | ahora (c9) |
  |---|---|---|---|
  | YM (`ym`) | 16 328 (máx. 31 475) | 4 349 (máx. 5 185) | **4 095** (máx. 4 914) |
  | Z80 (`z80+ym` − `ym`) | 13 758 (sin perezoso, objeto viejo) | 2 874 | 2 881 |
  | Z80 + YM | 30 086 (máx. 45 694) | 7 224 | **6 976** (máx. 8 044) |
  | espera a la RSP (`fm_wait`) | 3 967 | 13 | 14 |
  | `audio_feed` sin la espera | — | 3 890 (c5) | **2 747** |
  | fallos de V-ROM por fotograma | 0-114 | 0-1 | 0-1 |

  - El `audio_feed` de c9 se reparte en `fm_poll` 2 126, `convert` 363 y
    `ai` 258.
  - c10: `mix_sample` se salta el término del SSG cuando vale 0 (su suma
    es `+0.0f` y `x + 0.0f == x`; ningún producto da `-0.0f`) y reutiliza L
    para R cuando las entradas son iguales. Valores idénticos (2 097 152
    casos en el host, 0 distintos). `fm_poll` baja de 2 126 a 1 981 µs.
  - En c0 el YM incluía hasta 12 ms de fallos de V-ROM.
  - El YM está ya en el coste del banco aislado.
  - Por partes (`ym_parts`): FM 0,5 ms, ADPCM-A 1,5-2,6, ADPCM-B 0,8-1,0
    y SSG 0,3.
  - El ADPCM-A no cambia con la tabla y las sumas juntas en un bloque
    estático: 1,50 frente a 1,49 ms. Lo que cobra ares por reloj de canal
    sigue sin saberse (§7.2d).
- **Dónde va el Z80** (c11, línea `KOF SOUND z80`: ciclos que el salto
  del bucle de espera da por hechos). Los 67 583 ciclos por fotograma son
  el reloj de 4 MHz (4 000 000 / 59,185); el planificador perezoso reduce
  las llamadas, no los ciclos. Media del attract, fotogramas 600-3000:
  - 55 952 ciclos (83 %) los cubre `Z80_IDLE_SKIP`: unas 477 vueltas de
    117 ciclos;
  - quedan **11 631 ciclos reales**, el manejador del temporizador y el
    secuenciador, en 2 721 µs: **234 ns por ciclo real**, unos 22 ciclos
    del N64;
  - en el arranque (fotograma 240, BIOS en RAM, sin salto) son 67 584
    ciclos reales en 9 183 µs: 135 ns por ciclo; con menos ciclos reales
    sube a 349 ns (fotograma 3540, 4 518 ciclos). Lo que pesa es lo fijo
    de cada llamada e interrupción y el código frío: unos 560 KB de
    código generado frente a 16 KB de caché de instrucciones compartida
    con el 68000 y el vídeo. No es un bucle de espera sin saltar.
- **El YM en combate** (4,8-5,4 ms en `prod36` del carril B, frente a 4,1
  de media en el attract) va con el contenido: por partes (c8p),
  - el ADPCM-B cuesta 0,05 ms parado y 0,6-1,2 ms sonando;
  - el ADPCM-A, 1,0-2,6 ms según las voces activas.

  Las escenas del attract con las dos sonando ya dan 4,8-5,1 ms. La
  contención de caché con el vídeo no está medida aparte (haría falta la
  misma ventana sola en `kof-z80-test`): queda pendiente.
- **Pendiente** (§8):
  - Z80 + YM ≤ 6 ms no se cumple. La media es de 7,0 ms en el attract
    (600-3000) y llega a unos 10 en escenas posteriores (fotograma ~4200,
    con el Z80 en 4,6 y el YM en 5,7).
  - La conversión del AI en float cuesta 1 ms por fotograma en ares.
  - `fm_complete` lee la salida FM sin caché.
  - Siguientes palancas:
    - ADPCM-A/B en la RSP;
    - la ruta del AI en enteros, si se demuestra exacta;
    - el Z80 de la BIOS en el arranque (bucle `JP $FFFD` en RAM): unos
      6,6 ms por fotograma hasta el 540.

## 8. Pendiente

- **Coste** (§7):
  - Z80 en 0,104 s/s (0,119 con m1 desde el cartucho); el objetivo es 0,08
    (§7.3).
  - FM en la RSP: máximo 0,571 en la canción 32 y 0,595 en la mezcla de
    203 s (≤0,60 cumplido). Si hace falta más margen: segmentar
    `rsp_fmv` y el reloj de envolvente en vectores (§7.2c).
  - Camino SSG-EG del motor en la RSP sin prueba: ninguna captura usa
    SSG-EG (§7.2c).
  - CPU del lado de eventos (§7.2d, bloques): mezcla 0,081 / 0,173 /
    0,260 s/s, canción 32 0,079 / 0,211 / 0,240. Objetivo de la ronda:
    ≤ 0,25 de máximo, cumplido en la canción 32 y no en la mezcla (0,260,
    segundo 174 con ADPCM-A y ADPCM-B a la vez).
    - ADPCM-A cuesta en ares unos 100 ciclos por reloj de canal para unas
      30 instrucciones. Quitar el cálculo del valor o la suma apenas
      cambia (§7.2d). Falta averiguar qué cobra ares ahí: caché de datos
      de 8 KB de correspondencia directa, latencia de `mult`.
    - El reproductor integrado tiene que dar `ym2610_set_read_line` sobre
      su caché de V-ROM, como `ym_rspe_cost.c`.
- Bucle Z80 + YM en el N64: `snd_cpu` lo cierra en el host desde el
  encendido (§7.5). Falta integrarlo en el N64 con el intercalador del
  carril A. sm1 va por el intérprete (`docs/MEMORY.md`); con
  `Z80_CODE_CONST` el intérprete lee la ROM mapeada y el código
  recompilado de m1 la copia constante.
- Muestras del YM en el reset por watchdog: MAME no actualiza el stream
  antes de `device_reset`, así que las muestras que no había generado
  salen del chip reseteado. La actualización de 20 ms se modela también
  bajo `snd_run_slice` (e9fe121). Es exacto frente a la WAV del encendido,
  donde el YM calla en el reset; falta una captura de un reset con el YM
  sonando.
- Z80 dentro de `kof98`: 0,532 s/s con tramos de 180 ciclos (§7.6). Para
  bajar de ahí, el planificador tiene que dar tramos hasta la siguiente
  interacción (carril A).
- `FmeCmd_Reset` de `rsp_fmeng.S` (5419db5): ensamblado, sin prueba en ares
  con un reset; lo valida el carril B con `KOF_FM_CHECK`.
- Memoria residente del audio ≤0,6 MB: con el Z80 por tipos de instrucción,
  las banderas calculadas y m1 desde el cartucho, unos 0,52 MB medidos por
  objeto (`docs/MEMORY.md`, audio). Falta medir los búferes de
  `audio_init` y el reproductor integrado.
- Ganancia de la mezcla SSG en los altavoces: en las ventanas de efectos,
  MAME da unas 2,5–2,8 veces la mezcla SSG a 0,28. Falta medirlo.
- (Anteriores, de la reproducción por WAV64.)

- **Tamaño de la música (143 MB)**: decisión de ingeniero jefe (§5).
- VADPCM en el RSP: comprobar en hardware real. Si falla también allí, usar
  el decodificador C (coste de CPU por medir) o PCM.
- Bucles de 5 canciones (`29 51 53 54 55`): PENDIENTE, ver §9.3.
- Música en producción (Opus): no cabe a 32 kbit/s ni llega a 2,5 ms por
  fotograma. Ver §9.4 y §9.5.
- Juego 7 con repetición/bucle (12 códigos, entre ellos los bucles sin fin
  `1D11 1D13 1D14 1D15 1D19`): ahora son WAV64 con introducción + 2 bucles.
  Falta traducir `0296`/`024D`/`0306` y reproducirlos nativos.
- Nivel total ADPCM-A (registro `01`): el reproductor usa `0x3F`. Hay que
  comprobar si la música o el driver lo cambian durante el juego.
- Órdenes `01`, `02`, `0A`, `0D`, `0E`, `11` en el reproductor. `0E` cambia
  el tempo de la música y `0A` toca `F8B1`. No se usan en la captura salvo
  `0A 2C` en la selección: falta averiguar qué hace.
- Salida del mezclador frente a la decodificación del WAV64 a la misma
  tasa: correlación 0,994–0,9997 con el decodificador C, pero no idéntica
  (máx. 2746 en `m24`). Falta ver qué hace el mezclador de libdragon a paso
  1,0 (filtro o interpolación).
- La tasa de 24 kHz y el VADPCM para música/FM son decisiones del port (como
  en Metal Slug X).

## 9. Música en producción: bucles del secuenciador, Opus y presupuesto

### 9.1 Bucles leídos del secuenciador

`tools/mame/render_sound_commands.lua` (con `KOF_LOOP_LOG`) registra en
`loops.tsv` cada paso del secuenciador (escritura de `FD8B` en
`261C..261F`), con el estado de los 11 bloques de canal (`FA24..FBD0`), y
cada salto `0B` (`216B`) con su canal. `tools/pack_music.py` calcula:

- el periodo P, que es el mínimo común múltiplo de la distancia en pasos
  entre saltos de cada canal;
- el punto de bucle, que es el primer paso cuyo estado de bloques es igual
  al de P pasos después, y también todos los siguientes;
- la duración del periodo, que es el tiempo emulado entre esos dos pasos,
  no `P·0xD0/tempo`. Las IRQ anidadas del temporizador A se pierden
  (`19B4..19B9`). Por ejemplo, en `m22` el valor nominal es 7,4225 s y el
  medido 7,5165 s (1239 IRQ contadas de 1254).

Resultado: 33 canciones con bucle (`m35` con su propia ventana de
32 000 fotogramas), 11 que terminan (orden `06`) y 5 polimétricas (§9.3).

### 9.2 Formato y lector

El render (55 555 Hz) se remuestrea por FFT a la tasa efectiva. Así, un
periodo son N muestras enteras de 24 kHz, en bloques del decodificador; el
error de tasa es de unas pocas ppm. El fichero tiene la introducción y un
periodo.

- **Opus:** `audioconv64` (`tools/build_audioconv64.sh`) codifica a
  24 kHz, la tasa del render remuestreado, en tramas de 512
  (`--opus-rate 24000 --opus-frame 512`); el N64 decodifica a 24 kHz (§9.5).
  El bucle empieza 100 ms después del punto de bucle, para que la memoria
  de CELT ya sea periódica. `<label>.loop` guarda el byte de la trama del
  punto de bucle.
- **Lector:** `kof_audio.c` (`loop_read`) salta él mismo al punto de bucle.
  El libdragon fijado no sabe hacerlo: VADPCM busca relativo y exige
  `loop_len == len`, y Opus rechaza cualquier salto que no sea a 0.
- **Decodificación por adelantado:** el mezclador toca un anillo de PCM
  (`ring_read`). `kof_audio_frame()` termina la trama encolada en el
  fotograma anterior (espera al RSP y desenfatización), mezcla y, si el
  anillo tiene menos de 2048 muestras, decodifica la siguiente: la parte
  de CPU va en ese momento y la del RSP (IMDCT, filtro de peine) corre
  mientras sigue el juego. Si el mezclador pide más de lo que hay (varios
  búferes del AI tras un fotograma largo), decodifica en el sitio, como
  antes.
- **Prueba:** `kof-music-test.z64` reproduce dos pasadas del periodo y mide
  el coste. Con `MUSIC_PROFILE=1` hace un perfil por muestreo del PC. A
  24 kHz el punto de bucle (múltiplo de 512) no es una muestra entera de
  la salida a 32 kHz: la comprobación de las pasadas se hace con
  `MUSIC_NATIVE=1`, que toca la canción a la tasa del mezclador (una
  muestra de salida por muestra del fichero). Si hay `m<canción>.ref`
  (decodificación C de `audioconv64 -d` en el host), compara también la
  decodificación entera (`MUSIC_DECODE_CHECK`) y, con
  `MUSIC_MIXER_CHECK=1`, el mezclador solo.

  `m22`, 24 kHz/512, en ares: correlación 0,999996 con el decodificador C
  (máx. 61 LSB; a 48 kHz, 0,999997 y 64), desenfatización idéntica en las
  524 288 muestras, y la segunda pasada igual a la primera salvo la
  primera ventana de 100 ms (la memoria de CELT converge), como en el host
  con el mismo fichero.

  Hasta ahora la prueba daba 67-75 ventanas por encima de −40 dB, a 48 y a
  24 kHz, con y sin anillo. No era el bucle: el búfer de salida de la
  prueba era de memoria con caché. El RSP del mezclador escribe en la
  RDRAM y `mixer_poll` no invalida (los búferes del AI, de
  `audio_write_begin`, no usan caché), así que la CPU leía líneas viejas:
  tramos de 12 muestras repetidos de un `mixer_poll` anterior. Con un
  búfer sin caché (`malloc_uncached`), el bucle sale exacto.
  `kof-audio-test.z64` tenía el mismo fallo. Corregido, `f65` (PCM16) pasa
  de 0,996 a 0,99971 frente a la decodificación del host. El VADPCM del
  RSP sigue mal (`a1D12` 0,3215, `m24` 0,4828): eso no era la prueba
  (BUGS).

### 9.3 Canciones polimétricas y fase del tempo — desvío aceptado (decisión del usuario, 2026-12-07)

`m29 m51 m53 m54 m55`: el MCM de los periodos de sus canales son horas.
Se empaqueta la ventana fija de 243 s y se repite desde 0. No es el ciclo
exacto del original; es un desvío aceptado por el usuario (ver la decisión
al final de esta sección y BUGS, «Desvíos conocidos aceptados por el
usuario»).

**Medida** (render de 14 400 fotogramas a 55 555 Hz con `KOF_LOOP_LOG`,
`build/audio/render55`). Periodo de cada canal en pasos (saltos `0B`) y
ciclo exacto = MCM × duración media del paso en la ventana:

| Canción | Tempo | Canal: periodo (pasos) | MCM (pasos) | Ciclo |
|---|---|---|---|---|
| `m29` | 107 | 1: 192; 2, 3, 8, 9, 14: 768; 11: 1612 | 309 504 | 3615 s (1 h) |
| `m51` | 113 | 8, 10: 1536; 9: 1272 | 81 408 | 898 s |
| `m53` | 113 | 8: 384; 9: 768; 10: 851 | 653 568 | 7211 s (2 h) |
| `m54` | 113 | 8: 384; 10: 851 | 326 784 | 3606 s (1 h) |
| `m55` | 113 | 8: 1536; 9: 696; 10: 703 | 31 314 432 | 345 502 s (96 h) |

Al ritmo medio de la ventana de `m51` (2581 B/s a 32 kbit/s), solo el
ciclo de `m51` ya son unos 2,3 MB, y el hueco del cartucho es de 1,44 MB
(§9.4). Los cinco juntos son unas 100 h. **Renderizar el ciclo entero no
cabe.**

Partir la canción en una pista por canal, cada una con su bucle, tampoco
sería exacto. La duración de un paso depende de las IRQ del temporizador
que se pierden mientras el Z80 está ocupado (§9.1), y eso depende de todos
los canales a la vez.

**El periodo tampoco se repite igual en las canciones con bucle.** El paso
avanza cuando el acumulador `FD8B` llega a 0xD0. Si P·0xD0 no es múltiplo
del tempo, al final de un periodo el acumulador no ha vuelto a su valor
inicial, y el periodo siguiente dura una IRQ más o una menos.
`period_s_each_loop` lo muestra: en `m22` hay periodos de 7,5105 s y de
7,5165 s (una IRQ son 5,994 ms). El estado (bloques y acumulador) se
repite cada k = tempo / mcd(P·0xD0, tempo) periodos. Por ejemplo:

- `m22`: P = 768, tempo 129, k = 43 (323 s);
- `m30`: k = 163 (4,5 h);
- k = 1 solo en `m2A`, `m36`, `m3F`, `m43` y `m48`.

Para las 33 canciones con bucle, los ciclos exactos suman unas 27 h. El
paquete actual repite el primer periodo: desde la segunda vuelta, las notas
pueden caer una IRQ antes o después que en el original.

**Lo único exacto que cabe** sería tocar la música desde la secuencia en
el N64: el driver Z80 recompilado y el YM2610 (§7), que ya son exactos
frente a MAME. En `kof98.z64` cuestan unos 7 ms por fotograma (§7.7),
frente a los 3,57 de Opus.

**Decisión del usuario (2026-12-07): se mantiene Opus pregrabado y se
acepta el desvío.** Se elige Opus para no comprometer los 60 fps frente a
los ~7 ms del Z80 + YM2610 en tiempo real. Queda documentado como desvío
conocido (BUGS, «Desvíos conocidos aceptados por el usuario»):

- `m29 m51 m53 m54 m55`: ciclos exactos de 15 min a 96 h que no caben en
  el cartucho; se quedan con la ventana de 243 s, repetida desde 0;
- las 33 canciones con bucle: el acumulador de tempo `FD8B` hace que las
  vueltas varíen una IRQ (6 ms); el paquete repite el primer periodo.

### 9.4 Presupuesto (ingeniero jefe: Opus, una tasa ≥32 kbit/s, cartucho ≤66 060 288 B)

| Concepto | Bytes |
|---|---|
| Cartucho sin música (`kof98.z64`, romfs de producción) | 44 941 312 |
| Hueco hasta 66 060 288 | 21 118 976 |
| Música Opus a 48 kHz/960, 32 kbit/s, 49 canciones, 5298 s | 24 420 470 (no cabe: sobran 3,30 MB) |
| **Música Opus a 24 kHz/512, 32 kbit/s** (`--opus-rate 24000 --opus-frame 512 --bitrate 32000`) | **19 639 140** |
| — bucles (33, 3894 s) / ventanas polimétricas (5, 1216 s) / finales (11, 188 s) | 14 800 906 / 4 104 004 / 734 230 |
| **`kof98.z64` con las 49 canciones a 24 kHz** | **64 618 496**: 1 441 792 por debajo del objetivo, 2 424 832 por debajo del límite de ares (67 043 328) |

A la misma tasa nominal, el Opus de 24 kHz ocupa un 20 % menos que el de
48 kHz: el VBR gasta menos por segundo con la mitad de bandas. Con esto la
música cabe sin tocar los sprites, el jingle ni la lista de canciones.

**Sprites en nivel 3 (descartado).** `sprites.blk` en Shrinkler (L3,
`tools/asset_blocks.c`, bloques de 1 KiB, el mismo formato KBLK) ocupa
23 803 768 B, frente a 26 409 816 en L2: ahorra 2 606 048 B, menos de los
3,5 MB pedidos. Además, decodifica en 1351 µs por bloque (máx. 3071), y en
L2 tarda 199 µs (máx. 365); el límite era 600 µs (`asset-bench.z64` en
ares, 4096 bloques en orden disperso, 0 erróneos). No cumple ninguno de
los dos criterios.

**Canciones alcanzables desde el 68000.** El 68000 pide los sonidos con
un índice: `0x7A98` (petición), `0x7A6E` (solo si no es la música actual,
`22842(a5)`) y `0x7A7E` (+0/+1/+2 según la distancia). El índice lee una
palabra de la tabla `0xA9BCE`, que va a la cola de `22848(a5)`, y
`0x7A46` la escribe en `0x320000`. Las capturas solo ven ese PC (`0x7A66`).
Recorriendo la P ROM hay 1359 llamadas, 1328 con índice inmediato:
- inmediatos: `20-26`, `28-2B`, `2D-2F`, `49-4B`, `50-56`;
- `30-46` salen de la tabla de escenarios `0x93046` (24 entradas), con
  índices de `0x93020` (personaje → equipo) o de `27999(a5)`;
- `47`, `48`, `41` y `3F` son inmediatos de `0x92F2C..0x93018`.

`m2C` (15 848 B) no sale de ninguna llamada con índice inmediato, pero sí
se alcanza: el intérprete de guiones de animación (`0x5BE8`) tiene la
orden `0xFC` (rutina `0x5CC0`), que pide el sonido de la palabra en +2 de
la entrada. Las animaciones 350 y 368 del set 20 llevan `FC 00 05B2`
(P2, desplazamientos 0x376030 y 0x3762FA; CPU 0x27602A y 0x2762F4), y la
palabra `05B2` es la de `2C`. Se queda en el paquete.

`vrom.bin` (11 765 504 B) ya contiene solo la unión de los tramos ADPCM-A
de las órdenes que no son música (`tools/build_audio_index.py`, desde las
tablas del driver: 1378 tramos y ningún contenido repetido). Las tablas del
sm1 no dan más ahorro exacto. Para ahorrar más habría que probar qué
órdenes prefijadas (`16 17 1A..1E`, 1562 códigos) puede enviar el 68000.

### 9.5 Coste de Opus en ares (`kof-music-test.z64`, `m22`, solo música, por fotograma de 59,19 Hz)

| Variante | Decodificación (CPU) | Mezclador esperando al RSP | Total |
|---|---|---|---|
| 48 kHz, 32 kbit/s | 4,66 ms | 1,78 ms | 6,50 ms |
| 48 kHz, 32 kbit/s, bandas hasta 12 kHz (`CELT_SET_END_BAND` 19) | 4,78 ms | 1,78 ms | 6,62 ms |
| 48 kHz, automático (51 kbit/s) | — | — | 7,1 ms |

Perfil por muestreo (65 536 muestras cada 50 µs):

- 45 % en la decodificación de bandas de CELT (`quant_band_stereo`,
  `decode_pulses`, `exp_rotation`, `quant_partition`, `compute_theta`…);
- 9 % en `denormalise_bands`;
- 20 % esperando al RSP (`rspq_highpri_sync` y `__rsp_check_assert`). El
  mezclador espera la IMDCT y la desenfatización que Opus encoló en la
  misma llamada a `mixer_poll`;
- ninguna espera de `rspq_wait` dentro del decodificador.

Recortar las bandas no ahorra CPU, así que se descartó.

**Decodificación a 24 kHz (`tools/patch_opus_rsp.py`).** El RSP de
libdragon (`libopus_rsp.c`) solo trae los planes FFT de 48 kHz/960 (480/60)
y su microcódigo DSP lleva fijos dos detalles de 48 kHz: la ventana del
filtro de peine al cuadrado (`WINDOW2`, 120 valores) y la desenfatización
de un coeficiente (0,85). El parche, que se enlaza antes de `libdragon.a`
en lugar de su `libopus_rsp.o`, hace tres cosas:

- **planes FFT para cualquier modo CELT**, generados como
  `opus_fft_impl` (factores, `stride`, `m`, `n`, `mm`, constantes de
  pre/postrotación). Para 48 kHz/960 salen idénticos byte a byte a los de
  libdragon, y una prueba de IMDCT los compara con `clt_mdct_backward_c`;
- **la ventana al cuadrado del modo**, escrita en el segmento de datos del
  overlay en la RDRAM (el RSP lo recarga en cada cambio de overlay), con
  el RSP parado y antes de la primera trama;
- **la desenfatización de dos coeficientes** de los modos por debajo de
  40 kHz. El microcódigo de libdragon no la tiene. Ahora la hace el RSP con
  microcódigo propio, `src/audio/rsp/rsp_deemph.S` (ver más abajo,
  «Desenfatización en el RSP»). Si no se puede usar (mono, tramas que no
  son múltiplo de 64, destino desalineado), `kof_opus_finish()` espera la
  cola highpri y aplica la de libopus en la CPU (`kof_deemph_stereo2`,
  bucle estéreo fusionado, idéntico a `deemphasis()`).

Elección del modo:
- 24 kHz/480: solapamiento 60, no múltiplo de 8;
- 24 kHz/640: la FFT de 40 del bloque corto sale mal en el RSP (−55 dB:
  `bfly2` y luego `bfly5`);
- 24 kHz/512: FFT 256/32, solapamiento 64. IMDCT a 48,8/43,6 dB frente a
  la C, como los 48,8/47,5 de libdragon a 48 kHz. Es el modo elegido.

| Variante (`kof-music-test.z64`, `m22`) | Decodificación (CPU) | Final (espera RSP + desenfatización) | Mezclador (RSP) | Total |
|---|---|---|---|---|
| 48 kHz/960, sin anillo, mezclador a 32 kHz | 4,66 ms | — | 1,78 ms | 6,50 ms |
| 24 kHz/512, anillo, mezclador a 32 kHz | 3,06 ms | 0,54 (0,38) ms | 0,97 ms | 4,72 ms |
| **24 kHz/512, anillo, mezclador a 24 kHz** | 3,04 ms | 0,54 (0,37) ms | 0,60 ms | **4,33 ms** |

Medido dentro de `kof98.z64` (attract, `m21`, ares), por 1/59,19 s de
audio, con el anillo: unos 4,8 ms (4,6-5,1). De ellos, 3,36 ms son de
decodificación, 0,58 del final y 0,6 de espera al RSP del mezclador.
ares va más lento que el tiempo real (1,37 fotogramas de audio por
fotograma del juego). Por eso el anillo se vacía y hay 0-17 tramas por
ventana de 60 fotogramas que se decodifican en el sitio, con su espera.

Las fuentes ya son de 24 kHz o menos: música, FM y renders del set 7 a
24 kHz, y ADPCM-A a 18 518 Hz. Por eso el mezclador (`KOF_AUDIO_RATE`)
pasa a 24 kHz: la música y el FM se tocan sin remuestrear.

**Optimización de la CPU (salida idéntica bit a bit).** Cuatro cambios,
comprobados con `kof-opus-bench.z64` (decodifica `m21`, `m22` y `m2E`
enteras y da el FNV de todo el PCM: `6F0AE392`, `642BEB6C` y `D8C7226F`,
los mismos que con la libopus de libdragon) y con `kof-music-test.z64`
(`out_fnv` `A451228D`, desenfatización 0 de 524 288 distintas):

- **libopus parcheada** (`tools/patch_libopus.py`, enlazada antes de
  `libdragon.a` en lugar de su `libopus.o`): `EC_CLZ` con una tabla de
  256 bytes en vez del bucle genérico, la división por divisor pequeño de
  `entcode.h` (`USE_SMALL_DIV_TABLE`), y el búfer `freq` de la síntesis sin
  caché (el RSP lo lee y escribe; la CPU ya no lo vuelca). Misma
  aritmética entera;
- **desenfatización** (`kof_deemph_stereo2`, `tools/patch_opus_rsp.py`):
  `MULT16_32_Q15` con `mult` y los 32 bits centrales de hi/lo, sin
  construir el producto de 64 bits;
- **decodificación dentro de la espera del mezclador** (`src/audio/kof_audio.c`,
  `--wrap=rspq_highpri_sync`): mientras el RSP mezcla, la CPU decodifica la
  trama siguiente del anillo. Antes de encolar su propio trabajo de RSP,
  el decodificador llama a `kof_opus_before_rsp()`, que hace la espera real
  (solo la mezcla). Cambia el orden temporal, no las tramas ni el PCM;
- **colocación del código** (`tools/opus_text_order.py`): `kof98` enlaza
  con `--sort-section=name`, que reparte las funciones de Opus por todo el
  programa, y la caché de instrucciones del VR4300 (16 KB, directa) se las
  quita entre bandas. El script renombra las secciones `.text.*` de
  `libopus.o` y `libopus_rsp.o` para que queden juntas en un orden medido
  (la decodificación de bandas primero).

| `kof-opus-bench.z64`, `m22`, µs por fotograma de audio | Decodificación | Final (de ello espera) |
|---|---|---|
| libopus de libdragon | 3038 | 1087 |
| libopus parcheada + desenfatización | 2680 | 1146 (764) |
| igual, enlazado con `--sort-section=name` (como `kof98`), sin ordenar | 3172 | — |
| igual, orden de llamada | 2832 | — |
| **igual, orden medido (por defecto)** | **2397** | 1155 (773) |

Con el orden por defecto, `m21` da 2448 y `m2E` 3212.

En `kof98.z64` (attract, ares, 19 ventanas de 60 fotogramas con música)
cuesta **3,57 ms por fotograma de audio de media** (3,29-3,85), frente a
unos 4,8 antes. La espera al RSP del mezclador baja a 0,04-0,25 ms.

**Objetivo de 3,4 ms: casi.** Faltan unos 0,17 ms de media. Lo que queda:
- la decodificación de bandas (`quant_band_stereo`, `quant_band`,
  `exp_rotation1`, `decode_pulses`, `quant_all_bands`): un tercio del perfil;
- la desenfatización de dos coeficientes: un 8,6 % (unos 0,3 ms por
  fotograma de audio). Llevarla al RSP con la misma salida obliga a hacer
  en serie, muestra a muestra, el producto de 32×16 bits truncado de
  `MULT16_32_Q15`, y la unidad escalar del RSP no multiplica. Hecho con
  microcódigo nuevo: ver «Desenfatización en el RSP» al final de esta
  sección.

**Desenfatización en la CPU: no se puede bajar más** (`kof-opus-bench.z64`,
ares, `m22`; los tres FNV iguales en todas las variantes):

| Variante | Instrucciones por muestra estéreo | Final (de ello espera) |
|---|---|---|
| C actual (`kof_deemph_stereo2`, cada `mult` seguido de `mflo`) | 63 | 1155 (773) µs |
| ensamblador con la latencia de cada `mult` cubierta por otro trabajo | 59 | 1153 (773) µs |
| ensamblador con `dmult` + `dsra` (sin juntar hi/lo) | 45 | 1169 (773) µs |
| C actual llamado dos veces (la segunda con la caché caliente) | — | 1541 (766) µs |

La segunda llamada añade 372 µs con los datos ya en caché, así que el
coste es de cálculo y no de memoria. ares cobra la multiplicación al
emitirla: ordenar las instrucciones no esconde nada, y `dmult` cuesta más
de lo que ahorra. Con sumas y desplazamientos (los coeficientes de 24 kHz,
`modes.c`: 25559, −3277 y 10923) salen unas 84 instrucciones por muestra
estéreo, lo mismo que ahora. Los 0,17 ms que faltan solo pueden salir de
hacer la desenfatización en el RSP (unos 370 µs de CPU por fotograma de
audio), con microcódigo propio que dé el mismo resultado.

**Desenfatización en el RSP (`src/audio/rsp/rsp_deemph.S`, salida idéntica
bit a bit).** Overlay propio de un solo comando, registrado en
`rsp_opus_init`. `rsp_opus_deemphasis` (`tools/patch_opus_rsp.py`) lo encola
en la cola highpri, detrás de la IMDCT de la misma trama, cuando es estéreo,
N es múltiplo de 64 y el destino está alineado a 8 bytes. El RSP escribe las
muestras directamente en el anillo (`kof_opus_set_dst`, `src/audio/kof_audio.c`)
y el estado `mem` en su sitio. La CPU vuelca e invalida el destino al encolar
y al terminar. `kof_opus_finish()` solo espera la cola highpri
(`rspq_highpri_sync`), así que no espera a la cola normal, donde va el vídeo
(`rsp_rects.S`), ni la bloquea más que el resto de la trama de Opus.

Fórmula traducida (`deemphasis()` de `celt_decoder.c`, coma fija, sin
`accum`), por canal y muestra, todo con desbordamiento de 32 bits:
`t = x + m`, `m = Q15(c0, t) − Q15(c1, x)`,
`y = SAT16((SHL32(Q15(c3, t), 2) + 2048) >> 12)`, donde `Q15(a, b)` son los
bits 15..46 del producto. Los coeficientes de 24 kHz (`modes.c`) son 25559,
−3277 y 10923. Cómo se consigue lo mismo con las multiplicaciones del RSP
(16×16 con acumulador de 48 bits):

- `Q15(c, t)` con `c > 0` (`c0`, `c3`) y `t` partido en mitades `tf` (sin
  signo) y `ti` (con signo): `vmudl(tf, 2c)` aporta `(tf·2c) >> 16` y
  `vmadm(ti, 2c)` aporta `ti·2c`; `2c < 2^16` se lee sin signo. La suma es
  `floor(t·2c / 2^16) = floor(c·t / 2^15)` exacto, sin el redondeo que
  añaden las variantes `vmulf`. `Q15(c1, x)`, con `c1 < 0`, se hace con el
  producto entero: `vmudn(xf, 2c1)` y `vmadh(xi, 2c1)` (con signo) dejan
  `x·2c1` en el acumulador, y se leen sus bits 16..47 (`vsar` MD y HI);
- la cadena es serie: `t_j = Q15(c0, t_{j−1}) + e_j`, con
  `e_j = x_j − Q15(c1, x_{j−1})` calculado antes, 8 muestras a la vez. Cada
  paso son cuatro multiplicaciones-acumulaciones (`e` cargado con `vmudm`/
  `vmadh` por 1, más `Q15(c0, t)`) y dos lecturas del acumulador (`vsar`
  LO y MD): los 32 bits bajos, el mismo desbordamiento que el C. Los dos
  canales van en las lanes 0 y 4 del mismo registro;
- la salida: `vmudl`/`vmadm` por `2c3` más 512 (`vmadn`), leído en 32
  bits, ×4 con `vmudn`/`vmadh` y `vsar` (`SHL32(·, 2) + 2048` con el mismo
  desbordamiento), y ×16 con `vmudn`/`vmadh`, que devuelve los bits 16..31
  del acumulador saturados a 16 bits: exactamente `SAT16(v >> 12)`;
- la primera muestra de cada trama suma `mem` en 32 bits en la unidad
  escalar; al final, `mem = Q15(c0, t_{N−1}) − Q15(c1, x_{N−1})` se calcula
  con las mismas identidades y se devuelve por DMA.

Las muestras de 32 bits se parten con `vmrg` como en `rsp_opus_dsp.S`
(`OPUS_deemphasis`). La entrada llega por DMA asíncrona en trozos de 64
muestras por canal mientras se calcula el anterior. Tamaño: 2344 B de
código y 1872 B de datos.

Validación:

- `kof_opus_deemph_selftest()` (`kof-opus-bench.z64`): 256 tramas de
  entradas aleatorias de 32 bits completos y de 26, 20 y 14 bits, y
  tramas en los extremos del rango. 0 distintas de `deemphasis()` y de
  `kof_deemph_stereo2`, incluido `mem`;
- FNV de las canciones enteras, iguales a los de la CPU: `m21` `6F0AE392`,
  `m22` `642BEB6C`, `m2E` `D8C7226F`;
- `kof-music-test.z64` (`m22`, comprobación de la desenfatización activada):
  0 de 524 288 distintas, `out_fnv` `A451228D`, igual que antes.

Tiempos en ares. El microcódigo tarda 189 µs del RSP por trama de 512
muestras: la cadena unos 67 µs, a 8,2 ciclos por paso, que es su límite
serie; el cálculo previo de `e` unos 55, la salida unos 30, y el resto es
DMA y arranque. La primera versión tardaba 437 µs.

| `kof-opus-bench.z64`, µs por fotograma de audio | Final con desenfatización en la CPU (de ello espera) | Final con desenfatización en el RSP (todo espera) |
|---|---|---|
| `m21` | 1125 (741) | 882 |
| `m22` | 1137 (754) | 895 |
| `m2E` | 1175 (791) | 931 |

La CPU se ahorra unos 384 µs por fotograma de audio. El RSP añade unos
140 µs (la espera sube de 741 a 882 en `m21`) en la cola highpri, la misma
que la IMDCT. La decodificación no cambia (2313-2399).

`kof-music-test.z64` (`m22`): de 4057 a 3861 µs por fotograma.

`kof98.z64` (attract, 300 s, ares, mismo árbol, 37 ventanas de 60 fotogramas
con música alineadas por número de fotograma):

| Medida | Desenfatización en la CPU | En el RSP |
|---|---|---|
| µs por fotograma de audio, media | 3773 | **3409** |
| primer tramo con música (25 ventanas) | 3669 (3422-3982) | 3254 (2942-3572) |
| segundo tramo, fotogramas 4080-4680 (11 ventanas) | 4084 (3477-4255) | 3757 (3178-3961) |
| final (`music_finish`) por fotograma del juego | 1556 | 773 |

Los 3,57 ms de arriba se midieron antes de la última fusión de `dev`, y en
ese árbol la variante de CPU da 3,77 ms: lo comparable es 3773 → 3409.

**Objetivo de 3,4 ms: alcanzado de media (3,41 ms), no en todas las
ventanas.** El segundo tramo sigue en 3,2-4,0 ms. Lo que queda es CPU de
CELT (la decodificación de bandas). En el microcódigo aún hay margen de RSP,
no de CPU: la espera es de unos 0,14 ms.

### 9.6 Memoria del sonido: todo se reserva al arrancar (`src/audio/kof_audio.c`, «Memory»)

**Fallo.** `kof98-native.z64` (bench de combate, ares) se quedaba sin heap
mientras sonaba:
- en el fotograma 4352, el primer ADPCM-A (`mixer_ch_play`, «out of memory
  12000»);
- con los búferes del mezclador a 24 kHz, en el ~4700, el decodificador
  Opus de la canción siguiente (`opus_custom_decoder_init` sobre un `NULL`).

`kof_main.c` dimensiona la caché de sprites después de `kof_audio_init`, con
lo que queda del heap menos `HEAP_RESERVE` (128 KB). Pero el sonido pedía
memoria al empezar cada canción y cada efecto, y en el nativo no quedaba.

**Arreglo: nada se reserva mientras suena.** `kof_audio_init` reserva lo
máximo que puede sonar a la vez según el diseño: una canción (canal 0), un
efecto FM (canal 2) y tres efectos ADPCM-A (huecos, canales 4, 6 y 8). Cada
efecto ADPCM-A es una voz nativa o un WAV64 del set 7. Lo que se reserva:

- **ficheros:** cada WAV64 del índice se abre al arrancar, con un descriptor
  por flujo que pueda tocarlo (tres para los del set 7, uno por hueco). Las
  tablas van por WAV64 (67 de las 1670 entradas del índice), no por entrada:
  `efile` (descriptores y `.loop`) y `audio_fd`, más un índice de 16 bits de
  cada entrada a su `efile`.
  `wav64_open` recibe ese descriptor (`--wrap=must_open`) y `wav64_close` lo
  deja abierto (`--wrap=close`). Los `.loop` de la música se leen al arrancar;
- **Opus**, solo la música:
  - un decodificador del único modo de la música (24 kHz/512, estéreo),
    creado al arrancar por `wav64_opus_init` de libdragon;
  - cada canción lo vuelve a iniciar con `opus_custom_decoder_init`, igual que
    hace `opus_custom_decoder_create` tras su malloc
    (`--wrap=wav64_opus_init/close`);
  - la ventana del filtro de peine, los búferes `freq` de `celt_synthesis`
    (`kof_celt_freq_reserve`, `tools/patch_libopus.py`), el plan de la FFT
    del RSP para los dos tamaños de IMDCT que usa la trama de la música (la
    larga y la corta del desplazamiento `maxLM - LM`, `LM` el de la trama;
    `kof_opus_reserve_plans`, `tools/patch_opus_rsp.py`), y la memoria de
    trabajo de la IMDCT y la ventana que el RSP guarda la primera vez que se
    usa (`libopus_rsp.c`). Estas dos últimas salen de decodificar una trama
    al arrancar;
- **VADPCM** (FM, set 7): cinco cabeceras con su libro de códigos (uno por
  flujo), sin caché, del tamaño del mayor libro del paquete
  (`--wrap=wav64_vadpcm_init/close`). Se rellenan como en `wav64_vadpcm.c`;
- **mezclador:** el búfer de muestras de los cinco canales de flujo: estéreo
  el de la música, mono los del FM y los huecos (todos los WAV64 de FM y del
  set 7 son mono, como las voces ADPCM-A). Se tocan una vez al arrancar con
  una onda muda. El tamaño sale del diseño, no del 1/8 s de `mixer.c`
  (`mixer_ch_set_limits`, `kof_audio_init`):
  - cada `mixer_poll` mezcla un búfer del AI, `n = audio_get_buffer_length()`
    muestras (952 a 23 999 Hz); las pruebas sondean en trozos de `n` como
    mucho;
  - ningún flujo pasa de `KOF_AUDIO_RATE`, así que un canal avanza como mucho
    `s = max(1, 24 000 / frecuencia del AI)` muestras por muestra de salida, y
    `mixer_exec` pide `w = ⌈s·n⌉ + 1` (954);
  - más `MIXER_LOOP_OVERREAD` (64 B: 32 muestras mono, 16 estéreo) cuando la
    onda no tiene bucle o tiene uno más largo que el búfer (la música hace el
    bucle en el anillo; los efectos no tienen);
  - `samplebuffer_append` conserva lo ya leído desde un límite de 8 bytes
    (3 muestras mono más, 1 estéreo), y los lectores añaden como mucho 31
    muestras de más (el VADPCM redondea a 32);
  - mono: `(w + 32 + 31 + 3) × 2` = 2040 B; estéreo: `(w + 16 + 31 + 1) × 4`
    = 4008 B, redondeados a 8.
- **anillo de la música:** 4096 muestras estéreo, más su búfer de 2 tramas.

**Defecto de `mixer.c`.** Al configurar un canal, `mixer_ch_play`
sobrescribe sus flags, `CH_FLAGS_STEREO_ALLOC` incluido. Por eso cada
reproducción estéreo libera el búfer del canal y lo vuelve a pedir, del mismo
tamaño. Mientras suena, `--wrap=samplebuffer_close` deja ese búfer como está.
`mixer_ch_play` lo encuentra iniciado y lo configura
(`samplebuffer_flush`, `set_bps`, `set_waveform`), lo que fija todos los
campos que pondría `samplebuffer_init`. Solo cambia la dirección del búfer.

**Comprobación.** `--wrap=_malloc_r/_calloc_r/_realloc_r/_memalign_r` (toda
reserva de newlib, también `malloc_uncached`). Cualquier reserva dentro de
`kof_audio_frame`, `kof_audio_latch` o `kof_audio_update` después de
`kof_audio_init` imprime la pila (`KOF AUDIO allocation while playing`) y
para. Así salieron, una a una:
- la ventana del peine;
- el `freq` de CELT;
- el trabajo de la IMDCT;
- el búfer estéreo del canal 0;
- el plan de la FFT de las tramas cortas (la trama de arranque solo creó
  el de la larga).

Al arrancar, en `kof98-native.z64` se imprime: «index 1670, WAV64 67 (85
handles), VADPCM 5 x 208 B, Opus 1 decoder, mixer 4008 B stereo + 4 x 2040 B
mono, ring 20480 B».

**Tamaño** (`kof98-native.z64`, línea `KOF MEM audio_init`, que incluye
45 464 B de `audio_init`/`mixer_init`/microcódigo de libdragon):

| | antes (f5a7120) | ahora |
|---|---|---|
| `audio_init` entero | 249 208 B | 123 584 B |
| tablas de ficheros (`efile`, `audio_fd`) | 80 176 B: 3 por entrada del índice | ≈ 4,8 KB: por WAV64 |
| búferes del mezclador | 60 040 B: 5 × 12 000 estéreo | 4008 + 4 × 2040 = 12 168 B |
| planes de la FFT | 4 desplazamientos | 2 |

Baja 125 624 B; con el mismo árbol, la caché de sprites pasa de 774 a 855
huecos (ares, bench de combate hasta el fotograma 7200 sin fallos). El
resto no cambia: anillo 20 480 B, decodificador Opus y su estado ≈ 23 KB,
memoria de la IMDCT y ventana ≈ 8 KB, `freq` de CELT 4 KB, VADPCM 1 KB,
ficheros abiertos ≈ 1,8 KB.

Sin ninguna reserva mientras suena (f5a7120):
- `kof98-native.z64`, bench de combate entero (`KOF_BENCH_AUTO=4860`,
  `KOF_BENCH_FRAMES=12300`, hasta el fotograma 17 160);
- `kof98.z64`, attract y demostración hasta el fotograma 6420, con 71
  sonidos tocados.

**Salida idéntica:**
- `kof-music-test.z64` (`m22`, 24 kHz): `out_fnv` `A451228D`, la
  desenfatización con 0 de 524 288 distintas y la decodificación con
  correlación 0,999996, como antes;
- `kof-audio-test-cref.z64` (VADPCM con el decodificador C de libdragon):
  las 16 461 líneas de hashes, política de huecos y volcados PCM (`a1A1E`,
  `a1D12`, `f65`, `m24`) son iguales antes y después, uniendo las líneas de
  volcado de cada bloque (el corte de línea sigue al tamaño del trozo). La
  prueba mezcla en trozos de `audio_get_buffer_length()` muestras, como el
  juego. Con el
  VADPCM del RSP, `kof-audio-test.z64` no sirve para comparar: en ares su
  salida cambia con las direcciones de los búferes (BUGS, «VADPCM del RSP»).

### 9.7 Cartucho nativo completo: cómo caber en 64 MiB sin pérdida

`kof98-native.z64` con las 49 canciones ocupa 71 729 152 B, más que los
64 MiB (67 108 864 B) de un flashcart. Con ese tamaño, ares tampoco da
ISViewer. Para caber hay que quitar 4 620 288 B.

Desglose:

| Parte | Bytes |
|---|---|
| ELF en la ROM (compresión de libdragon, nivel 1) | 1 303 328 |
| `.sym` (símbolos para `debug_backtrace`) | 1 093 448 |
| `sprites.blk` | 26 409 816 |
| música (49 × `m*.wav64`, Opus) | 19 638 876 |
| `vrom.bin` (ADPCM-A) | 11 765 504 |
| `novl.bin` (superposiciones nativas, 1533 grupos sin comprimir) | 6 909 968 |
| `p.blk` | 2 069 272 |
| `a*.wav64` (set 7) | 1 269 764 |
| `neogeo-jingle.wav64` | 929 888 |
| `f*.wav64` | 162 538 |
| `fix.blk`, `index.bin`, `bios.bin`, logo, `.loop` y otros | ≈ 110 000 |

Opciones sin pérdida, medidas:

| Opción | Ahorro |
|---|---|
| `novl.bin` con `asset_blocks ovl … 2` ('KOVZ', aPLib por grupo, el formato que ya usa `ovl.bin` en `kof98.z64`; 34 grupos se quedan sin comprimir) | 6 909 968 → 3 368 976: −3 540 992 |
| ídem con nivel 1 (LZ4) | → 4 389 728: −2 520 240 |
| sin `.sym` en la ROM de entrega | −1 093 448 |
| ELF con nivel 2 / nivel 3 | −483 824 / −562 936 |
| `p.blk` en LZ4 | ≈ −140 000 |
| `vrom.bin`, música, `a*.wav64` | casi nada (ya están comprimidos o son ruido) |

**Hecho.** Se aplican dos recortes:
- `novl.bin` en 'KOVZ' (carril A, 12dda69): 6 909 968 → 3 091 856 B;
- la ROM de entrega sin `.sym`. Es la regla `kof98-native.z64` del
  `Makefile`; `KOF_ROM_SYMBOLS=1` lo conserva, y las variantes de
  depuración (`-check`, `-ovllog`) lo siguen llevando.

Con las 49 canciones, `make kof98-native-release` sobre dev 7716727 da
66 846 720 B (md5 `1b657f714f83d1b4fcaec3cacf27d589`, la misma que la ROM de
entrega del carril B). Esto es con las tablas de IRQ de MAME 0.264 que están
en git (b63066c). Con la reserva del sonido de §9.6, el mismo tamaño y md5
`a57b4fda193535a5fd9bdfc894219e14`. La primera medida, 66 813 952 B (`f5a4ba90`), salió de unas
tablas antiguas del árbol de build y no vale. El objetivo hace
tres cosas:
- rehace `romfs-prod` con todas las canciones
  (`tools/kof98_prod_romfs.py … --music all --music-dir $(KOF_MUSIC_DIR)`);
- vuelve a llenar `romfs-native` (un bench puede haber quitado canciones);
- compila `kof98-native.z64` sin `.sym` ni variables de bench.

`make kof98-native.z64` a secas solo da esa ROM si `romfs-prod` ya tiene
las 49. Quedan 262 144 B de
margen hasta los 64 MiB, y la ROM también cabe en el límite de ISViewer de
ares (67 043 328 B). Arranca en ares y suena: «reserved at boot» y 600
fotogramas sin fallos.

**El ELF de nivel 2 no arranca.** `n64elfcompress -c 2` deja el segmento
comprimido en 0x800c0a28, que cae dentro de la salida que descomprime
(0x80000400..0x802866b8). ares para la CPU por el límite de 5 s del PIF.
Con nivel 1 el segmento queda al final de la salida (0x80148e70 +
0x13e8f8). Así que el ELF se queda en nivel 1, y no hace falta tocarlo.

Otras palancas sin pérdida, si algún día falta sitio: `neogeo-jingle.wav64`
es PCM sin comprimir (929 888 B). Con aPLib de libdragon baja a 825 262 B,
aunque habría que descomprimirlo entero en RAM.

### 9.8 Perfil del audio en combate (`kof98-native.z64`, ares)

Medido con un muestreador solo de audio (`make KOF_AUDIO_PROF=4860,17100`,
`kof_audio.c`). Cada 50 µs toma el PC, solo dentro de `kof_audio_frame`, entre
las llamadas 4860 y 17100 del bench de combate. Son 1 322 610 muestras. En
ares la interrupción entra al principio de un bloque del recompilador, así
que el perfil es por bloque y no por instrucción.

| Parte | % del audio |
|---|---|
| CELT en la CPU: bandas (`quant_band_stereo` con `stereo_merge`, `quant_all_bands`, `quant_band`, `quant_partition`, `compute_theta`, `decode_pulses`/`cwrsi`, `exp_rotation1`, `normalise_residual`, `alg_unquant`, `haar1`…) | ≈ 57 |
| CELT en la CPU: resto (`denormalise_bands` 3,9, `clt_compute_allocation` 3,7, decodificador de entropía `ec_*` 5,6, `celt_sqrt`, energías…) | ≈ 18 |
| espera al RSP (`rspq_highpri_sync`, `__rsp_check_assert`: mezclador e IMDCT) | 10,0 |
| `memcpy` (anillo y búferes) + vaciado de caché + `dma_read` | 4,6 |
| `adpcma_decode` | 2,4 |

**El perfil es plano.** El bloque más caliente de CELT es el bucle final
de `stereo_merge` (3,6 %: tres productos por muestra), y ninguna función
pasa del 6 %.

**`exp_rotation1` con tres productos en vez de cuatro.** El cambio da la
misma salida: FNV de `m21 m22 m2E` iguales. Pero no hay ganancia medible
(`kof-opus-bench.z64`: `m21` 2348 → 2348 µs, `m22` 2315 → 2262, `m2E`
3065 → 3095). La colocación del código mueve más que eso: el orden para la
caché de instrucciones ya cambió la decodificación un 25 % (§9.5). No se
adopta.

**Conclusión.** Lo que queda de CPU en CELT es la decodificación de bandas:
- es en serie: cada banda pliega las ya decodificadas, así que no se puede
  pasar entera al RSP sin una ida y vuelta por banda;
- son muchos trozos pequeños.

Cambios exactos posibles y su techo, del perfil:
- `denormalise_bands` dentro del microcódigo de la IMDCT, que leería `X` y
  la ganancia de cada banda: unos 0,1 ms por fotograma de audio;
- una copia menos en el anillo: unos 0,05 ms.

Sumando todo lo vectorizable (`exp_rotation1`, `normalise_residual`, el
bucle de `stereo_merge`, `denormalise_bands`, `haar1`), sale menos del 20 %
del audio, unos 0,5 ms, y la mayor parte no se puede sacar por la
dependencia entre bandas. Para bajar de verdad del coste de 2,5-3,2 ms de
Opus por fotograma, la palanca es el flujo (bitrate o tamaño de trama), que
es una decisión con pérdida.

### 9.9 Música con menos calidad por rendimiento en hardware real — desvío aceptado (decisión del usuario, 2026-12-07)

La nativa 3 arranca en hardware real pero va lenta. El usuario autoriza
quitar calidad a la música, comprimiéndola más, para bajar CPU. FM, voces y
efectos ADPCM no cambian. El desvío queda en BUGS («Desvíos conocidos
aceptados por el usuario»).

**Renders.** Los 49 renders de 55 555 Hz se rehicieron con
`tools/render_sound_commands.py --kinds music --rate 55555` (y `m35` con
`--music-frames 32000`). El `render.json` sale idéntico al anterior, y
`pack_music.py` con los parámetros de antes da los mismos `wav64` byte a byte
(`m21 m22 m23 m2E m34 m37 m52`).

**Opciones nuevas de `tools/pack_music.py`:** `--rate` (tasa del flujo; por
debajo de 24 kHz el mezclador la remuestrea a `KOF_AUDIO_RATE`), `--mono`
(`audioconv64 --wav-mono`: (L + R) / 2) y `--spread-none`
(`KOF_OPUS_SPREAD_NONE` de `tools/build_audioconv64.sh`: el codificador
manda cada trama sin «spreading», como hace él mismo con complejidad 0; el
decodificador se salta `exp_rotation`, el 15,8 % de la decodificación en
mono a 16 kHz; el resto del análisis del codificador sigue en complejidad 10).

**Mono en el N64.** `tools/patch_opus_rsp.py`: un flujo mono pasa por
`rsp_deemph.S` como dos canales iguales (misma entrada, mismo estado; un
decodificador mono no usa `mem[1]`), así que el PCM sale estéreo con los dos
canales iguales a la desenfatización mono de libopus. El anillo y el canal
del mezclador siguen en estéreo (`kof_audio.c`, `ring_start`). El búfer del
que llama tiene sitio porque es un `samplebuffer` de 32 bits por muestra.

**Límites del modo CELT.** Los bloques cortos no pueden pasar de 3,3 ms
(`opus_custom_mode_create`): a 24 kHz la trama máxima es 640 (26,7 ms), a
16 kHz 416 y a 12 kHz 320. Tramas de 40 o 60 ms no existen en CELT: Opus las
hace con varias tramas de 20 ms. El RSP pide un solapamiento múltiplo de 8 y
FFT que funcionen. Autoprueba de la IMDCT (`kof-opus-bench.z64` con
`OPUS_BENCH_IMDCT=1`, contra `clt_mdct_backward_c`, con el RSP ya en uso):

| Modo | FFT larga / corta | SNR larga / corta |
|---|---|---|
| 24 kHz/512 | 256 / 32 | 48,8 / 43,6 dB |
| 16 kHz/384 | 192 / 24 | 49,1 / 41,4 dB |
| 16 kHz/256 | 128 / 16 | 49,5 / 38,0 dB |
| 16 kHz/320, 12 kHz/320 | 160 / 20 | corta −0,9 dB: no sirve |
| 12 kHz/256 | 128 / 16 | 49,5 / 38,0 dB |

La primera llamada de la autoprueba sale mal en cualquier modo (−50 dB):
es el arranque del RSP. En el juego, `reserve()` ya decodifica una trama al
arrancar. A 16 kHz se usa 384 (24 ms): menos tramas por segundo que 256, y
cada decodificación cubre más que un fotograma de 20 ms.

**Medidas.** En combate: `kof98-native.z64` sobre 47ff528 con
`KOF_BENCH_AUTO=4860` y las canciones del bench (`m21 m23 m52 m37 m34`).
Son las 14 ventanas de 60 fotogramas de la ronda con `m37`
(fotogramas 4800-5700), en ares. La CPU está en µs por 1/59,19 s de audio, y
entre paréntesis por fotograma del juego. En `kof-opus-bench.z64`, la
decodificación de `m21 m22 m2E` sin mezclador. Tamaño: las 49 canciones
empaquetadas.

| Configuración | Audio en combate | Música (decodificación) en combate | Bench `m21`/`m22`/`m2E` | 49 canciones | Música por debajo |
|---|---|---|---|---|---|
| estéreo 24 kHz/512, 32 kbit/s (nativa 3) | 3762 (4582) | 3848 | 2447 / 2382 / 3183 | 19 639 140 B | 15 |
| mono 24 kHz/512, 24 kbit/s | 2924 (3344) | 2657 | 1734 / 1745 / 2176 | 15 302 128 B | 6 |
| estéreo 16 kHz/384, 24 kbit/s | 3166 (3682) | 3040 | 1961 / 1927 / 2495 | — | 0 |
| mono 16 kHz/384, 24 kbit/s | 2627 (2945) | 2309 | 1566 / 1575 / 1911 | 15 384 134 B | 0 |
| mono 16 kHz/384, 16 kbit/s | 2458 (2721) | 2094 | 1330 / 1336 / 1691 | 9 849 008 B | 0 |
| **mono 16 kHz/384, 16 kbit/s, sin spreading** | **2115 (2284)** | **1660** | **1006 / 997 / 1457** | **9 849 292 B** | **0** |
| mono 12 kHz/256, 16 kbit/s | 2378 (2613) | 2006 | 1333 / 1315 / 1522 | 9 687 938 B | 0 |

La columna «Música por debajo» es `music_underruns`: lecturas del mezclador
que encuentran el anillo vacío y decodifican en el sitio. Pasa cuando un
fotograma del juego dura más que una trama (21,3 ms a 24 kHz/512). Con 24 ms
por trama no hubo ninguna en estas ventanas. En fotogramas aún más largos
(el playtest llega a 29,5 fps) volverían. El ADPCM-A cuesta lo mismo en
todas: 423-433 µs por fotograma del juego.

Calidad, como referencia (no es una medida de oído): SNR de la forma de onda
del decodificador C del host frente a la entrada del codificador (a su tasa
y, en mono, frente a (L + R) / 2), en `m37 m22 m52`. Estéreo 24 kHz a
32 kbit/s: 11,9 / 11,5 / 7,6 dB. Mono 16 kHz a 24 kbit/s: 12,2 / 12,0 / 9,1.
A 16 kbit/s: 9,3 / 8,9 / 6,1. Sin spreading: 9,4 / 9,0 / 6,1. Mono 12 kHz:
9,7 / 9,6 / 6,8. En los renders (los 49, 120 s de cada uno), la energía por
encima de 8 kHz es el 1,6 % de mediana (máx. 8,4 %). Por encima de 6 kHz, el
2,1 % (máx. 19 %). El canal lateral (L − R) / 2 es el 3,7 % (máx. 20 %).

**Elegida: mono, 16 kHz/384, 16 kbit/s, sin spreading.** Es
`build/audio/opus16m`, el `KOF_MUSIC_DIR` por defecto de
`kof98-native-release`. El audio en combate pasa de 3,76 a 2,12 ms por
fotograma de audio (de 4,58 a 2,28 por fotograma del juego). Las 49
canciones pasan de 19 639 140 a 9 849 292 B: 9 789 848 B menos. Si suena mal,
la misma con spreading cuesta 0,34 ms más, y a 24 kbit/s, 0,51 ms más y
5,5 MB más.

```sh
sh tools/build_audioconv64.sh
python3 tools/pack_music.py --output build/audio/opus16m --rate 16000 --opus-rate 16000 --opus-frame 384 \
  --bitrate 16000 --mono --spread-none
```

Pruebas:

- `kof-opus-bench.z64` con `opus24`: FNV de `m21 m22 m2E` iguales
  (`6F0AE392 642BEB6C D8C7226F`). Autoprueba de `rsp_deemph` con los
  coeficientes de 16 y 12 kHz (19661, −5898, 18513): 0 de 256 tramas
  distintas;
- `kof-music-test.z64` con `o24` (`m22`): `out_fnv` `A451228D`, 0 de 524 288
  distintas en la desenfatización y correlación 0,999996 con el host, igual
  que antes;
- `kof-music-test.z64` con `m22` en el modo elegido: la desenfatización mono
  en el RSP da 0 de 349 440 distintas frente a `deemphasis()`, y correlación
  0,999998 (máx. 66 LSB) frente al decodificador C del host
  (`audioconv64 -d`). Con `MUSIC_NATIVE=1`, la segunda pasada del bucle es
  igual a la primera salvo la primera ventana de 100 ms, como antes;
- a la tasa del mezclador, esa comparación da 75 ventanas distintas, y no es
  el bucle: el mezclador de libdragon avanza con un paso de 12 bits
  fraccionarios (`MIXER_FX64_FRAC`). 16 000 / 24 000 queda en 2730/4096 en
  vez de 2/3, así que las dos pasadas caen en fases distintas. La música
  suena un 0,024 % más lenta (−0,42 cents), como ya pasa con el ADPCM-A a
  18 518 Hz.

**VADPCM en el RSP, como en Metal Slug X64: no cabe.** En MSX la música es
VADPCM estéreo de 24 kHz, decodificada por el RSP. Todo el audio cuesta allí
0,84-0,90 ms de CPU por fotograma, pero son 2,36 MB de música
(`docs/AUDIO_JUEGO.md` de MSX). VADPCM ocupa 9 B por cada 16 muestras y
canal. Duración de las 49 canciones tal como van (introducción y un periodo;
las polimétricas con su ventana de 243 s):

- en total, 5298,4 s: 33 con bucle (3894,1 s), 5 polimétricas (1216,4 s) y
  11 que terminan (187,9 s);
- las 25 de combate (`m30`-`m48`, la tabla de escenarios), 3625,3 s;
- el resto, 1673,1 s.

| VADPCM | B/s | 49 canciones | 25 de combate | resto |
|---|---|---|---|---|
| estéreo 24 kHz | 27 000 | 143,1 MB | 97,9 MB | 45,2 MB |
| mono 24 kHz | 13 500 | 71,5 MB | 48,9 MB | 22,6 MB |
| mono 16 kHz | 9 000 | 47,7 MB | 32,6 MB | 15,1 MB |
| mono 12 kHz | 6 750 | 35,8 MB | 24,5 MB | 11,3 MB |

Espacio libre para música:
- la nativa 3 ocupa 66 846 720 B y lleva 19 639 140 B de Opus;
- sin música, quedan 19 901 284 B hasta los 64 MiB;
- menos los unos 3,8 MB que piden los overlays sin comprimir, unos 16,1 MB.

Ni siquiera las canciones de combate en mono a 12 kHz (24,5 MB) caben. Hay
otro problema: en ares el VADPCM del RSP sale mal (BUGS, AUDIO §6), así que
no se podría comprobar su salida en el emulador.

Release con la música elegida (`make kof98-native-release` sobre 47ff528 y
estos cambios): 57 049 088 B (antes 66 846 720), md5
`e0bc121676a5eb700b4641725e290d56`. En ares arranca y la música suena:
«reserved at boot», 1200 fotogramas sin aserciones, y `cache_slots` 865
(antes 854). El decodificador mono ocupa menos heap.

### 9.10 El mezclador esperaba al RDP (attract, `kof98-native.z64`, ares)

**Síntoma (B).** En el attract, sin música, el audio daba picos de unos
28 ms y `rsp_wait` era de 2,4-3,7 ms por fotograma. El pico se veía «cada 60
fotogramas» porque la línea KOF LIVE da el máximo de cada ventana de 60.

**Causa.** No era un WAV64, ni ADPCM-A, ni un `printf`. Una traza por llamada
de los fotogramas 120-600 da 80 esperas de más de 3 ms, todas en los
fotogramas con dibujo (uno de cada cuatro), justo después de enviar la
imagen:
- `mixer_poll` encola la mezcla en la cola highpri y espera con
  `rspq_highpri_sync`;
- highpri solo entra entre dos comandos;
- `rsp_rects` es un solo comando que alimenta al RDP con todos los
  rectángulos;
- después, el `rdpq_fence` del pase de color da vueltas en el RSP
  (`RSPQCmd_RdpWaitIdle`) hasta que el RDP acaba.

Así, el mezclador esperaba todo el RDP de la imagen: 28 ms en las imágenes de
pantalla completa. La mezcla en sí cuesta unos 0,6 ms de RSP por búfer de 952
muestras.

**Arreglo.** `audio_feed` se llama en `video_frame` justo después de esperar
al fotograma anterior (`tl_wait`). Ahí el RSP está libre: el trabajo de N-1
ya acabó y el de N aún no está en cola. Los tiempos de vídeo descuentan ese
tramo. Solo cambia cuándo se mezcla: ni las muestras ni la imagen.

| Fotogramas 120-600 (traza) | antes | después |
|---|---|---|
| audio medio por llamada | 4,62 ms | 0,68 ms |
| llamadas de más de 3 ms | 80 | 4 |
| máximo | 30,0 ms | 7,9 ms |

Sin traza, por ventana de 60 fotogramas (180-540). El «antes» es la
release de §9.9:

| Por ventana | antes | después |
|---|---|---|
| audio por fotograma | 1,2-7,0 ms | 0,5-2,0 ms |
| `rsp_wait` | 0,8-3,7 ms | 0,25-1,2 ms |
| máximo de audio | 29,7 ms | 10,8 ms |
| velocidad (fotogramas emulados/s) | 29-37 | 32-43 |

**Lo que queda.** Esperas en los fotogramas saltados (`video_skip`), cuando
el RDP de la imagen anterior aún no ha acabado. Aplazar esa mezcla
necesitaría saber cuántos búferes del AI quedan llenos. `audio.c` no lo
expone, así que no se hace.

**Pruebas.** `make test-native-ares` (chain_playv hasta el fotograma 2700):
- imágenes 3/3 iguales a MAME;
- `ram_bad`, `vram_bad`, `io_bad` y `latch_bad` a 0.

## 10. Reloj del AI enganchado al VI (`src/audio/ai_clock.c`; decisión del coordinador, 2026-12-16)

La referencia de tiempo es el VI: la lógica no se acelera ni se frena. Este apartado trata de cómo hace el AI para
consumir exactamente lo que produce la lógica sujeta al VI, sin tocar las muestras.

**Las cifras.** Todas salen de un mismo reloj, el del VI, así que no dependen del cristal.
- La lógica va al ritmo del VI. Un campo dura 3104 × 265 = 822 560 relojes del VI (`src/neo_vi.h`, 59,183296 Hz).
- En cada campo la lógica produce 202 752 / 216 = 2816/3 muestras: el YM2610 a 8 MHz/144 da una muestra cada 216
  ciclos del 68000 a 12 MHz, y un fotograma son 202 752 ciclos.
- El AI saca una muestra cada `dacrate` relojes del VI. Para consumir lo que se produce, la media tiene que ser
  822 560 × 3 / 2816 = 876 + 864/2816 = 876,3068.
- `audio_init(55555)` de libdragon pone 876 (55 572,8 Hz). Eso son 350,2 ppm de más, unas 19 muestras por segundo, y
  el búfer acabaría vaciándose (huecos).

**El método.**
- Cada búfer del AI suena entero a 876 o a 877 relojes por muestra. Todos los búferes de libdragon miden igual,
  L = 2216 muestras.
- La elección la hace un acumulador entero en unidades de 1/2816 de reloj. Cada búfer le suma L × 864 y toma 877 si
  así el error queda más cerca de 0. El error está acotado (|e| ≤ L/2 relojes) y no hay deriva.
- La secuencia depende solo del número de búferes: 27 de cada 88 van a 877.
- `AI_DACRATE` se escribe en la interrupción del AI, que llega cuando empieza a sonar un búfer de la cola. El retraso
  es de unos pocos µs, el mismo en cada búfer, y no se acumula.
- 876 y 877 dan el mismo `bitrate` (dacrate/66 = 13).

**Calidad.**
- Las muestras no cambian: lo que sale es, bit a bit, lo que genera la emulación, y `KOF_FM_CHECK` sigue igual.
- Lo único que cambia es la duración de cada muestra: 877/876 = +0,114 % (2 cents) en los búferes a 877.
- Ese cambio alterna a unos 25 Hz con media 0,31 y queda por debajo del umbral de percepción del tono (≈5 cents).
- No hay filtro ni interpolación.

**Dónde se activa.**
- `tools/recomp/hwsnd.c` `hwz80_init` llama a `ai_clock_init()`. Es el arranque del lado de sonido exacto, después
  de `audio_init`. Si se vuelve a llamar en un reset, no hace nada.
- Solo se activa si libdragon eligió 876 (NTSC, 55 555 Hz). Si no, lo deja como está y lo dice (`AI CLOCK off`).

**Cómo se comprueba.**
- La ROM de diagnóstico tiene una columna `ai_lvl` en el CSV. Es lo que la lógica ha producido (fotogramas × 2816/3)
  menos lo que el AI ha consumido (búferes empezados × L − lo que queda del búfer actual, `AI_LEN`).
- En la consola, con la lógica dentro del presupuesto, `ai_lvl` debe quedarse acotado durante 1 h, sin tendencia, y
  `DRY` a 0.
- El panel muestra `AI <nivel> 877:<a>/<b>`, y `b/a` debe tender a 88/27.
