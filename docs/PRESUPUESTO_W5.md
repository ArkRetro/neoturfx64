# Presupuesto de la fase 5 (w5)

Base: perfil KOF PROF de C sobre 94b0768. Son los cuadros 105479-105519: 41 cuadros, con los picos de 105494/5, y
16170 muestras de 100 µs. Se reparten 33,99 ms/cuadro entre las 1000 entradas principales; ~5,4 ms quedan fuera de
ellas, sin atribuir. Medias de la ventana w5 (KOF FT): cpu 20,7, vídeo 11,25, z80 2,5, nhw 4,1, unos 32 ms por
cuadro. Los 41 cuadros del perfil pesan algo más que la media, porque recogen los picos. Las cifras marcadas con
**(est.)** son estimaciones, no medidas.

## 1. Reparto por grupo (ms/cuadro, perfil p5)

| Grupo | ms | Funciones principales |
|---|---|---|
| Vídeo en la CPU | 13,30 | lspc_build_path 4,08 (de ello, el bucle de la 96ª por línea, 1,91), new_item_e 2,12, rdp_lspc_job 2,10, item_job 1,90, colour_prepare 0,66, chain_items 0,64, parse_scb3 0,31, n_extra 0,24, rdp_lspc_run 0,24, spr_cache_pin 0,13, fix_emit_rows 0,12 |
| 68K nativo | 9,09 | C40E 1,07, C39C 0,82, C174 0,37, 11640 0,32, 45DA 0,25, 4796 0,22, C63C 0,19, C2DC 0,16, nat_w16_bus_c 0,38; el intérprete exacto (ix_*, opcode_at, nat_exact_r, nat_find, nat_cp_find, set_sr) ~3,2 |
| Planificador | 3,22 | ns_pos 1,50, tl_periodic 0,51, ne_add 0,38, n_step 0,17, tl_add 0,13 |
| Copias a VRAM | 2,32 | nhw_vram_run_copy 1,43, nh_vrun 0,89 |
| Sonido (Z80 + YM2610) | 2,30 | ym2610_generate_ev_block 0,47, z80_exec 0,40, z_run 0,18 |
| Registro del banco | 1,29 | _vfprintf_r, __sfvwrite_r, isviewer_write; KOF_FRAME_LOG y KOF PROF, que no van en la release |
| mem* sin atribuir | 0,97 | memset 0,47, memcpy 0,36 |
| Bus nhw, cachés, superposiciones | 1,38 | write16/read16/nhw_w16 0,58; writeback para el RSP 0,41; aplib 0,29 |

## 2. Lo ya hecho desde 94b0768

| Cambio | Ahorro en w5 | Base de la cifra |
|---|---|---|
| keep_lines (4f1650c) | −1,4 a −1,7 **(est.)** | quita el bucle de 1,91 ms de la 96ª por línea; queda el bitmap incremental |
| new_item_e por tramos (5466a9a) | −0,7 **(est.)** | 69 k ciclos/cuadro contados en w5 |
| recorte a la banda (60cd408) | −0,1 a −0,3 **(est.)** | fase 1: −0,18 ms de vídeo en cuadros con banda |
| intérprete: caché de decodificación (b94cdbb), una búsqueda (d609e6c), MAXSPAN 160 (05d9ea8) | −1,4 a −2,0 **(est.)** | s5: de 3,73 M a 2,17 M instrucciones interpretadas (−42 %) sobre ~3,2 ms |
| hand de 45DA (49a863e) | −0,1 **(est.)** | 0,25 ms en p5 |
| VRAM: tiradas iguales (422bf42) y máscaras (6fea831) | −0,6 a −1,0 **(est.)** | el 62 % de las tiradas y el 75 % de las palabras, iguales; pendiente de ares |
| **Total** | **−4,3 a −5,8 (est.)** | |

Quedan unos **26-28 ms** en los cuadros del perfil (34,0 − 5,0 − 1,3 de registro). Sobre la media de la ventana,
la estimación es de **25-26 ms**.

## 3. Las cinco partidas más grandes que quedan

