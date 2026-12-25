# Neo Turf Masters: el programa de sonido (200-m1) y el catálogo de órdenes (paso 3)

Este documento recoge lectura estática del Z80 y del 68000 de la ROM del usuario. Los números del catálogo salen de
`tools/turf_sound_catalog.py`, que deja `build/audio/turf_catalog.tsv` y `.json` (no van a git).

Ese programa ejecuta cada orden aislada en `tools/recomp/z80ymlog` y lee lo que el driver escribe al YM2610:
- `z80ymlog` usa el núcleo Z80 y el planificador de MAME 0.264 (`tools/recomp/hwz80.c`) y el YM2610 de
  `src/audio/ym2610.c`;
- antes de la orden, recibe los eventos de arranque de la BIOS, los mismos de todas las capturas.

Todavía no se ha grabado nada.

## 1. El driver (leído del código)

Es la misma familia que 250-m1 (Metal Slug X64, `docs/AUDIO_JUEGO.md` §19 de ese repositorio). Unos 14 KB coinciden en
ventanas de 12 bytes: la cola del NMI, el despacho, el secuenciador y el reparto de canales, desplazados entre −0xE00 y
+0x3E0. Cada rutina de abajo se ha leído en 200-m1.

### Arranque y ritmo

- **Arranque, 1E00.**
  - `out ($0C),0`.
  - Pila FFF0.
  - Inicializa los módulos.
  - Programa el temporizador A en 1E6B: `24 = AC`, `25 = 03`, `27 = 35`.
  - Medido en el modelo: un tick cada 71 928 ciclos del 68000 (5,994 ms, 166,8 Hz).
- **IRQ, 1E7A.**
  - Rearma el temporizador.
  - Si F801 < 2, suma un tick pendiente (1E91). Si ya hay dos pendientes, **ese tick se pierde**.
- **Bucle principal, 1E3F.**
  - Cada pasada incrementa F800.
  - Lee una orden (2050).
  - Ejecuta los módulos (2593, 2C5F, 379C, 4024, 514F efectos, 4CA6 música).
  - Espera a F801 ≠ 0.

### NMI y respuestas

- **NMI, 1ED6.**
  - `01`: cambio de banco (1F0A). Termina con `out ($0C),1` en 1F47.
  - `03`: reinicio (1F4B → 0000 → `out ($0C),0` en 1E01).
  - Cualquier otro byte va al anillo FFF0-FFFF (índice F810).
- **Respuestas al 68000.** Solo hay cuatro `out ($0C)`:
  - 1E01: 0;
  - 1F47: 1;
  - 4FA4: 0 al empezar una canción;
  - 540A: la marca del opcode D7 de las pistas, `0x80 + 2·(n & 0x3F)`, más un bit que alterna (FF0C).

  Coincide con lo que el carril A puso en `f3ca19a` (`tools/turf_replies.py`, `snd_proto.c`). Ver el §4 para la
  temporización de las marcas.

### Despacho de órdenes (2050)

Un byte menor que 0x20 se guarda como modo en F81C, salvo el 0x0F. La tabla de saltos está en 2076.

| Byte | Rutina | Efecto |
|---|---|---|
| 02 | 2101 | Canción vacía 24DE: para la música |
| 04 | 215D | Para la música (4C84) y los efectos (504E) |
| 05 | 2163 | Para la música |
| 06 | 2166 | Para los efectos |
| 0C | 210F | La siguiente orden ≥ 0x20 no suena: para los efectos que empezó la palabra (F81B, F81C) (5210) |
| 0F | 2156 | El efecto propio del driver 24F7 (la moneda). No cambia el modo |

Un byte de 0x20 en adelante se despacha según el modo, con la tabla 20B3. El valor guardado es la orden − 0x20.

| Modo | Rutina | Qué hace |
|---|---|---|
| 00 | 20D4 | Canción. Puntero lejano 0x84 → tabla 0x7D5E, entradas 0x22-0x33. Antes aplica el fundido pendiente (4F88 con F818) |
| 07 | 2169 | Guarda un parámetro en F817 |
| 08 | 2170 | Tempo: 4F5B(F817, orden >> 1) cambia FDE8 sobre el tempo base FDEF |
| 09 | 217E | Fundido para la próxima canción (F818) |
| 0A | 2185 | F808 = 1 y 4F88(orden − 0x20): fundido de salida (F806, paso del volumen maestro F804, 4D40) |
| 0B | 2190 | Igual con F808 = 0: fundido de entrada |
| 10-1F | 2126 | Efecto. Puntero lejano `0x88 + (modo − 0x10)·4`: 10 → tabla 0x8227, 11 → 0x85A7, 12-1F repiten la de 10. Entrada `(orden − 0x20)·4` y 507B |

