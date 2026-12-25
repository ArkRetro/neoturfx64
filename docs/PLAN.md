# Plan del port Pulstar64

Juego: `pulstar` de MAME 0.264, BIOS `euro` de `neogeo.zip`. Parte del port
de KOF98 a N64 (ArkRetro/KOF98X64, release r1e). Se reutilizan su método y sus
herramientas, y se aplican las lecciones de la sección 4.

## 1. Objetivo de la release

ROM `.z64` y generador de Windows, como en KOF98 r1e, con:
- el logo NEOGEO de la intro y el crédito «Port by ArkRetro»;
- la pantalla de opciones soft DIP (tabla europea de la ROM) y el guardado en
  FlashRAM;
- Free Play (DSW 0xbf) y dos jugadores simultáneos con dos mandos;
- un mando de N64 adaptado a un matamarcianos, como decisión del port
  documentada en `docs/CONTROLES.md`;
- **60 fps** en todo el juego, comprobado en ares y en hardware real
  (N64 + Expansion Pak, o MiSTer).

El juego tiene el mismo comportamiento que MAME 0.264, comprobado bit a bit por
fotograma: CPU, RAM, VRAM, paleta y latch de sonido.

## 2. Juego de ROM (`mame -verifyroms pulstar`: good)

| Región | Ficheros | Tamaño |
|---|---|---|
| Programa 68K | 089-p1.p1 + 089-p2.sp2 | 1 + 2 MB, sin cifrar |
| Fix | 089-s1.s1 | 128 KB |
| Sprites | 089-c1..c8 | 6 × 4 + 2 × 2 = 28 MB (KOF98: 64 MB) |
| Z80 | 089-m1.m1 | 128 KB |
| ADPCM | 089-v1, v2 | 2 × 4 MB |

Cabecera, soft DIP, bancos y manejadores: `docs/PULSTAR_ROM.md` (carril C).

## 3. Fases, responsables y criterio de salida

Hay como máximo tres carriles, cada uno con su worktree y su pantalla Xvfb:
A (`pul-a`, :91), B (`pul-b`, :92) y C (`pul-c`, :93).
- El ingeniero jefe une las ramas en `main` y sube los cambios.
- Los agentes no suben nada.

| Fase | Carril | Trabajo | Sale cuando |
|---|---|---|---|
| F0 Base | A | Inventario de lo propio de KOF (`docs/PORTING_NEW_GAME.md`); juego parametrizado (`GAME=pulstar`); ROM que arranca hasta el attract con el logo NEOGEO | El arranque es igual que en MAME (`chain_boot`, 2587 IRQ) |
| F1 Capturas | C | Arranque (hecho), attract completo, partida de las 8 fases con final y créditos, partidas de 2 jugadores, continue, game over y entrada de puntuaciones; trazas de cobertura | Cobertura al 100 % de las rutinas alcanzables o lista de huecos con su motivo |
| F2 Nativo | A | TRACES de Pulstar, `gen_native`, rutinas manuales comprobadas con `NAT_HAND_DIFF=1 NAT_HAND_FUZZ=3` | `check_native` EQUAL BY FRAME en todas las capturas |
| F3 Funciones del port | B | Opciones con la tabla europea de Pulstar, FlashRAM, mando, Free Play y dos mandos (se reutilizan `kof_options.c`, `kof_save.c` y `logo_credit.c`) | Pruebas en la release y capturas `chain_opts_*` iguales |
| F4 60 fps | A, luego B | Medidas con ares-cprof desde la primera ROM nativa; presupuesto por fotograma; layout de cachés al final | 0 ventanas por debajo de 59,19 Hz en la partida completa con `MAX_SKIP=1`, y foto de hardware real |
| F5 Release | B | Lista de comprobación de la sección 5 y generador de Windows | Lista completa |

Dependencias entre fases:
- F2 empieza con las capturas de F1 que haya y crece con ellas.
- F3 empieza en cuanto F0 arranca.
- F4 mide desde F2, y el layout solo se hace con el código congelado.

