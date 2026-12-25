# Pasar items y sprites al RSP: estudio (carril A)

Solo estudio: no hay código de producto. Las cifras de CPU salen de cprof en ares, tomado desde el estado de C a 94b0768 (w5 = cuadros 105384-105663; media por cuadro, CPU a 93,75 MHz). Las cifras de RSP son las de C (ares, contador de ciclos del RSP sin HALT; RSP a 62,5 MHz). Las de reutilización salen del host (play_s1).

## Recomendación

1. **Mover item_job + rdp_lspc_job al RSP (vía 1): no.**
   - En la CPU quitaría como mucho entre 0,2 y 0,4 ms por imagen en w5.
   - En el RSP costaría unos 2 ms por imagen.
   - El RSP tiene menos de 1 ms libre en el p95 de w5.
   - El hueco mínimo que haría falta es de unos 2,1 ms por imagen en el p95, con la imagen más cargada incluida. Hoy no existe.
2. **Antes que nada, medir por tramos rsp_rects (vía 2).**
   - No es para ganar CPU, sino porque con <1 ms libre en el p95 el RSP ya casi limita a 60 fps.
   - rsp_colour ya está casi en el mínimo.
3. **Reutilizar en la CPU lo que no cambia de una imagen a la siguiente (vía 3): sí, pero es ganancia modesta.**
   - Estimación: unos 0,3-0,6 ms por imagen en w5.
   - Ocupa unos 100 KB de RDRAM.
   - Exacta por construcción: se compara la entrada completa.
   - Antes conviene medir en N64 el acierto real en w5.

## 1. Qué hace hoy cada parte

| Parte | Dónde | Entrada | Salida | w5 por cuadro |
|---|---|---|---|---|
| parse_scb3 | CPU | SCB3 (0x8200-0x83ff) y la lista de sprites | act_n, act_y, act_rows (nact ≤ 381) | pequeño |
| sprite_items: ondiff, keep_a (keep_lines), chain_items, new_item_e | CPU | act, SCB2/SCB4, escrituras a mitad de imagen, lspc_win | items[] de 12 B, normalmente < 1000 | 322k ciclos lspc_build_path + 176k new_item_e + 71k chain_items (antes de 5466a9a, 4f1650c y 60cd408) |
| bucle de sprites (lspc_build_path) | CPU | items ordenados por sprite, escrituras SCB1 (sw) aplicadas por tramo de líneas | una llamada por item visible | incluido arriba |
| item_job | CPU | item, SCB1 del sprite (lee las palabras de las tiles que tocan sus líneas), tile_code_aa (contador de autoanimación, code_mask), 000-lo y zrun | lspc_job_t: lista de tiles {code, fila, pal, flip, vflip} | 137k ciclos (1,46 ms), ~255 jobs y ~925 tiles |
| rdp_lspc_job | CPU | job | registros de 32 B en búfer uncached: tiles de 4 en 4 (dirección de bloque fijada con spr_cache_pin, paleta renumerada con rpal) y después el job | 130k ciclos (1,39 ms), unos 490-740 registros (16-24 KB) |
| rsp_rects | RSP | registros (DMA de 16 en 16), ZROW/ZRUN por zoom (DMA de 256 + 512 B cuando cambia) | comandos del RDP: TLUT, 4 grupos de TMEM LRU, SET_TILE, syncs, TEXTURE_RECTANGLE por pieza | 3,74 ms por campo |
| rsp_colour | RSP | superficie de plumas 320×224 | colores de 32 bits | 1,71 ms por campo |

- En la fase 1 (ares, K3, media por imagen 1000-6400): items 0,84 ms y sprites 2,25 ms.
- En w5 (105384-105663): items 4,6 ms y sprites 4,6 ms.
- Cómo se han contado jobs y tiles:
  - jobs: ejecuciones de la instrucción de inicio de item_job;
  - tiles: ejecuciones de la rama "tile nueva" (seen);
  - ambas divididas entre los 280 cuadros.
- Dependencias:
  - sprite_items necesita act.
  - El bucle de sprites necesita los items y aplica las escrituras SCB1 por tramos. Por eso item_job lee la SCB1 tal como está en ese tramo.
  - rdp_lspc_job necesita los códigos de tile para fijar sus bloques en la caché de sprites, que está en la CPU: busca, carga, descomprime y aplica la política keep/LRU.
  - rpal numera las paletas por orden de primera aparición, y ese orden lo usa la pasada de color.