### Cabeceras

- **Canción, 4FA3.**
  - El byte 0 indexa la tabla 0x4B84 y da el tempo (FDEF, FDE7, FDE8).
  - Siguen hasta 14 pistas de 5 bytes: puntero de 3 bytes, 0 y prioridad, que va a IY+2.
  - Las pistas van a 14 ranuras de 0x23 bytes en FBFC.
- **Efecto, 507B.** Es la misma estructura que en Metal Slug X:
  - cuatro palabras que se paran al empezar (5210);
  - el grupo D;
  - pistas de 5 bytes: puntero, 0 y prioridad E.

  Las pistas van a 8 ranuras de 0x23 bytes en FDF2. La regla de grupo está en 50DB: una ranura del mismo grupo con
  D ≠ 0, puesta por otra orden, se reutiliza si su prioridad es ≥ E; si no, la pista nueva se descarta.

### Secuenciador (532B, opcodes C0-D9 en la tabla 53A3; ≥ DA termina la pista, 578D)

- C2 (56CE) es un salto relativo.
- C4 (565D) llama con pila (IY+22).
- D0 (5605) es el fin de repetición: cuenta y desplazamiento hacia atrás. Una cuenta de 0 repite siempre.
- D7 es la marca (respuesta).
- Cada pista hace su propio bucle.

### Canales del chip (4A03, 4389, 49A3-49FF)

- Cada canal (FM1-4, SSG A-C, ADPCM-A 1-6, ADPCM-B) tiene un dueño: el puntero de la ranura.
- Una ranura solo escribe en su canal si es su dueña (4AE2).
- La asignación compara la prioridad de la ranura (IY+2) con la del dueño actual.
- **La música y los efectos compiten por los mismos canales:**
  - música: prioridades 0x00 y 0xFC-0xFF;
  - efectos: 0x0A, 0x14, 0x1E o 0x1F (menor = más importante).

## 2. Órdenes que manda el 68000

### La API de sonido (0x802DE-0x804DE, la misma forma que la de Metal Slug X)

- **0x804DE (pedir una palabra).**
  - No se envía en atracción si 0x10FD91 está a 0 (BIOS).
  - Si no, va a 0x80328, que descarta las palabras ≥ 0x2000 y las de byte bajo < 0x20.
  - Con 0x10FD82, el DIP de sonido de demo 0xD00046 y 0x10FDAF = 1, también descarta los modos 00 y ≥ 10.
  - Con 0x10ECDC, descarta los efectos.
  - Después encola el modo, que no se repite si no cambia (0x10ECDE), y la orden en el anillo 0x10ECB6 (32 bytes).
- **0x803F6, una vez por cuadro.**
  - Lee la respuesta.
  - Envía un byte del anillo.
  - Si 0x1000D2 = 1, envía en su lugar 0x0F (la moneda: 0x8044A, desde 0x134).
- **Otras entradas:**
  - 0x803AE: parar, `0C` + palabra;
  - 0x80454: 06;
  - 0x8045A: 05;
  - 0x80494: `0A` + n, fundido;
  - 0x8049E: 0B;
  - 0x804B6: 09;
  - 0x80460: 07/08, tempo.

### Llamadas en el programa

- 166 llamadas con la orden como valor inmediato: 100 palabras válidas. La 0x0005 de 0x6F2E4 la descarta
  0x80328.
- 05 en 3 sitios y 06 en 10.
- `0A` con 0x68, 0x80 y 0xA0, que llegan como 88, A0 y C0.
- `0C 11A6` en 0x70FC8.
- 46 llamadas toman la palabra de tablas o registros (una en 0xB818).
- **Nadie llama a 0x80460 (tempo), 0x8049E (0B) ni 0x804B6 (09).** Esos modos existen en el driver, pero el juego
  no los usa.

### Lo visto en las partidas

`probe_watch.lua` tiene ahora `KOF_LATCH=1`, que escribe en `latch.txt` cada byte que llega al latch, con su pc. Se
pasó por los 12 guiones de `build/cap/turf_inputs` (`round_18` hasta 86 000) y por 30 000 cuadros de atracción.

- **Canciones:** 22-2B, 2D, 30, 32 y 33.
- **Efectos:** 148 palabras, entre ellas las de las tablas (por campo: 10B6-10BD, 10DA-10DD, 1143, 1145…).
- **Fundidos:** 0A 88, 0A A0 y 0A C0.
- **Parar:** 05, 06 y `0C 11A6`.
- **Moneda:** 0F.
- **BIOS:** 01, 02 y 03 (pc C1xxxx).