## 4. Lecciones de KOF98 y Metal Slug X (obligatorias)

| Fallo anterior | Regla en este port |
|---|---|
| Las capturas con `-debug` cuentan un fotograma de más y las pasadas de cobertura salieron desfasadas, así que nunca se alcanzaron los finales | Todas las herramientas cuentan los fotogramas desde 1 sin depurador. Cada captura nueva se valida con una prueba corta que compara el fotograma de un suceso conocido (entrada pulsada → cambio en la RAM) con el de `drive.log` |
| La NVRAM de MAME se arrastraba entre ejecuciones (`build/mamehome`) | Cada captura arranca con un home de MAME limpio o con un `init_sram.bin` explícito; nunca con la historia de otra |
| El desfase de 1 ciclo en la línea del raster (vpos) solo apareció con la RAM de respaldo inicializada, muy tarde | Desde F2, `check_native` incluye capturas con la RAM de respaldo en blanco y con opciones guardadas |
| Valores de hardware sacados de la observación | Todo valor de tiempo sale de la fuente de MAME 0.264 o de la ROM, con la derivación escrita en `docs/CPU.md` antes del commit |
| Al cambiar el tamaño de una función colocada se rompía el enlace («cannot move location counter backwards»), y una unión de ramas encogió los contadores de saltos en la r1e | El layout de cachés se hace una sola vez, con el código congelado (F4), y la release sale del commit exacto del layout. Tras cada unión: release + `nat-profile-check` + `same` antes de dar nada por bueno. Los tamaños de los arrays salen de macros y llevan `_Static_assert` |
| `kof_main_native.o` no se recompilaba al cambiar `KOF_REPLAY` | En F0 se arreglan las dependencias (`-MMD` de `replay_pads.h` y de las variables de configuración en un `.h` generado), para que ninguna build dependa de borrar objetos a mano |
| La velocidad se midió tarde, `FULL_RATE` fue lento y el salto progresivo no gustó al usuario | `MAX_SKIP=1` desde el principio y medida de velocidad en cada hito (una tabla en `PERFORMANCE.md` por commit unido). Las medidas que esperan al RSP o al RDP solo van en DEBUG |
| Datos calientes que compartían líneas de caché con la pila (lspc `.bss` en orden inverso) | Las secciones de datos se ordenan con `write_data` desde el primer layout, y se comprueba con trazas de caché de datos |
| Muchas escrituras de VRAM y recargas de superposiciones en los cambios de escena (KOF m1 5160) | Pulstar es un matamarcianos con muchos sprites: el presupuesto de VRAM/lspc se mide en F2 en las escenas con más sprites, no al final |
| Disco agotado: capturas de los créditos sin hacer y limpiezas a última hora | Presupuesto de disco por carril (C hasta 3 GB, A y B hasta 1 GB cada uno sin contar build). Capturas comprimidas (`cap_compact.py`). Antes de cada captura larga, `df`; si no cabe, se apunta como pendiente y se avisa |
| Un agente dejó un fichero suelto en `/bb` | Nada fuera del worktree propio |
| Un crédito con textura colgaba la máquina | Se reutiliza `logo_credit.c` (rectángulos del RDP) |
| libdragon `dma_read`/`dma_write` fuerzan 0x10000000 y fallan con la FlashRAM | Se reutiliza `kof_save.c` (DMA cruda de 128 B) |
| `winbuilder/build.sh` fallaba con rutas relativas | Rutas absolutas en las instrucciones y comprobación de ida y vuelta (mismo md5) |
| Sin pruebas en hardware real (la foto de la MiSTer sigue pendiente) | En F4 se entrega pronto una ROM de banco (L+R al encender) para pedir la foto; no se cierra el 60 fps solo con ares |
| Conflictos de documentos al unir ramas (BUGS, PERFORMANCE) | Cada carril solo añade filas en su propia sección; el jefe resuelve las uniones conservando las dos partes |
| Repetir pruebas ya hechas | Antes de probar algo, mirar `TEST_RESULTS.md`; cada resultado se apunta con su commit |