## 2. Qué trozo movería primero y por qué no sale

El candidato era item_job + rdp_lspc_job, es decir, pasar de la lista de items a los registros de rsp_rects. Esto es lo que tendría que leer el RSP:

- **SCB1 del sprite:** 128 B por job, en DMA, unas 255 DMA por imagen en w5.
- **000-lo/zrun:** ya los lee hoy.
- **tile_code_aa:** el contador y el modo de autoanimación; son constantes por imagen.
- **La dirección de cada tile en la caché de sprites:** esto es lo que lo impide.
  - La caché la gestiona la CPU: búsqueda, carga y descompresión de bloques que faltan, spr_cache_pin, keep entre imágenes.
  - Para fijar los bloques, la CPU necesita los códigos de tile.
  - Esos códigos son justo lo que calcula item_job (SCB1, recorrido por zoom y autoanimación).
  - Por tanto el recorrido se queda en la CPU, salvo que se fije un superconjunto de tiles (todas las de las filas del sprite). Eso cambia la presión y el LRU de la caché y los reintentos o divisiones de banda por caché llena. La imagen saldría igual, pero el camino sería otro y el riesgo, alto.
- **La tabla de bloques:** ~1-2 K entradas, de 4 a 8 KB. No cabe en DMEM (4 KB, con RECS, OUT, KTAB, ZROW, ZRUN y TTAB ya dentro), así que serían DMA por tile.

Lo único que se movería de verdad es dar formato a los registros y rpal. La CPU tendría que seguir entregando la lista de tiles con sus direcciones, que es prácticamente el registro de hoy.

## 3. Coherencia

- **La VRAM es viva:** el 68K sigue escribiendo mientras se construye, y las bandas se construyen desde el estado de inicio con el log deshecho. Además, las escrituras SCB1 se aplican dentro del bucle de sprites, tramo a tramo.
- **Foto estable:** el RSP tendría que leer una copia por job de las palabras SCB1 que use, o de la SCB1 entera del sprite:
  - copia: 255 × 128 B = 32 KB por imagen, unos 30-40k ciclos con su writeback;
  - writeback de la D-cache: unos 1000 data_cache_hit_writeback de línea, otros ~20k ciclos.
- La alternativa, writeback de la SCB1 entera (56 KB, unas 1750 líneas), cuesta más: unos 20-90k ciclos, más una copia porque la VRAM cambia.
- **Sincronización:** rpal y used_pal/kpal tendrían que volver del RSP antes de la pasada de color. Eso es posible si el color va detrás en la misma cola, pero alarga la ruta crítica del RSP.

## 4. Estimación por imagen

**w5:**
- CPU que se quita:
  - rdp_lspc_job sin la fijación de bloques ni rpal: unos 60-70k ciclos.
  - Construcción del job: unos 10k.
  - item_job se queda (hace falta para fijar los bloques).
- CPU que se añade:
  - copia y writeback de SCB1: 30-40k;
  - preparar y sincronizar: unos 5-10k.
- Neto en CPU: unos 20-40k ciclos (0,2-0,4 ms).
- RSP que se añade, contando instrucciones del recorrido más las DMA:
  - instrucciones de item_job en la CPU: unos 82k (el 60 % de 137k; el resto son esperas de caché);
  - en el RSP a ~1,3 ciclos por instrucción: unos 105k ciclos;
  - DMA: 255 × ~100 ciclos;
  - formato: unos 10k;
  - total: unos 130k ciclos de RSP, ≈ 2,1 ms.
- Aunque se moviera también el recorrido con fijación de superconjunto, la CPU quitaría como mucho unos 2,8 ms y el RSP añadiría unos 3 ms. El RSP rinde menos que la CPU en este código escalar con DMA: va a 62,5 MHz y la CPU a 93,75.

**Fase 1:** el coste de sprites es unas 0,43 veces el de w5 (2,25 frente a 5,2 ms):
- CPU neta: 0,1-0,2 ms;
- RSP: unos 0,9 ms.

## 5. Vía 2: abaratar rsp_rects y rsp_colour

- **rsp_colour:**
  - 71680 píxeles en 1,71 ms son 107k ciclos, unos 1,5 ciclos por píxel (un LLV por píxel y un SQV cada 4).
  - Está cerca del mínimo con este método. La única vía sería otro método, como TLUT del RDP a 16 bits, y no encaja con las 853 entradas de color de la tabla (rsp_colour.S, COLOUR_TABLE_BYTES).