Uniendo estático y visto salen 186 órdenes, todas presentes en las tablas del driver:
- 15 de las 18 canciones (2C, 2E y 31 no aparecen);
- 171 de los 426 efectos.

## 3. Catálogo

- **Contenido de las tablas:** 18 canciones (0x22-0x33), 425 efectos (modo 10: 0x20-0xFF salvo los vacíos; modo 11)
  y 0F.
- **Grupos de los efectos:** casi todos tienen una pista y van en grupos grandes:
  - 50: 161 efectos, prioridad 0x14;
  - 60: 139, prioridad 0x14;
  - 1-3, 10, 20, 21: prioridad 0x1E.

  En la práctica, un efecto por grupo a la vez.
- **Listas de parada:** solo 103C tiene una (108E-1091).
- **Canales de los efectos:**
  - ADPCM-A 6: 399;
  - ADPCM-A 5+6: 18;
  - SSG: 9, entre ellos la moneda 0F, con SSG A-C.
- **Canales de las canciones:** casi todas usan FM1-4, SSG A-C, los seis ADPCM-A y ADPCM-B; 2B, 2D y 2E dejan libres
  ADPCM-A 1-2, y 33 usa solo ADPCM-A 4-6, sin ADPCM-B. El ADPCM-B se usa como instrumento, con delta-N variable.
- **Estéreo.** El panorama del ADPCM-A (0x08-0x0D) y del FM (B4-B6) va a izquierda, derecha o centro en todas las
  canciones y en muchos efectos. **Las grabaciones tienen que ser estéreo**; en Pulstar todo era mono.

Las canciones (bucle: inicio + longitud en segundos):

| Orden | Tempo | Pistas | Fin | Bucle |
|---|---|---|---|---|
| 22 | 0x76 | 12 | — | 1,562 + 98,236 |
| 23 | 0x92 | 11 | — | 0,991 + 94,302 |
| 24 | 0xA6 | 14 | — | 0 + 108,352; la pista 9 tiene periodo 7 771 pasadas frente a 17 548, que no lo divide: el bucle real es mucho más largo |
| 25 | 0x90 | 12 | — | 2,086 + 93,064 |
| 26 | 0x78 | 12 | secuencia 2,73 s | ADPCM-B con repetición (0x10 = 0x90) que sigue sonando: 0,522 s |
| 27 | 0x84 | 12 | — | 2,163 + 14,371 |
| 28 | 0x50 | 11 | 5,37 s | ADPCM-B repetido: 0,693 |
| 29, 2A | 0x87 | 13 | — | 2,356 + 14,027; 0,684 + 35,067 |
| 2B | 0x87 | 10 | 9,09 s | una vez |
| 2C, 2D, 2E | 0x73, 0x70, 0x70 | 11 | 3,6-6,2 s | ADPCM-B repetido: 0,557 / 0,591 / 0,557 |
| 2F | 0x70 | 9 | 8,80 s | ADPCM-B repetido: 1,156 |
| 30 | 0x82 | 14 | 19,24 s | ADPCM-B repetido: 1,024; 8 marcas |
| 31 | 0x74 | 11 | 10,23 s | ADPCM-B repetido: 1,096 |
| 32 | 0x49 | 14 | — | 3,468 + 12,948 |
| 33 | 0x32 | 10 | 6,90 s | una vez |

Marcas (respuestas D7): 2C-2F y 31 dan una; 30 da ocho.

Los efectos:
- 422 terminan solos. Duran 2,98 s de media; los más largos son 1075 y 1076, con 84,0 s, y 1071, 1072, 1079 y 107A,
  con 63,0 s: público, con repeticiones D0 contadas.
- 105C-105F se repiten siempre (D0 con cuenta 0) hasta un 06: 65,4 + 0,707; 51,5 + 0,539; 86,5 + 0,929; 54,9 + 0,593.

### Cómo se mide el bucle

- **Por ranuras.** `z80ymlog` muestrea, en cada tick, el puntero de lectura de las 22 ranuras. Un salto hacia atrás es
  un bucle; el periodo de la pista es la media entre pasadas del mismo salto, en pasadas del bucle principal.
- **Por key-ons.** Para bucles con una sola espera dentro (D0 que apunta a sí mismo), se usa la repetición de los
  key-ons.
