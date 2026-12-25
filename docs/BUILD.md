# Compilación de `kof98.z64` (SPEC §18)

Todo sale de los ficheros de MAME 0.264 del usuario: `kof98.zip` y
`neogeo.zip`. El repositorio no lleva ningún dato del juego. `build/`,
`romfs/`, las `.z64`, el paquete del generador y el `.exe` nunca van a git.

## Linux: `build.sh`

    ./build.sh ruta/kof98.zip ruta/neogeo.zip

El registro detallado se escribe en `build/build.log`, con cada orden, su
salida y su tiempo. En pantalla solo salen los pasos.

### Qué necesita

Comprobado al empezar; si algo falta, se para y lo dice.

| Dependencia | Para qué | Cómo |
|---|---|---|
| GNU make, gcc, git | herramientas del host, recompiladores | paquetes del sistema |
| Python ≥ 3.8 | extracción, conversión, recompiladores (solo biblioteca estándar en la compilación) | paquete del sistema |
| toolchain de libdragon (`N64_INST`) | compilar la N64 | el que fija el port: libdragon trunk `e356bf3f5` con los dos parches de `tools/libdragon/` (GCC 16.2) |
| fuentes de MAME 0.264, `src/devices/cpu/m68000` (`MAME_SRC`) | los puntos de muestreo de interrupciones del 68000 (`tools/m68k_mame_irq.py`) | etiqueta `mame0264` de MAME |
| MAME 0.264 (`KOF_MAME`) | solo si falta alguna captura (abajo) | Ubuntu 24.04: `apt install mame` es la 0.264 |

`tools/setup_wsl.sh` deja así una Ubuntu 24.04, ya sea WSL2 o nativa:

    sudo tools/setup_wsl.sh

Instala los paquetes, MAME 0.264, el toolchain fijado en `/opt/libdragon`
(alrededor de una hora) y las fuentes del 68000 de MAME 0.264 en
`/opt/mame0264`. `build.sh` usa esas rutas si no se le dan otras.

### Pasos

1. **ROM.** `tools/verify_rom.py` reconoce por contenido los 20 ficheros
   del juego (los 16 de `kof98.zip` y `sp-s2`, `sfix`, `000-lo` y `sm1` de
   `neogeo.zip`), comprueba su CRC-32 y SHA-1 con `mame -listxml kof98` y
   los extrae a `build/rom/`.
2. **Capturas de MAME 0.264.** Los recompiladores necesitan saber qué
   código se ejecuta (trazas del 68000 y del Z80), y el vídeo necesita las
   capturas de la paleta. Solo se hacen las que faltan en `build/` (lista
   en `build/captures.txt`):

   | Captura | Qué es | Tiempo aquí |
   |---|---|---|
   | `capture/lut`, `capture/attract` | LUT de paleta y fotogramas del attract | 1 s + 10 s |
   | `cap/tr_attract`, `cap/tr_combat`, `cap/tr_live` | trazas de PC del 68000 | ≈ 5 + 10 + 7 min (estimado) |
   | `cap/chain_live` | captura encadenada desde el encendido hasta el fotograma 6000 (`tools/build_kof98.sh`) | ≈ 4 min (estimado) |
   | `z80/boot`, `z80/tr1`, `z80/tr2`, `z80/io_boot` | trazas del Z80 y E/S del encendido | ≈ 40 s (estimado) + 7 s + 15 s + 7 s |
   | `z80/cover` | cada orden del catálogo de sonido tocada en MAME | ≈ 13 min (estimado) |
   | `z80/cov_attract`, `z80/cov_combat` | PCs del Z80 en el attract y en combate | 102 s + 188 s |

   La primera vez son unos 50 minutos de MAME. Con
   `KOF_CAPTURES_FROM=otra/copia:otra/más`, las capturas de la misma ROM que
   ya estén en el `build/` de otra copia del repositorio se enlazan en vez
   de rehacerse.
3. **Z80.** `tools/z80_boot_split.py` y `tools/recompz80.py` generan
   `build/z80/gen/kof98_z80.c` y `sm1_z80.c`. Con `KOF_VALIDATE=1`, además,
   el banco de trazas contra MAME (`tools/test_z80_recomp.py`).
4. **Cartucho.** `tools/build_kof98.sh` (carriles A y B):
   - recompila el 68000 y comprueba el reparto en `chain_live` contra
     MAME;
   - convierte sprites, fix y paleta;
   - empaqueta el sonido;
   - enlaza `kof98.z64` (producción) y `kof98-check.z64` (validación).
5. El registro acaba con el tamaño y el SHA-256 de `kof98.z64`.

### Manifiesto del romfs (datos derivados)

El romfs de producción (`build/kof98/romfs-prod`) sale de la ROM y no va
en git. Cada `make` que construye un cartucho con él lo resume con
`tools/romfs_manifest.py` (regla `romfs-manifest`). La regla va después de
enlazar `ovl.bin`, los overlays del código recompilado, para que un
`ovl.bin` desfasado también se vea, y antes de copiar o empaquetar el
romfs. Los ficheros se reescriben solo si cambian:
- `build/kof98/romfs-prod.md5`: el MD5 de cada fichero y una línea
  `total <md5> files=<n>`;