## 5. Lista de la release

1. `nat-profile-check` PROFILE_OK y `icache_layout.py same`.
2. `check_native` EQUAL BY FRAME en todas las capturas: arranque, attract,
   partidas de 1 y 2 jugadores, final y opciones.
3. Medida de velocidad con `MAX_SKIP=1` en la partida completa: mínimo,
   mediana y ventanas por debajo de 59,19 Hz.
4. Pruebas en la release:
   - FlashRAM en blanco;
   - opciones guardadas y releídas tras reiniciar;
   - Free Play;
   - dos mandos;
   - crédito en el logo.
5. Cabecera ED64 con FlashRAM y título de cartucho «PULSTAR ARKRETRO».
6. Generador de Windows con comprobación de ida y vuelta (mismo md5).
7. Foto de hardware real con la ROM de banco.

## 6. Decisiones del usuario (tomadas)

- Mando: cruceta y stick (8 direcciones) = palanca; A y Z = A; B = B; C-izq = C;
  C-abajo = D; C-der = moneda; START = START; L, R y C-arriba = DEBUG.
- FlashRAM: al salir de opciones con cambios y en cada GAME OVER.
- Región euro, Free Play (DSW 0xbf).
- La ROM se entrega solo cuando sea 1:1 (sin ROMs de prueba).

## 7. Requisitos del documento «PULSTAR N64 — ARKRETRO EDITION»

Contrastado con este plan (13-12-2026). Lo que ya se cumple no cambia; lo
nuevo pasa a la lista de la release o a extras.

| Requisito | Estado |
|---|---|
| Port nativo, no emulador; 68K traducido, intérprete solo residual | Se cumple: 1407 funciones nativas, el intérprete solo ejecuta lo que no cubren las trazas |
| Gráficos, sonido y lógica originales, sin aproximaciones | Se cumple: comparación bit a bit contra MAME 0.264 |
| Sonido: datos nativos (A) o música prerenderizada (B) | A: driver Z80 recompilado + YM2610 exacto (0 muestras distintas). B descartada: no sería 1:1 |
| 59,18 Hz, no 60 | Se cumple en NTSC: VI a 59,183 Hz (`neo_vi.c`) |
| PAL sin ir un 17 % más lento | **Pendiente**: estudiar modo PAL60 en el VI y documentar qué televisores lo aceptan. Sin probar no se anuncia |
| 4 MiB preferente, 8 MiB alternativa | 8 MiB primero (el propio documento lo permite si 4 MiB no es viable). 4 MiB: estudio al final, solo se entrega si se verifica |
| «Ocho fases» | La ROM tiene **9** fases (contador 0x101adc 1-9, tabla 0x2a12). Se portan las 9 |
| Sin frameskip permanente | Criterio de salida: 60 fps en la partida completa con `MAX_SKIP=1` medido |
| Manifiesto con tamaños, CRC32 y SHA-256 | **Añadir** a `PULSTAR_ROM.md` (hoy solo SHA-1) |
| HUD de depuración | Existe (DEBUG en L/R/C-arriba). **Añadir** lo que falte: RSP, RDP, DMA, cargas de overlay |
| Validación también en mupen64plus/RetroArch | **Añadir** a la lista de la release, junto a ares y hardware real |
| Entregables: ROM normal y ROM DEBUG | **Añadir** a la release |
| Extras opcionales: remapeo, Rumble Pak, autofire, modo práctica, dead zone del stick | Después del 1:1, desactivados por defecto, sin tocar el modo arcade |
| Estructura de carpetas del documento | Se mantiene la actual (equivalencias: PROGRESS, BUGS, MEMORY, SYMBOLS, NEXT_STEPS). Reorganizar ahora rompería las herramientas compartidas con KOF98 |