- **Por repetición de ADPCM-B.** El último ADPCM-B con el bit de repetición y su longitud a su delta-N.

### Tamaño estimado

Duración total, contando introducción y un bucle:
- las 444 órdenes: 2 084 s;
- **las 186 que usa el juego: 1 318 s** (543 s de canciones).

VADPCM ocupa 9 bytes cada 16 muestras por canal.

| Frecuencia | Estéreo (las 186) | Mono |
|---|---|---|
| 55 556 Hz | 78,5 MB | 39,3 MB |
| 32 000 Hz | 45,2 MB | 22,6 MB |
| 24 000 Hz | 33,9 MB | 17,0 MB |
| 18 518 Hz | 26,2 MB | 13,1 MB |

Con 64 MB de cartucho, 32 kHz estéreo solo cabe si el resto del juego ocupa menos de unos 18 MB. Está por medir.

## 4. Lo que este driver hace y el de Pulstar no (por qué grabar por orden no es fiel aquí)

En Pulstar (089-m1) la música era una ranura de ADPCM-B y los efectos tres ranuras de ADPCM-A, sin secuenciador.
Grabar cada orden era exacto. En Turf Masters no:

1. **Música y efectos comparten canales del chip.**
   - Las canciones usan los seis ADPCM-A, FM y SSG; los efectos piden ADPCM-A 5 y 6 o SSG, con más prioridad que la
     música.
   - Al sonar un efecto, el reparto 4A03/4389 le da un canal que la música estaba usando. Las notas de la música en ese
     canal se cortan (*dump*) o se reasignan.
   - Medido en el modelo: canción 27 con el efecto 105E desde 10 s, ventana de 10,2 a 20 s.
     - Los ADPCM-A de la música cambian de canal: sola, `5:71 6:39 1:44`; con el efecto, `1:60 4:55 2:46`.
     - Faltan y sobran key-ons frente a la suma de las dos grabaciones aisladas: 220 frente a 188 + 18.
   - Mezclar una grabación aislada de la música con otra del efecto no da lo mismo.
2. **El tiempo depende de la carga.**
   - El driver pierde un tick cuando ya hay dos pendientes (1E91). La canción 27 sola pierde 126 de 16 679 (0,76 %).
   - Con efectos a la vez pierde más. La canción 30 con 40 pares de efectos (10 5E, 11 A6) retrasa sus marcas hasta
     8,5 ms (0,5 cuadros) a los 12 s: sola, 12,1966 s; con efectos, 12,2048 s.
   - La música grabada aislada va algo más deprisa que en el arcade con efectos.
   - **Las marcas que el 68000 espera** (0x102EA2: 0x7B138, 0x7E302, 0x7E402) pueden llegar un cuadro más tarde que
     en la tabla aislada del carril A. Por eso aviso: `tm_ev` vale mientras no suenen efectos a la vez. Hay que
     comprobarlo en las capturas con `tools/turf_replies.py check`, que el carril A ya tiene.
3. **Cada pista hace su propio bucle,** con tempo fraccionario: el periodo en pasadas no es entero.
   - Los periodos de las pistas casi siempre se dividen entre sí. La 24 no.
   - El ciclo de un bucle varía ±1 tick (6 ms) de una vuelta a otra. En la canción 27: 2 397, 2 398 o 2 399 ticks.
   - Una grabación de una vuelta repetida no es idéntica muestra a muestra a la larga, aunque el error no se acumula.
4. **Fundidos (0A)** sobre el volumen maestro (F804, F806, F808; 4D40-4D70). Se usan con 0A 88, A0 y C0 y hay que
   traducirlos como rampa en el mezclador. Tempo (07/08) y 09/0B no se usan.
5. **Un efecto corta a otro** por grupo y prioridad (50DB), y 103C para 108E-1091. Es la misma regla que ya está
   traducida en Metal Slug X64 (`compile_sound_policy.py`), pero en este driver los grupos son grandes (50 y 60).
6. **Estéreo,** que dobla el tamaño.

**Conclusión.** El método de Pulstar (una grabación por orden) sirve para los efectos sueltos y para las canciones
cuando suenan solas, pero no reproduce los cuatro primeros puntos.

Lo fiel sería ejecutar el secuenciador del driver traducido a C en la consola, sin emular el Z80: se traducen las
tablas y las rutinas leídas arriba, y se mezclan muestras ADPCM y voces FM/SSG.

Si no:
- se graba por orden;
- los casos 1 y 2 se registran como desviaciones;
- se mide en las capturas cuánto se nota.

