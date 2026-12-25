# Cartucho de tiempos del vídeo para hardware real (MiSTer)

`kof98-video-bench.z64` mide en el hardware lo que el cartucho de prueba del
vídeo mide en ares. Lo necesitamos porque ares cuenta un tick por instrucción
y el núcleo N64 de MiSTer va ciclo a ciclo. Reproduce, desde el propio
cartucho, los 241 fotogramas de combate (7060–7300) y los 39 de attract, con
el mismo programa que `kof98-video.z64` (`src/main.c` compilado con
`KOF_BENCH`). Al final muestra una tabla con la mediana y el máximo de cada
etapa en µs, leídos del registro COUNT (46,875 MHz).

## Cómo se genera

```
tools/build_bench.sh [carpeta_de_salida]      # p. ej. tools/build_bench.sh downloads
```

El script parte de los ficheros MAME 0.264 del usuario. Por defecto son
`/home/user/roms/kof98.zip` y `neogeo.zip`; se cambian con `KOF98_ZIP` y
`NEOGEO_ZIP`. Hace lo siguiente:

1. Comprueba la ROM (`make build/rom/.verified`).
2. Genera `romfs/sprites.pak`.
3. Hace con MAME (`tools/capture_video.py`, `KOF_MAME`) solo las capturas
   que falten: los niveles de paleta, los 39 fotogramas de attract y los
   fotogramas 7060–7300 de la partida de `tools/mame/play_inputs.txt`.
4. Escribe los ficheros del cartucho en `build/bench/romfs/`
   (`tools/build_romfs.py --out … SET:7060-7300 attract`).
5. Compila con `make kof98-video-bench.z64`.

Nada de esto va a git. El .z64 ocupa unos 61 MB; los sprites y los 280
fotogramas van dentro.

## Cómo se carga en MiSTer

- Copiar `kof98-video-bench.z64` a la carpeta de juegos de N64 de la SD
  (normalmente `games/N64/`) y abrirlo desde el menú del núcleo N64.
- Hace falta el Expansion Pak (8 MB) activado en el menú del núcleo: la caché
  de sprites ocupa 3 MiB. Hace falta también un núcleo que cargue ROM de
  61 MB (el máximo del formato es 64 MB).
- No hay que tocar nada. Se ven los fotogramas dos veces seguidas (unos
  560 en total) y después queda fija una pantalla negra con la tabla.

## Qué fotografiar

La pantalla final completa, recta y con todas las cifras legibles. Columnas:
mediana y máximo del combate (241 fotogramas) y mediana y máximo del attract
(39).

| fila | qué es |
|---|---|
| `prep` | escrituras de VRAM anteriores a la línea 16 y tablas por ranura (`lspc_build_path`, hasta PT 1) |
| `SCB3` | lista de SCB3 y reparto de las escrituras de la imagen |
| `items` | tramos por sprite |
| `sprites` | líneas, runs y registros de rectángulos para la RSP |
| `fix` | capa fix |
| `colour` | CPU del color: `colour_prepare` y su lanzamiento (o el color entero en la CPU si no va a la RSP) |
| `CPU` | **CPU del vídeo por fotograma sin fallos de caché de sprites**: construcción + lanzamiento del RDP + color |
| `misses` | lectura y descompresión de los bloques nuevos de sprites (`spr_cache_flush`) |
| `wait` | espera de la CPU al fotograma anterior en la cadena |
| `RSP rect` | RSP de los rectángulos (`rsp_rects.S`): del vaciado de la cola hasta su punto de sincronía |
| `RSP col` | RSP del color (`rsp_colour`): del vaciado hasta su punto de sincronía |
| `RSP` | suma de las dos: **la carga de RSP del vídeo por fotograma** |
| `RDP` | del vaciado de la cola de los rectángulos al fin del RDP (tras un `rdpq_fence`) |
| `equal` | fotogramas iguales a MAME (CRC-32 de los 320×224) en la primera y en la segunda pasada, combate y attract |

Las filas de `prep` a `wait` salen de la primera pasada, que es el bucle
normal: el fotograma N se construye mientras el RDP y la RSP terminan el
N-1. Las filas de RSP y RDP salen de la segunda pasada. En ella cada
fotograma empieza con la RSP y el RDP parados (`rspq_wait`). La CPU vacía la
cola y espera a cada punto de sincronía mirando COUNT en bucle; la precisión
es de pocos µs. Mientras tanto la CPU no compite por la RDRAM, así que la
RSP y el RDP pueden salir algo más rápidos que en la cadena.