1. **Montaje del vídeo en la CPU, ~9,5 ms** (lspc_build_path, new_item_e, item_job, rdp_lspc_job, chain_items,
   colour).
   - Inevitable: cumplir el límite de 96 sprites por línea, los tramos de cada sprite y la fijación de cada tile en la
     caché de sprites.
   - Sobrecoste: todo se rehace cada cuadro, aunque el 54 % de los trabajos y el 70 % de los items son iguales al
     cuadro anterior (dato de la fase 1).
   - Cambio: reutilizar la lista de tiles y, si se puede, la salida de rdp_lspc_job de los trabajos iguales. Ahorro
     de 0,3-0,6 ms **(est.)** con solo la lista; hasta 2-3 ms **(est.)** reutilizando también la salida.
   - Pendiente de los contadores de w5/w7, con la ROM pulstar-reusestat-end-cdd0e73.
2. **68K nativo, ~7 ms**, tras restar el intérprete.
   - Inevitable: la lógica del juego.
   - Sobrecoste: accesos al bus, consultas de página de ROM, puntos de control y entradas y salidas del código
     generado.
   - Cambios: hand fundido C2DC-C39C (0,25-0,35), bank_w en línea (0,1-0,2), retoque de C40E (0,1-0,2) y una consulta
     de página por tanda en el generador (0,1-0,15). Total 0,6-0,9 **(est.)**.
3. **Planificador, ~3,2 ms.**
   - Inevitable: poco; saber cuándo toca cada evento.
   - Sobrecoste: aritmética de tiempo de 64 bits con la fracción APC en ns_pos/tl_periodic/ne_add; neo_sched.c:25-31
     y 782-807 se llevan la mayor parte.
   - Cambio: tiempos relativos de 32 bits dentro del cuadro, o posiciones cacheadas entre eventos. Ahorro de 1-2 ms
     **(est.)**, sin tocar la cadencia.
   - Es de B (nsched y los ficheros de neo_sched).
4. **Copias a VRAM, ~1,4 ms** tras las dos propuestas.
   - Inevitable: ~0,6 ms de fallos de caché en VRAM y origen.
   - Sobrecoste: el despacho de nh_vrun por operación y la llamada de nh_vbatch.
   - Cambio: la tirada de copia entera en línea dentro de NHV_COPY. Ahorro de 0,2-0,3 **(est.)**.
5. **Sonido, ~2,3 ms.**
   - Es inevitable con el Z80/YM exacto que se eligió. El sobrecoste es pequeño (el bucle ocioso ya se salta). Ahorro ~0.

Fuera de estas cinco: los ~5,4 ms sin atribuir del perfil y los 0,97 ms de mem*. Hay que asignarlos con más entradas
en KOF PROF antes de decidir sobre ellos.

## 4. Conclusión

Sumando todo lo de arriba, en la media de w5:
- con lo ya hecho, 25-26 ms;
- con reutilización solo de la lista, 68K, planificador y VRAM, unos 21-23 ms;
- reutilizando también la salida del vídeo, unos 19-21 ms.

**16,9 ms no se alcanzan en w5 solo con optimizar la CPU sin perder fidelidad.** La CPU no tiene en quién apoyarse:
según docs/RSP_ITEMS.md, al RSP le queda menos de 1 ms libre en el p95, y no hay otro procesador. Para llegar haría
falta un cambio de arquitectura. La opción realista es la reutilización completa del vídeo entre cuadros, que solo
merece la pena si los contadores de w5/w7 confirman tasas de acierto como las de la fase 1. Por eso el orden
propuesto es:
1. Lanzar los contadores de w5/w7.
2. El planificador (B).
3. La reutilización del vídeo.
4. Los ajustes de 68K y VRAM.

## 5. Reutilizar también los registros de rdp_lspc_job: revisión de los 2-3 ms

La contradicción con docs/RSP_ITEMS.md se resuelve así: un registro tal cual **no** se puede reutilizar, porque
fija las direcciones de la caché de sprites y numera las paletas por orden de aparición en esa imagen. Solo vale
volviendo a fijar los bloques y numerando las paletas de forma estable. Los 2-3 ms suponían saltarse ambas cosas, y
eso no se puede.

**De qué depende cada campo.** Un registro son 32 B por cada 4 tiles, más la cabecera.
- Cabecera: sprite n, visible, x, y, s0/s1, zx, zoom_y, filas y las direcciones de zoomy/zrun (constantes). Sale del
  item (SCB2-4) y de la ventana de líneas [a,b), que es la de la banda (lspc_win).
- Palabra A de cada tile: el índice de tile, que depende de la ventana y del zoom, y la **dirección física del grupo
  de 4 en la caché** (spr_cache_pin, el slot del bloque code/KOF_SPR_BLOCK_TILES).