La decisión del coordinador fue grabar por orden, como en Metal Slug X y Pulstar. En el cartucho no hay Z80, ni
YM2610, ni síntesis FM. El §6 explica cómo se hizo y el §7 recoge las desviaciones, con cifras.

## 5. Herramientas

- `tools/recomp/z80ymlog.c`: el lado de sonido solo, con las escrituras al YM2610. Con un quinto argumento añade los
  ticks (F800, F801) y los saltos de las ranuras. `hwz80.c` tiene ahora `hwz80_ram()`.
- `tools/turf_sound_catalog.py [OUT.tsv]`: el catálogo. Tarda 1,5 min con 3 hilos.
- `tools/mame/probe_watch.lua`: `KOF_LATCH=1`.
- `tools/mame/probe_watch.lua`: `KOF_REPLY=1` escribe `reply.log` con las escrituras del latch y las lecturas de
  la respuesta, en el formato de `debug.log` (ciclo = tiempo × 12 MHz).
- `tools/mame/render_sound_commands.lua`: nueva variable `KOF_RENDER_PREFIX`, los bytes antes de cada entrada.
  - Por defecto `03,07`, como en KOF98 y Pulstar.
  - Turf usa `03`: 200-m1 no tiene byte de arranque, y su 07 es un modo de tempo.
- `tools/turf_render.py`: graba en MAME 0.264 las 186 órdenes y 0F.
  - Cada una va precedida del reinicio 03 y de una pausa.
  - Los bytes van uno por cuadro, como los manda 0x803F6.
  - Graba a 55 556 Hz con `KOF_YM_LOG=1`.
  - Tarda 2 min 40 s con 2 trabajos.
- `tools/turf_cut.py`: un FLAC sin pérdidas por orden.
  - Cada corte empieza en el byte de valor.
  - Al terminar borra el WAV en bruto.
  - Escribe un índice por tanda; `--reindex` lo rehace desde los FLAC.
- `tools/turf_loops.py`: mide los bucles sobre la grabación y escribe `loops.json` (§6).
- `tools/turf_pcma_busy.py`: cuánto tiempo suenan a la vez los seis ADPCM-A de cada canción (§7, caso 1).
- `tools/turf_pack.py`: el paquete del cartucho, `build/audio/turf/pack/wav64` (§6).
- `tools/turf_marks_check.py`: las respuestas de la tabla de `snd_proto.c` frente a las lecturas de una captura (§7).
- `src/audio/turf_sound.c`: el reproductor.
  - Usa la interfaz de `p3_sound.h`.
  - El lector de bucles VADPCM y la mezcla repartida son copia de `p3_sound.c`.
  - `make TF_SNDLOG=1` escribe en el log cada byte recibido.

## 6. Paso 4: el sonido grabado en el cartucho

### Qué se grabó

Se grabaron las 186 órdenes que usa el juego, más la moneda 0F. Las canciones 2C, 2E y 31 y los 255 efectos que no
se usan quedan fuera, igual que en el §2.

Tres órdenes no tienen nada que grabar:
- **1089, 108A y 108B salen mudas.** El driver las activa con el registro B0D a 00 (panorama y nivel a 0), así que en
  el arcade tampoco suenan. En el índice figuran como `silent`: ocupan sus ranuras y no reproducen nada.
- **El jingle del eyecatch no es de 200-m1.** Lo pide la BIOS con la orden 02 a su propio driver (sm1), en el cuadro
  288, antes de pasar al m1 del cartucho en el 748. En 200-m1 la orden 02 es la canción vacía. El cartucho ya lleva
  ese jingle en el logo (`neogeo-jingle.wav64`), así que no se añade al paquete.

### Formato de cada orden

- **Canales.** Va en mono si en la grabación L = R muestra a muestra: 140 efectos y la moneda. Son efectos de uno o
  dos canales ADPCM-A con panorama centrado. Ningún efecto sale solo por la izquierda o solo por la derecha. Van en
  estéreo los 19 efectos con L ≠ R (105C-105E, 1062, 1068-106E, 1071, 1072, 1077-107A, 1085, 1086) y las 15
  canciones.
- **Frecuencia.** Se remuestrea con el mismo convertidor de `p3_rate.py`, a razón exacta.
  - 24 000 Hz si solo hay ADPCM-A. El contenido del chip es de 18 518 Hz, así que todo queda por debajo de 12 kHz.
  - 32 000 Hz si hay FM, SSG o ADPCM-B.