- **rsp_rects:** 3,74 ms por campo y más del doble por imagen. Antes de tocarlo hay que medirlo por tramos:
  1. **Esperas al RDP:** RectsSend para y relanza el comando cuando el envío esperaría al RDP. Si ese bucle cuenta como RSP ocupado, una parte del coste no es trabajo del RSP, sino el RDP lleno; en consola sería otra cifra.
  2. **Esperas de DMA** de RECS (16 registros por DMA) y de ZROW/ZRUN por cambio de zoom.
  3. **Recorrido por líneas** de los jobs (JobLine).
  4. **Fallos de grupo de TMEM** (RectsGroup → carga): con 4 grupos LRU, cada fallo cuesta SYNC_LOAD, LOAD_BLOCK y SET_TILE.
  5. **Recargas de TLUT** y emisión de rects.
- Solo con esa medida se puede saber qué trozo vale la pena. Cualquier cambio en el flujo de comandos tiene que dar los mismos píxeles: CRC por imagen contra MAME.

## 6. Vía 3: reutilizar en la CPU lo que no cambia

**Medida en el host** con play_s1 (24391 builds; instrumentación temporal en lspc.c, ya quitada):

| Qué se compara con la imagen anterior | Iguales |
|---|---|
| Entrada act (nact, act_n, act_y, act_rows) | 20 % |
| Lista de items completa | 15 % |
| Items iguales a alguno de la imagen anterior | 70 % |
| Entradas de job iguales (item, líneas recortadas, SCB1 del sprite de 128 B, contador de autoanimación, code_mask) | 54 % |

- El 54 % es conservador: el contador de autoanimación se incluye para todos los sprites, y la x del item, que no influye en la lista de tiles.
- **w5 y w7 no están medidos.** Las capturas chain_game_s5 y s7 necesitan correr el host desde el encendido, unos 100k cuadros, más de 1 h, que es el límite. Se puede medir en N64 con una build de contadores que solo compare, sin cambiar la salida.

**Qué se reutilizaría:**
- la lista de tiles del job (el recorrido de item_job), por sprite, si la entrada completa es igual;
- no los registros: las direcciones de la caché hay que fijarlas cada imagen (keep/LRU), y rpal depende del orden de toda la imagen.

**Ahorro:**
- recorrido medio: ~540 ciclos por job (137k entre 255);
- comparación de 128 B de SCB1 más la clave: unos 150 ciclos por job;
- con un 54 % de aciertos: (540 − 150) × 0,54 × 255 ≈ 54k ciclos ≈ 0,6 ms por imagen en w5. Con un 30 %, unos 0,3 ms;
- los fallos pagan la comparación, unos 150 × 0,46 × 255 ≈ 18k ciclos, ya descontados en la cifra.

**Memoria:** por sprite, clave y hasta 32 tiles de 8 B: 381 × ~270 B ≈ 100 KB de RDRAM normal. No sale de la caché de sprites.

**La lista de items:** reutilizarla entera solo vale si act, SCB2/SCB4 y las escrituras son iguales, que en la fase 1 es el 15 %. No sale a cuenta.

## 7. Riesgos y cómo se probaría igual imagen a imagen

- **Vía 1:**
  - dos caminos de fijación de la caché;
  - fallos de caché llena distintos;
  - coherencia de la foto SCB1;
  - el RSP sin margen;
  - prueba: el flujo de registros del RSP comparado palabra a palabra con rdp_lspc_job en una build de comprobación, más los CRC por imagen.
- **Vía 2:**
  - prueba: comandos del RDP distintos pero mismos píxeles, con CRC por imagen contra MAME (boot_vid, play_s1 hasta unos 6000);
  - cada cambio, con una build A/B del mismo commit base.
- **Vía 3:**
  - una build de comprobación que, en cada acierto, recorra también desde cero y compare la lista de tiles (assert);
  - test aleatorio en el host del comparador;
  - boot_vid, play_s1 con CRC hasta unos 6000 y check_native;
  - medir aparte las imágenes con bandas y sin bandas.
- **Plan por pasos, cada uno comparable con la versión anterior:**
  1. contadores en N64 del acierto en w5 y w7, sin cambiar la salida;
  2. caché de listas de tiles con la build de comprobación;
  3. medida en la fase 1 y estimación en w5 con cprof.