- Palabra B: flip, vflip, el código (SCB1, el contador de autoanimación si el tile anima, code_mask) y **rpal(pal)**.
  rpal es el número que la imagen da a la paleta la primera vez que aparece, así que depende de todos los trabajos
  y tiradas anteriores de la misma imagen.

**Qué hay que comprobar.**
- Entradas: las mismas que hashea KOF_REUSE_STAT (el item, a/b, las palabras SCB1 y el contador de autoanimación),
  comparadas de verdad y no por hash.
- Direcciones: fijar cada bloque distinto del registro, cosa obligatoria en cualquier caso, y comparar la dirección
  que devuelve con la guardada. Equivale a un contador de versión por slot, y no hace falta añadirlo.
- Paletas: con la numeración actual **no basta** un contador por paleta, porque el número cambia con el orden de la
  imagen. Habría dos opciones:
  - (A) volver a numerar y reescribir B en cada tile;
  - (B) una numeración estable entre cuadros, que el color siga respetando, con un contador de época que suba al
    compactar. Con (B) basta comparar la época y una lista de paletas por registro.
  - El cambio de numeración no se ve en la imagen, pero toca colour_prepare (las paletas que ya no se usan) y hay que
    comprobarlo con las CRC.

**Coste que queda en un acierto.**
- Fijar los bloques: uno por bloque distinto, frente a la comprobación por tile de hoy (rdp_lspc.c:175, 0,56 ms en
  p5).
- Palabra B: con (A), rpal y la reescritura por tile (rdp_lspc.c:165, 0,40 ms en p5); con (B), una por paleta.
- Comparar las entradas: unas 2 palabras de SCB1 por tile.
- Copiar los 32 B de cada 4 tiles al búfer no cacheado.
- Lo que se ahorra: item_job entero (1,90 ms en p5) y, de rdp_lspc_job (2,10), ~30 % con (A) y ~70 % con (B).

**Porcentaje reutilizable de verdad.** Los datos de la fase 1 solo dan entradas iguales: el 54 % de los trabajos y
el 70 % de los items. No dicen cuántos registros salen idénticos. Para no lanzar la partida dos veces, la build de
contadores lo mide ya.
- ROM: /tmp/claude-0/-home-user-metal-slug-X64/804c143c-3a6f-5233-84b0-807dc4f0a010/scratchpad/pulstar-reusestat2-5650008.z64.
  Commit 5650008, con src/native/nhw.[ch] de cdd0e73, sin las propuestas de VRAM, que están pendientes de ares.
- Línea por cuadro: `KOF RS ... jobs tiles rsame rnopal rnoaddr rneither rsametiles blkchg palchg recbytes`.
  - `rsame`: el registro entero, idéntico al del cuadro anterior.
  - `rnopal`: idéntico salvo las paletas; es lo que se puede reutilizar con (B).
  - `rnoaddr`: idéntico salvo las direcciones.
  - `rneither`: sin ambas.
  - `blkchg` y `palchg`: cuántos bloques y paletas hay que fijar o numerar por tile, es decir, el coste del acierto.
- La comparación es contra el cuadro anterior entero, bandas incluidas.

**RDRAM.** Una copia cacheada de los registros del cuadro anterior: hasta REC_CAP × 32 B = 128 KB (el búfer actual
no es cacheado y leerlo para copiar sería lento). Más las claves de entrada: unos 12 B por item y 4 B por tile, otros
~64-128 KB. Total, **~200-260 KB**.

**Ahorro revisado en w5, con un acierto h ≈ 0,5 como en la fase 1** (est.):

| Caso | Ahorro |
|---|---|
| Solo la lista de tiles | 0,3-0,6 ms |
| Más los registros con (A), numerando en cada tile | +0,3-0,4 ms; total 0,6-1,0 |
| Más los registros con (B), numeración estable | +0,6-0,9 ms; total 0,9-1,5, con el riesgo de tocar colour_prepare |

**Conclusión: baja de 1 ms salvo con (B) y con aciertos en w5 iguales o mejores que en la fase 1.** Mientras no
lleguen los contadores, se queda en la lista de tiles. Si `rnopal` sale alto en w5/w7 (≥60 % de los tiles), vale la
pena (B). Si no, se descarta. Con esto, las cifras de la sección 4 bajan un ~1 ms: 22-24 ms con todo, 20-22 en el
mejor caso.