- **Final.** Sin bucle, el corte acaba en la última muestra distinta de cero.
- **Bucles.**
  - El fichero contiene [0, inicio + periodo).
  - El periodo se lleva al múltiplo de 16 más cercano a la nueva frecuencia y se reproduce a 55 556 · L'/L Hz: el
    bucle dura lo mismo que en la grabación.
  - El inicio se lleva a un múltiplo de 32.
  - `p3_loopchk --fix` escribe el estado del decodificador en el punto de bucle.
- **Tamaño.** 31,0 MB: 18,7 MB de canciones y 12,2 MB de efectos. `turfmast-p1.z64` ocupa 39,0 MB.

### Bucles, medidos en la grabación (`tools/turf_loops.py`)

**Canciones que terminan.** 26, 28, 2D, 2F y 30 son jingles. Una pista sigue avanzando sin sonar, y por eso el
catálogo las tomó por canciones con bucle. Última muestra con sonido:

| Canción | Última muestra |
|---|---|
| 26 | 3,432 s |
| 28 | 7,664 s |
| 2D | 4,435 s |
| 2F | 11,830 s |
| 30 | 18,569 s |

2B y 33 también terminan, según el catálogo.

**Canciones con bucle.** Cada pista hace su propio bucle (§4, punto 3), así que dos vueltas se parecen pero no son
las mismas muestras. El bucle se mide así:
- El inicio es el del catálogo: los saltos atrás de las ranuras del driver.
- El periodo se mide sobre la envolvente de 1 ms. Se parte del periodo del catálogo (±50 ms) y se desplaza por la
  mediana de los desfases de bloque.
- El error es, en cada bloque de 2 s de la primera vuelta, el desfase que mejor lo alinea con la segunda vuelta.

Es el error de tiempo que se comete al repetir la primera vuelta:

| Canción | Inicio | Periodo medido | Catálogo | Error mediano / p90 / máximo |
|---|---|---|---|---|
| 22 | 1,562 s | 98,2661 s | 98,2362 s | 0 / 12 / 30 ms |
| 23 | 0,991 s | 94,4065 s | 94,3023 s | 1,5 / 5,5 / 37 ms |
| 24 | 0 | 108,3430 s | 108,3523 s | 4 / 21 / 90 ms (caso 3: las pistas no se dividen) |
| 25 | 2,086 s | 93,0014 s | 93,0642 s | 3 / 5 / 6 ms |
| 27 | 2,163 s | 14,3730 s | 14,3709 s | 2 / 5,2 / 7 ms |
| 29 | 2,356 s | 14,0292 s | 14,0272 s | 1,5 / 3 / 3 ms |
| 2A | 0,684 s | 35,0801 s | 35,0671 s | 2 / 3,4 / 5 ms |
| 32 | 3,468 s | 12,9557 s | 12,9483 s | 3 / 5,5 / 8 ms |

Los valores aislados de 30 a 90 ms salen en bloques con poca correlación (mínimo 0,23 en la 22 y −0,03 en la 24).
Un tick son 6 ms.

**Efectos con bucle.** 105C, 105D y 105E son una nota ADPCM-A que su pista vuelve a activar. El periodo no es un
número entero de muestras: se mide a la muestra, periodo contra periodo, desde el final del primero.

| Efecto | Periodo | Desfase mediano / máximo | Residuo máximo |
|---|---|---|---|
| 105C | 0,7073 s | 0,05 / 0,45 ms | 0,5 dB |
| 105D | 0,5395 s | 0 / 23,8 ms | 2,3 dB |
| 105E | 0,9291 s | 0,02 / 17,1 ms | 2,5 dB |

### Reglas en el cartucho (`src/audio/turf_sound.c`, leídas de 200-m1)

**Modo y valor.** Un byte menor que 0x20 es el modo. Algunos actúan en el acto:

| Byte | Rutina | Efecto |
|---|---|---|
| 02 | 2101 | Para la música y repone el volumen |
| 04 | 215D | Para música y efectos |
| 05 | 4C84 | Para la música |
| 06 | 504E | Para los efectos |
| 0C | 210F / 2115 | La palabra siguiente para los efectos que esa palabra empezó, en vez de sonar |
| 0F | 2156 | La moneda, por 507B. No cambia el modo |
| 03 | NMI | Reinicio: todo se para, modo 0, volumen entero |

Un byte de 0x20 en adelante es el valor, según el modo:

| Modo | Rutina | Efecto |
|---|---|---|
| 00 | 20D4 → 4FA3 | Canción, con el volumen del inicio de canción |
| 0A | 4F88 / 4D40 | Fundido |
| 10-1F | 2126 → 507B | Efecto `modo·256 + byte` |
| 07, 08, 09, 0B | — | El juego no los manda. Se registran si llegan |

