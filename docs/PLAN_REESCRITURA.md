# Plan de Pulstar con el método de Metal Slug X64 (vigente desde el 2026-12-23)

Decisión del usuario (2026-12-23): usar en Pulstar y en KOF98 el mismo método que en Metal Slug X64. Sustituye al plan
del 2026-12-19 (abajo), que tomaba de ese método las rutinas a mano pero mantenía la exactitud por ciclo: con ella
seguían en cada cuadro el planificador, el Z80, el YM2610 y la VRAM emulada, y las rutinas a mano no podían quitarlos.

## Qué cambia

| Parte | Hasta ahora | Método MSX64 |
|---|---|---|
| Tiempo | ciclos del 68000 y planificador (nsched) | un paso de lógica por VBlank; sin ciclos ni planificador |
| Sonido | Z80 y YM2610 emulados | cada orden de sonido, grabada en MAME de la ROM del usuario, por el mezclador (VADPCM/WAV64) |
| Dibujo | el juego escribe VRAM y la CPU la convierte | dibujo directo desde los objetos del juego, con el arte ya preparado |
| Lógica | 68000 recompilado con ciclos | la misma, sin ciclos; las rutinas caras, en C a mano |

No cambia: todo sale de la ROM o de capturas de MAME 0.264, nada inventado ni ajustado a ojo.

## Cómo se comprueba

- Lógica: la RAM de trabajo del juego igual a la de MAME **paso de lógica a paso de lógica** (no cuadro a cuadro: donde
  el original se ralentiza, el port no lo hace). Lo que dependa del ciclo (pila, línea del raster) se lista y se excluye
  con su motivo, nunca en silencio.
- Imagen: la de cada paso igual a la de MAME. Sonido: la orden correcta en el paso correcto.

## Pasos, cada uno con una medida que decide si se sigue

1. **P1, sin máquina alrededor:** la lógica recompilada sin ciclos, sin nsched, sin Z80 ni YM. Medir fase 1, w3 y w5.
2. **P2, dibujo directo:** las rutinas del juego que copian objetos a la VRAM entregan el objeto al dibujo de la N64.
   Medir lo mismo.
3. **P3, sonido por órdenes.**
4. **P4, lógica a mano** solo donde P1 y P2 no lleguen a 16,9 ms.

Primer entregable: la fase 1 a 60 fps. Después, el resto de Pulstar y, con el mismo motor, KOF98.

---

# (Anterior, 2026-12-19) Plan de reescritura de la lógica de Pulstar en C (método de Metal Slug X64, progresivo)

Decisión del usuario (2026-12-19): portar Pulstar con el método de Metal Slug X64, de forma progresiva. La lógica
se escribe a mano en C y el dibujo se hace a medida. El sonido Z80/YM se queda exacto. Fidelidad absoluta: ni
frameskip, ni sonido prerrenderizado.

## 1. Qué se toma de Metal Slug X64 y qué cambia

MSX64 (`/home/user/metal-slug-X64/docs/NATIVE_BACKEND.md`, `ESQUEMA_PORT_N64.md`) recupera la lógica a mano. La
traduce a C rutina a rutina desde el desensamblado y las capturas de MAME, separa la lógica del hardware y la
comprueba contra MAME. No ejecuta un 68000 en la N64. Así su CPU se queda en ≤8,8 ms por cuadro.

En Pulstar se aplica lo mismo, con una diferencia: el punto de partida no es una página en blanco. Ya hay un port
completo y exacto, el 68000 recompilado (`build/native/pulstar_native.c`) sobre `nhw` y nsched, igual a MAME cuadro a
cuadro en 16 capturas (`docs/PERFORMANCE.md`, carril B). Por eso la reescritura es una **sustitución progresiva**:

- cada rutina 68K que se reescribe a mano reemplaza a la recompilada mediante `tools/recomp/nat_hand_pulstar.h`
  (el mecanismo de `nat_hand.h`: `NAT_HAND_FN`, y `NAT_HAND_DIFF`/`NAT_HAND_FUZZ` para compararla con la generada);
- la ROM sigue jugable en todo momento;
- lo que no está reescrito sigue siendo el código recompilado exacto.

## 2. La regla de exactitud: los ciclos también son efectos observables

En Pulstar, el momento de cada acceso al hardware decide lo que se ve y se oye:
- la escritura de VRAM en una línea visible (NHW_LIVE dibuja la banda con lo que había en esa línea);
- la palabra al Z80 (el latch) y su intercalado con nsched;
- la IRQ1 y su VBlank;
- las ralentizaciones del original: en `chain_play_s1`, 3524 de 23 970 cuadros sin paso de lógica (`pul_cadence`).

