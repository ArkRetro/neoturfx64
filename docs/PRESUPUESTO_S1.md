# Presupuesto de la fase 1 (6000-9000)

**Fuentes.** No hay un perfil por función de la fase 1 en ninguno de los tres árboles. Los KOF PROF son de w5/w7, y
el de pul-b/build/ares-p1 es del 16-12, con una ELF que no se puede identificar. El reparto sale de los KOF FT por
cuadro del banco de C sobre 94b0768 (pul-c/build/bench/out-94b0768, 3001 cuadros), de las medidas de fase 1 de los
commits, y de los costes unitarios del perfil p5 escalados cuando se dice. Las cifras **(est.)** son estimaciones.
c4d6496 da 19,1 ms de media según el coordinador; 94b0768, 19,65.

## 1. Reparto (94b0768, ms/cuadro)

| Parte | Media | p95 | Máx. | Notas |
|---|---|---|---|---|
| cuadro | 19,65 | 24,71 | 32,21 | p05 15,91; 2599 de 3001 cuadros por encima de 16,9 |
| cpu (incluye z80, nhw y bandas) | 13,67 | 17,76 | 28,17 | |
| · 68K nativo + planificador + resto | 7,39 | — | — | cpu − z80 − nhw − banda |
| · bandas vivas (band) | 0,54 | 4,01 | 7,25 | 534 cuadros con banda: 3,04 ms de media en ellos |
| · nhw (bus y copias a VRAM) | 3,22 | 4,01 | 5,93 | |
| · z80 + YM | 2,52 | 4,25 | 7,82 | 312 cuadros por encima de 4 ms |
| vídeo (la imagen) | 5,55 | 7,70 | 13,54 | 6,76 con banda y 5,29 sin ella |
| espera (RSP/RDP) | 0,21 | 1,87 | 6,58 | 223 cuadros por encima de 1 ms |
| audio | 0,21 | 0,33 | 0,45 | |

Los cuadros con banda (18 %) son los peores: 22,59 ms de media y 28,23 de p95, frente a 19,01 y 22,87 sin banda. Los
ocho peores tienen banda, con 2,2-6,2 ms de construcción de banda en el cuadro.

## 2. Lo que recortan los cambios pendientes en la fase 1

| Cambio | Ahorro | Base |
|---|---|---|
| Ya entre 94b0768 y c4d6496: 45DA | −0,15 | medido |
| Ya en lane-a/b5 tras c4d6496: keep_lines, recorte por banda, new_item_e por tramos | −0,25 a −0,30 | medido en fase 1: −0,12/−0,14, −0,09/−0,12 y −0,015 |
| MAXSPAN y caché de decodificación | ~0 | en play_s1 el intérprete hace 10-17 instrucciones por cuadro (238k-401k en ~24k) |
| 422bf42 + 6fea831 (VRAM) | −0,4 a −0,8 **(est.)** | w5 escalado por nhw, 3,22/4,1; falta ares |
| Planificador de lane-b6 (−30 % de llamadas a ns_pos) | −0,3 a −0,5 **(est.)** | p5 escalado; el coste del planificador va con los eventos de Z80 y temporizador, parecido en s1 |
| Lista de tiles reutilizada (54 % de entradas iguales en fase 1) | −0,2 a −0,4 **(est.)** | item_job, ~14 % del vídeo en p5, sobre 5,55 |
| **Total desde c4d6496** | **−1,2 a −2,0 (est.)** | la media queda en **17,1-17,9** |

## 3. Lo que más daría en la fase 1, aunque pese poco en w5

1. **Construcción de las bandas vivas** (revisado). Por banda, en 94b0768: 2,33 ms.
   - bp2, preparación: 0,28.
   - bp4, sprite_items: 0,58; hoy ~0,45 tras keep_lines y el recorte **(est.)**.
   - bp5, salida de items: 0,97, proporcional a la ventana.
   - fix: 0,13; begin y draw: 0,18.
   - Lo único que se repite entre los builds del cuadro es lo fijo de cada build (preparación y el recorrido de
     sprite_items), y solo se puede reutilizar de forma exacta si las palabras de SCB2-4 y las entradas de VRAM del
     log no han cambiado desde el build anterior. Reutilizar los items no es exacto con el recorte por ventana.
   - Ahorro: 0,45-0,6 ms por build reutilizado **(est.)**, es decir, −0,08 a −0,15 de media y −1 a −1,2 ms en los
     peores cuadros, que tienen dos bandas. Corrige los 1,5-3 ms de la versión anterior.
2. **La espera por el RSP/RDP.** Media 0,21, p95 1,87, máx. 6,58.
   - La espera al búfer de registros (rects_wait_us) es de 9-18 µs por cuadro, así que un tercer búfer de registros
     no aporta nada: descartado.
   - El resto es la espera a la imagen N-1 y a display_get. Encolar antes no retrasa la imagen (kof_main.c,
     líneas 2102-2109: N-1 se muestra siempre en el mismo punto), pero el ahorro no está medido: −0 a −0,1 de media
     **(est.)**.
3. **El coste fijo por cuadro del 68K** (7,4 ms). Una consulta de página por tanda, bank_w en línea y el hand
   fundido de la cadena de dibujo: −0,3 a −0,5 **(est.)**; la cadena C174 a C40E corre igual en s1.
4. **Los picos de Z80.** El p95 es 4,25 y el máximo 7,8. Es sonido exacto, no se toca (hwz80 es de B). Solo cabe
   comprobar que el bucle ocioso se salta también en esas ráfagas.

## 4. ¿Se llega a 16,9 ms?

| Medida | Hoy | Con lo pendiente | Con lo de la sección 3 | ¿Se llega? |
|---|---|---|---|---|
| Media | 19,1 (c4d6496) | 17,1-17,9 | 16,4-17,5 | Al límite, sin margen |
| Mediana | — | 17,0-17,8 | — | — |
| p95 | 24,7 | ~23 | ~22 | No |
| Peor cuadro | 32,2 | — | 30-31 | No |
| Cuadros por encima de 16,9 | 2599 (87 %) | — | ~1400-1950 (recorte de 1,5-2,5 ms) | — |

Recorte de 2 ms: quedan 1679 cuadros por encima; con 3 ms, 1174.

**Conclusión: la media de la fase 1 puede rozar los 16,9 ms con todo lo anterior. El p95 y el peor cuadro, no.**
Los fijan las bandas vivas y los picos de Z80, que son trabajo exacto. Para que todos los cuadros entren haría falta
un cambio de arquitectura en las bandas, no solo optimizaciones.

**Lo primero cuando haya hueco:** un KOF PROF de la fase 1, unos 300 cuadros que incluyan 8277-8305, para cambiar
estas estimaciones por medidas.