**Efecto (507B).**
1. Se paran sus cuatro palabras de parada (5210). Solo 103C tiene: 108E-1091.
2. Cada pista pide ranura con la regla de 50DB, entre 8 ranuras:
   - Toma una libre (con grupo 0, en el acto; si no, sigue buscando).
   - Si encuentra una del mismo grupo puesta por otra orden: con prioridad menor que E, la pista se descarta; si no,
     termina esa pista y toma la ranura.
   - Si no hay libre, toma la ocupada de mayor prioridad ≥ E (la última entre iguales).
3. Una ranura queda ocupada durante el tiempo de pista de su orden. Es el `length` del modelo del catálogo:
   ≥ la última muestra con sonido, con una mediana de +48 ms.
4. El sonido va en el par de canales del mezclador de la ranura de la primera pista. Si esa ranura se reasigna o se
   para, el sonido se corta.

La tabla sale de las cabeceras de la ROM (`tools/turf_pack.py headers`, en `index.bin`): grupo, prioridad de cada
pista, número de pistas, palabras de parada y tiempo de ranura. Grupos de los efectos que se usan:

| Grupo | Efectos | Prioridad |
|---|---|---|
| 60 | 49 | 20 |
| 50 | 38 | 20 |
| 3 | 19 + 3 | 30 o 20 |
| 2 | 17 | 30 |
| 10 | 11 de dos pistas | 30 |
| Resto | 1 a 8 cada uno | — |

**Fundido 0A n (2185 → 4F88, 4D40).**
- F808 = 1.
- Paso = byte de 0x1500 + n, por 16 (FFFF si n = 0).
- F804 baja ese paso en cada pasada del bucle principal, una por tick: 71 928 ciclos del 68000. El cartucho cuenta
  los ticks con los 202 752 ciclos de cada VBlank.
- El nivel de la música es L × F805 / 255 (tablas 0x1400 y 0x1500, 2D5C). En el cartucho es el volumen del canal de
  música: F805 / 255.
- Pasos y duración desde FFFF:

| Fundido | Paso | Ticks | Duración |
|---|---|---|---|
| 0A 88 | 144 | 456 | 2,733 s |
| 0A A0 | 240 | 274 | 1,642 s |
| 0A C0 | 512 | 128 | 0,767 s |

- Comprobación contra una grabación: canción 27, y a los 5,1 s 0A 88, A0 o C0, frente a la 27 sola, en bloques de
  100 ms (§7).

### Construcción y prueba

**Construcción:**
```
python3 -I tools/turf_render.py
python3 -I tools/turf_loops.py
python3 -I tools/turf_pack.py
make turfmast-p1.z64 P1_PLAY=1
```
- `turf_pack.py` necesita `build/audio/p3/libsamplerate_ac64.so` y `build/audio/p3/p3_loopchk`, igual que
  `p3_rate.py` (`docs/P3_SONIDO.md`).
- El Makefile copia el paquete a `rom:/tf/` con `TF_SOUND`, que vale para turfmast con `P1_PLAY`. `TF_PACK` cambia
  el directorio del paquete.

**Prueba en ares** (`make TF_SNDLOG=1`, teclas reales).

Recorrido:
1. Logo y DIP.
2. Título (canción 30).
3. Moneda (0F) y START.
4. El hoyo, con las canciones y los efectos de selección.
5. Pausa y golpe.
6. En otra pasada, moneda y START del jugador 2: «MATCH PLAY FINALS».

Resultado:
- Sin errores: `TF SOUND 186 commands` y ninguna orden fuera del paquete.
- `KOF P2 TIME` por cada 1024 pasos:
  - played 20-25, dropped 0, ignored 0;
  - `snd_update` de 0,65 ms de media y 6,4 ms de máximo.
- La AI se quedó sin datos 13-14 veces, 690-710 ms en total. Coincide con pasos largos de la lógica: el paso medio ya
  era de 19,2-19,6 ms sin sonido, y el máximo de 144-199 ms.
- ares corre sin driver de audio, así que el sonido no se ha escuchado. Falta probarlo en la consola.

## 7. Desviaciones (con cifras)