- `romfs-prod/romfs.md5`: la etiqueta `KOFROMFS <total> files=<n>
  romfs-prod`, que entra en el cartucho con el romfs.

Uso:
- `make romfs-check REF=<directorio o manifiesto>` lista los ficheros
  distintos o que faltan y sale con 1 si hay alguno;
- `python3 tools/romfs_manifest.py rom X.z64` da la etiqueta de un
  cartucho (`none` si se hizo antes del manifiesto);
- `kof98-native.z64` y `kof98-native-release` la imprimen al acabar;
- `tools/test_kof98_ares.py`, `playtest_kof98_ares.py` y
  `test_video_ares.py` la imprimen en su primera línea.

Así se ve si una medida usó el romfs con las 49 canciones (102 ficheros de
audio, 112 en total) o el de las comprobaciones con 5 (29 ficheros de
audio, 39 en total). Antes había que contar los ficheros a mano.

### Resultado de la prueba en este contenedor (6-12-2026)

Copia nueva del repositorio (`git clone` de lane-c 68f240d), con
`/home/user/roms/kof98.zip` y `neogeo.zip`. Para no repetir una hora de MAME
en un disco casi lleno, las capturas largas (`cap/chain_live`,
`cap/tr_attract`, `cap/tr_combat`, `cap/tr_live`, `z80/boot`, `z80/cover`)
se enlazaron desde los worktrees de los carriles. `build.sh` hizo con MAME
las otras siete: `capture/lut`, `capture/attract`, `z80/tr1`, `z80/tr2`,
`z80/io_boot`, `z80/cov_attract` y `z80/cov_combat`.

- **Primera pasada: 729 s.** 5 min de MAME y 6,5 min de `build_kof98.sh`.
  - `chain_live` sale IDÉNTICO a MAME (5589 interrupciones, 39 imágenes).
  - `kof98.z64` ocupa 62 832 640 bytes, SHA-256 `cfbd733b…`.
- **Capturas rehechas frente a las de los carriles:**
  - el código Z80 generado (m1 y sm1), la E/S del encendido y la LUT son
    idénticos;
  - las trazas `z80/tr1`, `tr2`, `cov_attract` y `cov_combat` dan los
    mismos PC;
  - los 39 fotogramas del attract **no**: dependen de la NVRAM que dejan las
    ejecuciones anteriores (`BUGS.md`). La ROM de producción no los usa.
- **Segunda pasada** con todas las capturas enlazadas por
  `KOF_CAPTURES_FROM`: «MAME not needed», 374 s, y **la misma `kof98.z64`**,
  con el mismo SHA-256.

## Windows: `build.bat`

    build.bat kof98.zip neogeo.zip

Ejecuta el mismo `build.sh` por uno de estos dos caminos:

- **WSL2 (recomendado).** Una distribución Ubuntu 24.04 preparada una vez
  desde la carpeta del repositorio con

      wsl -u root -e sh tools/setup_wsl.sh

  `build.bat` traduce las rutas con `wslpath` y llama a `build.sh` dentro
  de WSL. `kof98.z64` queda en la carpeta del repositorio.
- **Docker Desktop**, si no hay WSL, o con `set KOF98_BUILD=docker`. La
  primera vez construye la imagen `kof98x64-build` de
  `tools/docker/Dockerfile`: Ubuntu 24.04, MAME 0.264 del paquete, el
  toolchain fijado y las fuentes del 68000 de MAME 0.264. Tarda alrededor
  de una hora. Después monta el repositorio en `/src` y las carpetas de
  los zips en solo lectura.

**Sin probar aquí:** este contenedor no tiene Windows ni demonio de Docker,
y wine no arranca (le falta wine32). Tampoco se ha comprobado la descarga
de las fuentes de MAME, porque el proxy la bloquea.

## Generador para Windows (`tools/winbuilder`)

Es un único `.exe` en Go, sin dependencias, para quien no quiera montar el
entorno. Lleva `kof98.z64` cifrada:

- AES-256-GCM sobre deflate;
- la clave es el SHA-256 del contenido de los 20 ficheros originales;
- la ROM resultante se comprueba con su SHA-256.

Detalle en `tools/winbuilder/LEEME.md`. Compilarlo (máquina de desarrollo,
Go ≥ 1.24):

    tools/winbuilder/build.sh pulstar.z64 pulstar.zip neogeo.zip pulstar-builder.exe

Prueba con la `kof98.z64` actual del carril B (48 693 248 bytes, SHA-256
`53b182ff…`), paquete de 43 MB y `.exe` de 45,6 MB:

- con `kof98.zip` y `neogeo.zip`, la versión Linux del mismo código
  devuelve la ROM idéntica;
- con `mslugx.zip`, se niega y lista los 16 ficheros que faltan.

El `.exe` de Windows compila y pasa `go vet` con `GOOS=windows`, pero no se
ha ejecutado: wine no funciona en el contenedor. El `.exe` final se genera
con la ROM final del carril B.