Una rutina a mano debe producir:
- la misma RAM, VRAM, paleta y latches al final;
- **el mismo ciclo del 68000 en cada acceso al hardware** (VRAM, paleta, puertos, latch del Z80, watchdog);
- el mismo total de ciclos de la rutina (`g_left`).

Los cálculos internos (registros, flags, RAM de trabajo) pueden ir en el orden que quiera C, si el resultado es el
mismo. Es lo que ya hace `nh_vrun`:
- lee una vez la lista de pasos de 0x9e02e/0x9e952 y la ejecuta con un bucle;
- cada escritura de VRAM va con su `il`/`acc` exacto;
- los flags se calculan solo en el último paso que los fija.

Flags: se quitan solo si se demuestra que nadie los lee antes de que se vuelvan a fijar. La prueba sale del
desensamblado, de todos los sucesores, incluido el retorno al llamador, y se repite con `NAT_HAND_FUZZ`.

## 3. Validación de cada rutina (ninguna entra sin esto)

1. `NAT_HAND_DIFF`/`NAT_HAND_FUZZ` en el host contra la función generada (registros, RAM, accesos y ciclos).
2. Las 16 capturas de `tools/native_traces_pulstar.txt` dan EQUAL BY FRAME (`tools/check_native.sh`, con
   `NATIVE_NSCHED=1`).
3. `tools/pul_cadence.sh` con `NFD_DIR` da EQUAL en las 16 (la cadencia de la lógica cuadro a cuadro).
4. Medida en el banco común (`docs/FLUJO.md`): la réplica de `chain_play_s1` en modo producto, fotogramas
   6000-9000, con el tiempo propio de la rutina en ares-cprof y el total del cuadro. Con cada cambio de código se
   regenera el layout de I-cache, porque el de un código distinto no enlaza.
5. Commit en lane-b. Si la rutina no da exacto, no entra.

## 4. Orden de trabajo, por tiempo de cuadro en modo producto

Mide primero, con un perfil por función en modo producto (ares-cprof en el banco), y ordena por milisegundos.
Candidatas:

| Prioridad | Rutina | Por qué |
|---|---|---|
| H1 | Copias a VRAM 0x9e02e y 0x9e952 (`nh_vrun`) | 1,7-3,5 ms por cuadro. Ya están a mano. Falta especializar: un bucle por función generado al leerla (no un `switch` por paso), y escrituras de VRAM por lotes con NHW_LIVE (`nhw_live_vram` solo donde la palabra cambia en una línea visible) |
| H2 | Bucle de objetos y despachadores (`nf_00C560`, `nf_00C40E`, `nf_00C174`, `nf_00C39C`, `nf_00BC88`, `nf_0154C0`, `nf_004932`, `nf_0045DA` en el perfil del modo antiguo; hay que confirmarlas en modo producto) | Dominadas por rellenos de I-cache: el código genérico por instrucción no cabe en los 16 KB. En C a mano son mucho más pequeñas |
| H3 | Rutinas de colisión y de movimiento que llama H2 | Mismo motivo |
| H4 | El bucle principal 0x202e (0x15c8, 0x14b8, 0x1da6) y la IRQ1 0x1ef6 | Objetivo final: sin código 68K genérico ni BIOS en el bucle de juego |

Sin cambios en esta línea: el Z80, el YM2610 y nsched siguen exactos. Para FM en la RSP, ver el punto 3 del encargo
(`FM_CHECK`, ni una muestra distinta).

## 5. Fuera de este carril

Los picos de NHW_LIVE (cuadro 3043 de la réplica de `chain_play_s1`: `live_pieces`/`live_compact`, 450 ms) y
`spr_cache_prefetch` son vídeo (carril A). La espera de la CPU a la RSP (`__rsp_check_assert` dentro de
`rspq_syncpoint_wait`, 3-5 ms de cada 20) también es del carril A, en el reparto de vídeo.

## 6. Estado

- Fuente canónica, modo producto y layout de producto: hechos (carril B; ver `docs/PERFORMANCE.md`).
- H1: `nh_vrun` existe (genérico por pasos). El primer intento de sacar su lote a una función aparte empeoró por la
  colocación del código y se descartó; queda pendiente la versión especializada.
- H2-H4: pendientes.