1. **Caso 1: música y efectos comparten canales.** El reparto no es un canal 6 fijo.
   - El asignador 4A03 / 4389 (ADPCM-A: 480E, los seis bloques desde F907) da a cada nota un canal de su tipo.
     Primero uno libre (puntuación 2-3). Si no hay, el ocupado de mayor prioridad, siempre que sea ≥ la de la pista
     (49CA).
   - El canal 6 de los efectos aislados es solo el que elige el asignador cuando están todos libres.
   - Un efecto quita una nota a la música solo cuando suenan los seis ADPCM-A. Es entonces la nota de prioridad FC-FF
     (las de prioridad 00 no se le quitan). Después la música reparte sus notas entre los canales que le quedan.
   - Separar en las grabaciones «las notas del canal 6» no reproduciría eso, así que no se hace: 0 bytes y 0 coste de
     mezcla.
   - Lo que queda como desviación es el tiempo en que los seis ADPCM-A suenan a la vez (`tools/turf_pcma_busy.py`).
     Ahí, en el arcade, un efecto ADPCM-A cortaría una nota de la música:

| Canción | Seis a la vez | Canción | Seis a la vez |
|---|---|---|---|
| 22 | 28,2 % | 2A | 90,7 % |
| 23 | 44,6 % | 32 | 9,0 % |
| 24 | 19,3 % | 26 | 3,3 % (antes de terminar) |
| 25 | 43,4 % | 28 | 50,6 % (antes de terminar) |
| 27 | 43,1 % | 2F | 19,7 % (antes de terminar) |
| 29 | 61,8 % | 30 | 15,0 % (antes de terminar) |

   2B, 2D y 33 nunca llegan a seis. Los 9 efectos SSG compiten igual con el SSG de la música; no se ha medido.
2. **Caso 2: ticks perdidos con carga.** La música grabada aislada no pierde los ticks que perdería con efectos a la
   vez. Con 40 pares de efectos sobre la canción 30, las marcas se retrasan hasta 8,5 ms (§4).
3. **Caso 3: bucles.** Ver la tabla del §6: error mediano de 0 a 4 ms y máximo de 90 ms (canción 24).
4. **Fundidos.** Ganancia medida frente al modelo F805/255, en bloques de 100 ms:
   - **0A A0:** en los 50 cuadros que el juego deja antes de la canción siguiente, entre −1,6 y 0,0 dB.
   - **0A C0:** en los 37 cuadros antes del reinicio de la BIOS, entre −0,9 y +0,2 dB.
   - **0A 88**, usado una vez: dentro de 2 dB hasta −14 dB (2,1 s). Después el modelo baja más despacio que el
     arcade.
   - **Lo que el fundido no baja.** Al acabar el fundido, en el arcade siguen sonando a −15 dB las partes que no
     pasan por F805 (ADPCM-A y SSG en la canción 27). En el juego nunca se llega a oír: la orden siguiente (canción
     nueva o reinicio) llega antes del final.
   - **Tick.** El cartucho fija el volumen una vez por VBlank, que son 2,82 ticks. Eso añade como máximo 0,2 dB en
     0A C0.
5. **Tiempo de ranura.** Sale del modelo del driver, no de la grabación. Una ranura que el driver libera al acabar
   la pista mientras la nota sigue sonando se libera aquí a la vez que en el driver, pero el sonido grabado sigue
   hasta que otra pista toma la ranura.
6. **Pistas de un mismo efecto.** El sonido entero va con la primera pista. Si la segunda pista de un efecto de dos
   pistas pierde su ranura, la grabación no se recorta. Afecta a 17 efectos de dos pistas.
7. **Palabra de la moneda.** El driver guarda en la ranura de la moneda la palabra anterior (F81B y F81C no cambian
   con 0F). Aquí se guarda 000F. Solo importaría para una parada o un 0C de esa palabra, y el juego no los manda.
8. **Marcas** (punto 7, `tools/turf_marks_check.py`).
   - Respuestas de la tabla del carril A (`snd_proto.c`) frente a lo que leyó el 68000 en MAME:
     - `chain_boot`: 8 marcas, 1 lectura distinta, error máximo 1 cuadro.
     - `chain_hole1`: 3 marcas, 0 distintas.
     - `putt_holein` (`probe_watch.lua KOF_REPLY=1`, con la canción 2D de DOUBLE BOGEY y efectos a la vez): 3
       marcas, 1 lectura distinta, error máximo 1 cuadro (la marca 81 del cuadro 6348).
   - **Error máximo: 1 cuadro.**
   - Código que espera las marcas en 0x102EA2:
     - 0x7E302 (cuadros 1187-1220) y 0x7E402 (1226-1401): la pantalla de título.
     - 0x7B138: las pancartas de resultado del hoyo. Mientras 0x102EA2 ≠ 0 cuenta y parpadea, y A/B/C la saltan.