El RDP dibuja a medida que la RSP le pasa los comandos. Si `RDP` sale apenas
por encima de `RSP rect`, el RDP va al paso de la RSP y su tiempo propio es
menor. Si sale claramente por encima, el RDP es el que limita.

Si `equal` no da 241/241 y 39/39, el hardware dibuja distinto que ares: hay
que avisar, porque eso pesa más que los tiempos.

## Referencia en ares

### Primer cartucho entregado (commit 40524a4)

| fila | combate med | combate máx | attract med | attract máx |
|---|---|---|---|---|
| prep | 314 | 1053 | 314 | 471 |
| SCB3 | 737 | 7472 | 682 | 1692 |
| items | 724 | 3949 | 784 | 2069 |
| sprites | 3913 | 5895 | 4378 | 9990 |
| fix | 637 | 2745 | 633 | 1158 |
| colour | 754 | 2380 | 449 | 1364 |
| **CPU** | **8102** | **18819** | **8022** | **12920** |
| misses | 3 | 18044 | 1567 | 15885 |
| wait | 4 | 5 | 4 | 5 |
| RSP rect | 1728 | 2163 | 1732 | 5326 |
| RSP col | 7174 | 7175 | 7169 | 7171 |
| **RSP** | **8902** | **9337** | **8902** | **12495** |
| RDP | 1744 | 2179 | 1748 | 5341 |
| equal | 241/241, 241/241 | | 39/39, 39/39 | |

La CPU de este cartucho sale unos 0,2 ms por encima de la de
`kof98-video.z64` en combate (7,9 ms). Hay más código y datos, y los dos
juegos de fotogramas van en el mismo orden de caché. Por eso la comparación
con MiSTer se hace siempre contra esta tabla.

Carga de RSP en ares, sobre el fotograma de la Neo Geo (6 MHz / (384 × 264)
= 59,1856 Hz, 16 896 µs):

| | mediana | máximo |
|---|---|---|
| combate | 8902 µs = 52,7 % | 9337 µs = 55,3 % |
| attract | 8902 µs = 52,7 % | 12495 µs = 74,0 % |

El color se lleva 7,17 ms (42,5 %) en todos los fotogramas. Los rectángulos
se llevan 1,7 ms de mediana y hasta 5,3 ms en attract.

### Con el color nuevo en la RSP (commit 9e53e95)

El color en la RSP se rehízo con `llv` y DMA solapada (docs/VIDEO.md). Un
cartucho generado desde este commit da en ares:

| fila | combate med | combate máx | attract med | attract máx |
|---|---|---|---|---|
| prep | 314 | 1025 | 309 | 472 |
| SCB3 | 737 | 7473 | 682 | 1720 |
| items | 718 | 3950 | 784 | 2070 |
| sprites | 3912 | 5904 | 4417 | 9962 |
| fix | 639 | 2745 | 633 | 1158 |
| colour | 758 | 2353 | 451 | 1372 |
| **CPU** | **8097** | **18826** | **8063** | **12901** |
| misses | 3 | 18058 | 1561 | 15852 |
| wait | 4 | 5 | 4 | 5 |
| RSP rect | 1730 | 2162 | 1739 | 5328 |
| RSP col | 3235 | 3236 | 3230 | 3233 |
| **RSP** | **4965** | **5398** | **4970** | **8559** |
| RDP | 1745 | 2178 | 1754 | 5344 |
| equal | 241/241, 241/241 | | 39/39, 39/39 | |

Carga de RSP sobre 16 896 µs:

| | mediana | máximo |
|---|---|---|
| combate | 29,4 % | 31,9 % |
| attract | 29,4 % | 50,7 % |

El color baja de 7,17 a 3,24 ms (19,1 %).

# Cartucho de tiempos de la CPU (carril A)

`kof98-cpu-bench.z64` mide en el hardware lo que `kof98-cpu.z64` mide en
ares (docs/CPU.md, sección 7): el 68000 recompilado con la capa de hardware
`src/neo/`, sin vídeo ni sonido. Reproduce dos capturas de MAME 0.264 desde el
encendido, una tras otra, igual que `tools/test_cpu_ares.py`:

- **ATTRACT**: chain_pv, 890 IRQ (BIOS, reinicio por watchdog, attract).
- **COMBAT**: chain_pv_cmb, 2 888 IRQ (con los mandos de
  `tools/inputs_combat.py`).

El mundo exterior (puertos, respuesta del Z80) sale de la captura, en orden
de lectura. En cada IRQ se comparan con MAME los ciclos del 68000 y el CRC-32
de la RAM de trabajo. El tiempo es el que la VR4300 pasa en el 68000 entre
dos IRQ, leído del registro COUNT (46,875 MHz). El código frío va en el
cartucho como superposiciones, así que las cargas por DMA del PI también
cuentan.

## Cómo se genera

```
tools/build_cpu_bench.sh [carpeta_de_salida]
```

Variables de entorno:

- `KOF98_ZIP` y `NEOGEO_ZIP`: la ROM, como para make. MAME recibe su
  carpeta como `-rompath`.
- `KOF_MAME`: el binario de MAME 0.264.
- `MAME_SRC`: el árbol de fuentes de MAME 0.264, para
  `tools/check_chain.sh`.

El script hace lo siguiente:

1. Comprueba la ROM (`make build/rom/.verified`) y crea la imagen del
   programa (`build/prog/kof98_68k.bin`).
2. Hace con MAME solo lo que falte en `build/cap/`:
   - las capturas chain_pv y chain_pv_cmb (`tools/mame/capture_chain_video.lua`;
     la receta queda en cada `run.sh`);
   - las trazas tr_attract y tr_combat (`tools/run_trace.sh`), que separan el
     código caliente del frío.
3. Genera el código dividido para el cartucho (`RECOMP_HOT=0.01`) y lo
   comprueba con `tools/check_chain.sh` en las dos capturas; debe dar
   IDÉNTICO.
4. Escribe el mundo exterior de cada captura (`HWCHAIN_EXT_OUT`) y los
   ficheros del cartucho en `build/cpu_bench/romfs/` (`tools/build_cpu_romfs.py`).
5. Compila con `make kof98-cpu-bench.z64`.

Nada de esto va a git. El .z64 ocupa unos 9 MB.

## Cómo se carga en MiSTer

- Copiar `kof98-cpu-bench.z64` a la carpeta de juegos de N64 y abrirlo.
- Hace falta el Expansion Pak (8 MB): 1 MB de ROM fija y 1 MB de caché de
  páginas de los bancos.
- No hay que tocar nada. Primero sale "running the attract and the combat"
  durante unos minutos y después queda fija la pantalla de resultados.

## Qué fotografiar

La pantalla final completa. Los tiempos están en ms; cada par es mediana/máximo.

| fila | qué es |
|---|---|
| `ms med/max (16.9)` | cabecera. Un fotograma de la Neo Geo son 16,9 ms; por debajo, el 68000 va en tiempo real |
| `ATTRACT n/N`, `COMBAT n/N` | IRQ iguales a MAME (ciclos y RAM) de las N de la captura. **Debe ser N/N**; si no, el hardware ejecuta distinto que ares y hay que avisar |
| `all` | todas las IRQ desde la primera. El máximo es el tramo del arranque en que la BIOS tiene las IRQ enmascaradas: una sola IRQ abarca muchos fotogramas |
| `400+`, `1800+` | la parte estable (attract desde la IRQ 400, combate desde la 1800): el tiempo por fotograma que importa |
| `ovl loads` | cargas de superposición (código frío leído del cartucho) en toda la captura |

## Referencia en ares (este mismo cartucho)

| | IRQ = MAME | todas med / máx | estable med / máx | cargas |
|---|---|---|---|---|
| attract | 890/890 | 14,7 / 6 786 ms | 14,6 / 62,3 ms | 141 |
| combate | 2 888/2 888 | 26,6 / 6 783 ms | 26,9 / 115,3 ms | 874 |

Como se dice arriba para el vídeo, ares no va ciclo a ciclo. En ares, el
tiempo del 68000 depende sobre todo del tamaño del código, por la caché de
instrucciones (docs/CPU.md, sección 7). La cifra de MiSTer es la que decide
cuánto falta para el tiempo real en combate.
