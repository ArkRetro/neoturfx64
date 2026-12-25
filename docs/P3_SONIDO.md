# P3: sonido por órdenes

El método de Metal Slug X64 (docs/AUDIO_JUEGO.md de ese repositorio) adaptado a Pulstar. Cada orden que el 68000
escribe en el latch de sonido (0x320000, rutina 0x1218, pc 122C) se graba aislada en MAME 0.264 desde la ROM del
usuario y la reproduce el mezclador de libdragon. El Z80 no se ejecuta. Las reglas del driver (089-m1, "Ver 2.0 by
Mr.Pac h Ber.02/02/14", docs/AUDIO.md P1-P3) para las órdenes que manda el juego están en `src/audio/p3_sound.c`.
Las grabaciones y los datos derivados no van a git (`build/audio/`).

## 1. Órdenes

Fuente: la tabla de tipos del driver (0x5175 + orden, despacho en 0185) leída por `tools/pulstar_sound_driver.py`,
más las escrituras del latch en las capturas.

| Orden | Tipo en el driver | Uso en P3 |
|---|---|---|
| 00 | sistema, 0BC2 | nada (el NMI la ignora) |
| 01, 02 | sistema | solo las manda la BIOS (pc C1xxxx); en P3 no hay BIOS |
| 03 | sistema, 0D1F | reinicio: silencio y FE30 = FE31 = FF (música y efectos apagados) |
| 07 | sistema, 0DA3 | FE30 = FE31 = 0: encendido |
| 7F | tipo 5, 08AF (registro 0x4445, prioridad 0) | la moneda (FM/SSG); la mandan el juego (pc 05F4) y la BIOS (pc C129FC) |
| 80-91 | ADPCM-B (mapa 0x5275, registros de 26 B en 0x4867) | música |
| B1-B9 | ADPCM-B | voces y jingles de 1,51 s |
| C0-FF | ADPCM-A (mapa 0x52B5, registros de 11 B en 0x4507) | efectos |

Las secuencias (tipo 2) están todas vacías. El resto de órdenes no aparece en las capturas; `p3_sound_cmd` las
cuenta como ignoradas y lo avisa una vez.

**Qué órdenes puede mandar el 68000** (no solo las de las capturas). Escrituras de 0x320000 en la P-ROM: 7F
inmediato (pc 05F4) y la rutina 0x1218 (pc 122C, d0). Sus 278 llamadas: 274 con d0 inmediato (03, 07, 88-90,
C0-FF) y 4 desde tablas de la ROM: 0x11B54 (D8-DA), 0x17FD0 (E1, E8, E9), 0x36A60 (B0-B9) y 0x36462 (80-87, 91,
FF, índice `[0x101320]`). En esta última el índice 0 leería 0x36461 = 0x18 (el último byte del `jmp 0x1218`
anterior), la orden de sistema `18 n`. Ninguna captura la tiene; falta probar que 0x101320 nunca vale 0 ahí (pendiente).

Si llegara, P3 ignora el 18 y el byte siguiente, que es su parámetro (01D4), y no para nada. El 03 anula esa espera.
Lo mismo con 0A, 0E, 14 y 19. La respuesta al 68000 es la del driver, (FE99) | 80, y la da `snd_proto.c`.
Comprobado en ares (p3test, `07 18 C0 C1 18 03 07 C2`): suenan C1 y C2; C0 se toma como parámetro. BIOS (sp-s2): 01, 02, 03, 07 y 7F (pc C129FC, la moneda).

**7F, sacado del driver (08AF).** Guarda la orden en FE3A; si es `[0x52F5]` (= 7F) pone FE40 = 4 y se salta la
comprobación de FE31: suena aunque los efectos estén apagados (antes del 07). Si ya suena un efecto de tipo 5
(FE18 ≠ 0) y su prioridad FE19 es menor que el byte 0 del registro nuevo, la orden se descarta; 7F es el único de
tipo 5, con prioridad 0, así que una 7F nueva lo reinicia. Usa FM/SSG (2912 con 5, 6, 7) y no toca las ranuras de
ADPCM: en P3 tiene su propio canal del mezclador (4). El 03 lo corta. Grabación con el método de las demás
(`tools/p3_render.py 7F`, ventana de 5 s, corte en el último sonido): 1,034 s (61 cuadros), L = R.

**Bucles, sacados del driver.** Cuando el ADPCM-B llega al final (EOS), el driver lo reinicia desde loop_start
hasta loop_end. Esos campos y el indicador de bucle son del registro de la orden. `tools/p3_pack.py` toma el
periodo de las propias reactivaciones (key-on, reg 10 = 0x80) del driver en la grabación; no se elige a ojo:

| Orden | Introducción | Cuerpo del bucle |
|---|---|---|
| 80 | — | 48,030 s |
| 83 | 46,03 s | desde 3 350 528 |
| 8C | 19,62 s | 63,987 s |
| 8D | 6,03 s | 33,605 s |
| 8E | 10,0 s | 53,99 s |
| 91 | 4,01 s | 16,091 s |

- 81, 82, 84-87 y 8A tienen bucle completo.
- 88, 89, 8B, 8F y 90 no tienen bucle.
- FF es ADPCM-A con repeat = FF: se reinicia siempre.

**Canales y prioridades, sacados del driver.**
- **ADPCM-B (04C3).** Un solo slot (FCD0). Se rechaza mientras FE31 ≠ 0. Si suena algo más importante (byte 0 menor),
  la orden nueva se descarta. Todos los registros tienen byte 0 = 0, así que una orden nueva siempre sustituye a la
  anterior.
- **ADPCM-A (01F5 → 0376).** Tres slots (FBEC, FBF5, FBFE = canales 3, 4 y 5 del YM2610). Se rechaza mientras
  FE31 ≠ 0. Se toma el primer slot libre. Si no hay, el primero cuya prioridad (byte 2) sea ≥ la nueva (menor = más
  importante). Si tampoco hay, la orden se descarta.
- **Cuándo se libera un slot ADPCM-A.** Cuando el driver ve el EOS de su canal (reg 1C, sondeado en cada IRQ). En P3
  es el tiempo "busy" medido en la grabación (key-on → reset del flag), contado en fotogramas del arcade
  (59,185606 Hz) desde la orden.

## 2. Tamaño

Todo es mono: cada registro va panoramizado a ambos lados, y L == R en las 91 grabaciones. VADPCM ocupa 9 B por
cada 16 muestras.

| Frecuencia | Total |
|---|---|
| 55 556 Hz | 29,1 MB (34,7 MB empaquetado, con las introducciones) |
| 48 kHz | 25,1 MB |
| 32 kHz | 16,7 MB |
| 24 kHz | 12,6 MB |
| 18,5 kHz (nativa) | 9,7 MB |

La ROM de hoy ocupa 25,7 MB, de los que vrom.bin (8,4 MB) sobra con P3. Con 55 556 Hz mono queda en ≈ 52 MB, que
cabe en 64 MB.

**En el cartucho: 32 kHz mono** (`tools/p3_rate.py` a partir del paquete de 55 556 Hz; 20,0 MB). Se eligió porque
la actualización del mezclador cuesta 0,45 ms menos por fotograma en ares en la misma ventana (regla: 32 kHz si ahorra
0,3 ms o más). El contenido es de 18,5 kHz (ADPCM-A, y ADPCM-B con delta_n = 21845). Lo que hay por encima de 16 kHz
son imágenes del muestreo: el 0,30 % de la energía en la fase 1.

**Remuestreo** (libsamplerate de audioconv64, el mismo convertidor SINC_BEST_QUALITY):
- Sin bucle: razón exacta 32000 / 55556.
- Con bucle: el bucle de VADPCM en libdragon tiene que ser de tramas enteras de 16 muestras. Pasos:
  1. Se toma la longitud L medida a 55 556 Hz (las reactivaciones del driver; si p3_pack.py la había llevado a la
     rejilla de 16 con el hueco en silencio, la de antes).
  2. L' es el múltiplo de 16 más cercano a L·32000/55556.
  3. El archivo se remuestrea con la razón exacta L'/L y se reproduce a 55556·L'/L Hz.
  4. Esa frecuencia va en la tabla FREQ de index.bin, porque la cabecera WAV64 solo guarda un entero, y
     `p3_sound.c` la pone en el `waveform_t`.
  5. El inicio del bucle pasa al siguiente múltiplo de 16. Como el bucle es periódico, [s', s'+L') suena igual que
     [s, s+L').
- Resultado: el bucle dura lo mismo que el del driver. La única aproximación es la del `float` de libdragon
  (≈ 3·10⁻⁸, unos 2 µs en un bucle de 48 s).
- Frecuencias entre 31 999,80 y 32 000,46 Hz. Ejemplos: 80 2 668 698 → 1 537 152 muestras a 31 999,8803 Hz;
  FF 704 051 → 405 536 a 32 000,4631 Hz.

## 3. Código

- `src/audio/p3_sound.h/.c`:
  - `p3_sound_init()` arranca `audio_init` y `mixer_init(4)`: canal 0 ADPCM-B y canales 1-3 los slots ADPCM-A.
  - `p3_sound_cmd(uint8_t)` aplica las reglas de arriba.
  - `p3_sound_frame()` se llama una vez por paso de la lógica.
  - `p3_sound_update()` hace `mixer_poll` hacia la AI.
  - Hay un `wav64_t` por cada par (orden, canal), porque un `wav64_t` tiene una sola posición de fichero.
  - El bucle es el del propio fichero (`--wav-loop-offset`); `wav64_set_loop` lo pisaría con el fichero entero.
- `tools/p3_render.py`: graba en MAME cada orden aislada (`render_sound_commands.lua`, KOF_YM_LOG=1).
- `tools/p3_pack.py`: corta, alinea a 16 muestras, mide busy y bucle, y genera WAV64 e index.bin
  (rom:/p3/index.bin: "P3SN", frecuencia, 256 × `>BBBBII`).
- `tools/mame/p3_phase1.lua`: repite las entradas de una captura y registra:
  - escrituras del latch del 68000 (watchpoint, debug.log P3W/P3F);
  - lecturas del Z80 (cmds.tsv);
  - escrituras al YM2610 (ym.log);
  - tiempo de cada fotograma (frames.tsv).
- `tools/p3_sim.py`: las reglas de P3 en Python sobre las escrituras de esa partida, mezcladas con los WAV, contra
  el `-wavwrite` de MAME.
- `tools/p3_seq.py`, `tools/p3test.mk`, `src/p3test.c`: cartucho de prueba que reproduce las escrituras de la partida
  fotograma a fotograma y mide el coste.

## 4. Resultados (fase 1, chain_play_s1, fotogramas 6000-9000)

**Orden y momento.**
- De 330 órdenes reproducidas, en 322 el driver activó (key-on) el mismo canal que eligió P3.
- En las 8 restantes el driver eligió otro slot libre. Son efectos C0/CD en los que el slot se liberó a menos de un
  IRQ (18,4 ms) de distancia: el EOS se sondea cada IRQ y P3 cuenta el busy en fotogramas.
- La latencia del key-on respecto a la grabación aislada tiene mediana 0,09 ms (−0,62 a +0,78 ms): es la fase del IRQ
  del Z80.
- Descartadas por la regla: 6. En 1 de ellas el driver sí activó un canal ADPCM-A en los 20 ms siguientes.

**Audio.**
- Sonoridad cada 10 ms, |P3 − MAME|: mediana 0,12 dB, percentil 90 0,88 dB, percentil 99 2,61 dB.
- La forma de onda no es idéntica muestra a muestra. Las reactivaciones del ADPCM-B caen en fases distintas del
  remuestreo de MAME, y el ADPCM-A arranca en la fase del IRQ. Por tramos de 0,5 s alineados, el residuo tiene
  mediana −8,7 dB.

**Coste en ares** (`p3test.z64`, 55 556 Hz, 4 canales; `p3_sound_update` incluye la espera síncrona del RSP en
`mixer_poll`):
- Media de 0,8 a 1,7 ms por fotograma según cuántos canales suenan.
- Máximo 4,3 ms (el primer fotograma, que llena los 4 búferes).
- Sin huecos en la AI tras el arranque.
- Montón estable (55 648 B).
- Metal Slug X64, a 24 kHz: 0,84-0,90 ms de media y 3,31 ms de máximo.

## 5. En el cartucho jugable (P2, `make pulstar-p1.z64 P1_PLAY=1 P3_PACK=…/pack32`)

**Integración:**
- `kof_main.c` (KOF_P1_PLAY): `p3_sound_init` sustituye a `audio_init`. Va después del logo, que cierra su propio
  mezclador; la pantalla de DIP no usa audio.
- `src/native/p1_n64.c` llama en cada paso a `p3_sound_frame` y `p3_sound_update`, y también a la actualización
  mientras espera el VI.
- Los comandos llegan por `p3_sound_cmd`, la implementación real, que sustituye a la débil y vacía de `p1hw.c`.
- Sin Z80 ni YM2610: rom:/vrom.bin no va en el cartucho.
- La cabecera declara FlashRAM (`--savetype flashram`).
- `KOF P2 TIME` informa cada 1024 pasos de:
  - el paso y la actualización del sonido (media y máximo);
  - las órdenes reproducidas, descartadas e ignoradas;
  - los contadores de la cola de la AI (§7);
  - las IRQ2.

**Orden de código:** el Makefile lo aplica siempre; sin `build/native/pulstar_p1_layout.ld` (`tools/p1_layout.sh`) la compilación se
detiene, salvo con P1_NOLAY=1. Pasos: un enlace sin orden, `tools/icache_refit.py --fill` sobre él y otra vez el enlace.

## 6. Bucles que no empiezan en 0

80-87, 8A, 8C-8E, 91 y FF. El lector VADPCM de la libdragon instalada no los sabe repetir:

- al llegar al final exige `loop_len == len` (bucle del archivo entero): en ares 8A se paró ahí al final de su
  primera vuelta (25 s), con un assert;
- para volver al inicio del bucle usa `SEEK_CUR` sin `base_offset`;
- después de una lectura que acaba justo en el final, el mezclador lee desde el inicio del bucle sin buscar (solo
  fuerza la búsqueda para un bucle desde 0). Eso hace saltar «invalid read past end».

Las pruebas anteriores no llegaron a una vuelta completa de ninguno; no es que el fallo pasara inadvertido. En la
de la fase 1 (§4, cuadros 6000-9000 y 600 más):

- 80 se manda en 7000 y otra vez en 7631, 10,7 s después, antes de su final (48 s);
- FF entra en 8291 y suena 22,1 s, de los 25,3 s hasta su primera costura;
- 8A entra en 8718 y suena 14,9 s, de 25,3 s.

Las ventanas de P2/P5 en ares eran de 300 a 1500 pasos, como mucho 25 s.

`p3_vadpcm_read` (src/audio/p3_sound.c) envuelve el lector. En cada lectura desde el inicio del bucle:

1. espera al RSP;
2. repone `loop_state`;
3. busca con `SEEK_SET` en `base_offset` + inicio / 16 · 9;
4. lee como una lectura normal, con `loop_len` = `len` durante la llamada.

Dos condiciones de los datos, que comprueba y arregla `tools/p3_loopchk.c --fix` (lo llaman `p3_rate.py` y
`p3_pack.py`):

- `loop_state` debe ser el estado del decodificador en el inicio del bucle en la primera pasada; audioconv64 lo deja
  a 0, unas decenas de muestras distintas tras la costura;
- desde el inicio, las lecturas de 32 muestras no pueden pasar del final de los datos. Se añade una trama de ceros
  si hace falta; se decodifica más allá del final y se descarta.

El inicio del bucle va además a un múltiplo de 32 (`p3_rate.py`). Desde una trama impar, `dfs_read` pierde la fase
de 2 bytes del DMA y copia por la caché de la CPU. El RSP decodifica lo que hay en la RDRAM, que es basura: en ares
salía ruido saturado en 83 y FF.

Comprobación:

- **host** (`p3_loopchk`, decodificador de referencia de la libdragon): las 14, segunda vuelta igual a la primera
  en todas sus muestras, y datos suficientes;
- **ares** (`make -f tools/p3test.mk P3_LOOPCHK=1`): las 8 muestras del inicio del bucle en la primera pasada y en
  cada vuelta, iguales a las del host. Vueltas comprobadas: 8A dos (una de ellas por el camino sin búsqueda), 91
  dos, FF ocho y 83 la primera pasada.

## 7. La cola de la AI: contadores, prueba larga y dos redes (938962c, sonido a tirones tras 20 min en consola)

**Síntoma** (N64 con SummerCart 64, demo): bien al principio y luego cortes continuos, sin cambio de tempo ni de imagen.
**No reproducido y sin causa confirmada.** Los contadores y las dos redes de abajo no son un arreglo demostrado de ese fallo.

`p3_sound_stats` (el antiguo `starved` casi no podía saltar):

- `ai_dry`: actualizaciones que encuentran la AI parada (estado, bit 30); `dry_ticks`: cuánto duró;
- `depth_min`: lo mínimo que quedaba en la cola. Se cuenta con el periodo exacto del DAC y se ajusta en cada actualización
  con lo que le queda a la AI de su búfer (AI_LEN), módulo un búfer: sin eso el reloj de la CPU y el del DAC se separan
  (en ares, unos 0,5 ms cada 1024 pasos);
- `resync`: todos los búferes contados como dados y la AI con sitio (bit 31 a 0);
- `kof_mixer_badpos`: mezclas que no dejaron un canal en su posición + pasos · muestras.

En el panel L+R: `SON. C<ai_dry> <ms>MS COLA<ms> R<resync> P<badpos>`, desde que se abre el panel.

**Medidas:**

- anfitrión, 95 000 pasos sin mando: la demo repite las mismas órdenes cada 19 084 pasos; ninguna música llega a su bucle;
- ares, 938962c con contadores, 65 536 pasos (18,5 min de N64; el tope de una hora de pruebas no dio para los 25):
  `ai_dry` 8, todos en el arranque; ninguna orden descartada; montón fijo desde el paso 3072; las muestras de cada ciclo
  de la demo, en número, iguales a las del anterior (a menos de 2 búferes). `depth_min` de esa pasada es anterior al ajuste
  con AI_LEN: no usar sus valores;
- modelo en el anfitrión (los `p3_sound.c` y `audio.c` reales contra una AI simulada, 30 min):
  - un paso de hasta 65 ms de más no seca la cola; con 70 sí, y se rellena sola. Todos los pasos 100 ms más largos
    tampoco la secan. Pasos largos no explican cortes continuos;
  - una interrupción de la AI perdida con todos los búferes dados dejaba el sonido mudo para siempre (mudo, no a tirones);
  - una lectura falsa del estado da un salto suelto y se corrige; no persiste.

**Redes:**

1. con la cola «llena» para libdragon y sitio en la AI, `audio_write_begin` la vuelve a mirar en vez de esperar una
   interrupción que quizá no llegue. En el modelo, con un 2 % de interrupciones perdidas, ni un hueco;
2. `tools/patch_mixer.py`: si la posición de un canal no es la pedida, se cuenta y se pone. Una mezcla dada por acabada
   antes de tiempo repetiría trozos con el tempo correcto; no se ha visto nunca. No se mira en la mezcla que llega al final o
   al bucle de un sonido entero en memoria, donde el microcódigo vuelve atrás.

**Puertas:** ventana w5 contra 938962c: 591 búferes mezclados iguales (`P3_PCMHASH=1`), 541 pasos de `P1_HASH` iguales.

**Pendiente (solo consola):** 20-25 min de demo y foto del panel L+R mientras se oyen los cortes:

- C sube: la AI se queda sin muestras (COLA cerca de 0);
- C quieto y P sube: la mezcla no acababa a tiempo;
- C y P quietos, R sube: interrupciones de la AI perdidas;
- todo quieto: las muestras llegan mal (lectura del cartucho o VADPCM) o el fallo está después de la mezcla.
