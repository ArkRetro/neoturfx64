# Logo NEOGEO en 3D al arrancar `kof98.z64`

Al encender el cartucho aparece el logotipo **NEOGEO** en 3D girando, al estilo de *Mario Kart 64*, con la sintonía
del *eyecatch* de la BIOS. Después se enciende la máquina emulada desde el reset, como antes del logo.

Está portado del port de Metal Slug X (`/home/user/metal-slug-X64`, solo lectura): su `docs/LOGO_NEOGEO.md` explica
la referencia de Mario Kart 64, la curva de giro, el material y las medidas. Aquí solo se anotan las diferencias.

## Ficheros

| Aquí | Del port de MSX | Cambios |
|---|---|---|
| `src/neogeo_logo.c`, `.h` | los mismos | prefijo `kof_`; la sintonía va por el mezclador de libdragon (`audio_init` a 32 kHz, `mixer`, `wav64`) en su propio flujo del AI, que se cierra al acabar el logo; sin la sección `keep.text` (ver abajo) |
| `tools/build_neogeo_logo.py` | el mismo | las teselas salen de `build/rom/242-c1.c1` y `242-c2.c2` intercaladas como la región de sprites de MAME (`ROM_LOAD16_BYTE`); la bandera y el banco de la cabecera, de la palabra 0x114 que registra la captura; escribe en `build/kof98/logo/` |
| `tools/mame/run_neogeo_eyecatch.py`, `capture_neogeo_eyecatch.lua` | los mismos | `kof98`; variables `KOF_*`; el guion de Lua no vuelve a capturar cuando MAME lo ejecuta otra vez tras el reset de la máquina |
| `tools/test_logo_ares.py` | el mismo | solo la etapa del logo; después espera a que se encienda la máquina (`KOF LIVE memory`) y a su primera línea de estadísticas (`KOF LIVE frames=`); pantalla Xvfb propia (`--display`, por defecto :92) |

## Captura de la sintonía (MAME 0.264)

- KOF98, como Metal Slug X, tiene la bandera de *eyecatch* (byte 0x114 de la cabecera) a 1: lo hace el juego. El guion solo la pone a 0 en la región emulada y la BIOS hace su *eyecatch* con el banco de teselas del cartucho (byte 0x115 = 1) y su driver de sonido.
- La palabra 0x114 leída antes del cambio vale 0x0101.
- El encendido de KOF98 pasa por un reset de la máquina: el comando `$02` (*play eye-catch music*, `pc=00C1802E`, BIOS) llega en el fotograma **538**, no en el 290 de Metal Slug X.
- MAME 0.264 se cae (SIGSEGV) hacia el fotograma 1000 de esta captura con el depurador. Se captura hasta el **995**, después del final de la sintonía.
- Orden: `python3 tools/mame/run_neogeo_eyecatch.py --rom-dir /home/user/roms --output build/cap/eyecatch --end-frame 995 --dump-frames 640,650,660,700`
- El logotipo plano se toma del fotograma 700: `python3 tools/build_neogeo_logo.py build/cap/eyecatch --frame 700`

Resultado:

- La reconstrucción coincide con la captura de pantalla de MAME con una diferencia RGB máxima de 7/255.
- Malla: 8 contornos, 229 puntos, 221 triángulos por tapa y 229 aristas laterales, 900 triángulos en total. Son las mismas letras de la BIOS que en Metal Slug X.
- Sintonía: 7,265 s desde el comando, ganancia ×4, pico 12 736. WAV64 PCM16 estéreo a 32 kHz.

Todo lo que sale de la ROM o de la captura (`build/cap/eyecatch`, `build/kof98/logo`) queda fuera de git. Sin `neogeo-logo.mesh`, `kof98.z64` arranca sin logo.

## Exactitud

El logo corre antes de `neo_hw_init` y del primer `recomp_step`: la máquina emulada no existe todavía y nada de ella
depende del reloj del N64. La comprobación de `kof98-check.z64` contra `chain_live` cuenta desde después del logo
(docs/INTEGRATION.md).

## Disposición del código

En el port de MSX el módulo va en `keep.text`, colocado tras el código del juego por su propio guion de enlace, para
que el camino por vértice no cambie de sitio en la caché de instrucciones. `kof98.z64` enlaza con el guion por
defecto de libdragon, que no coloca esa sección: el módulo queda en `.text`. El logo corre solo, antes de la
emulación; su tiempo por fotograma se mide con `tools/test_logo_ares.py`.

## Medidas en ares

`kof98.z64` y `kof98-check.z64` de esta ronda (`build/kof98_prod25.z64`, `build/kof98_run24.z64`):

- 541 fotogramas en 9,15 s, ninguno tarde (`late=0`); fotograma máx. 16 905 µs.
- CPU por fotograma: media 7 749 µs (juego) y 8 255 µs (validación), máx. 10 647 / 11 241 µs; hasta 471 triángulos.
- Jingle presente (`audio=1`); el logo termina a los 9 653 ms y la máquina se enciende después, desde el reset.
- ares avisa de cinco escrituras de DMA de la RSP a líneas en caché (0x21f1b0-0x21f220) durante el logo; no cambian
  nada de lo que se comprueba después. Pendiente de mirar si salen también en el port de MSX.

## Neo Turf Masters: la sintonía a la frecuencia del chip

La sintonía sonaba áspera. Se capturaba a 48 kHz, y el remuestreador de MAME pliega los armónicos del YM2610
(55 556 Hz) dentro de la banda; después pasaba a 32 kHz con `audioconv64` y llevaba una ganancia ×4 puesta a mano.
Ahora `run_neogeo_eyecatch.py` captura a 55 556 Hz y `build_neogeo_logo.py` la lleva a los 32 006,45 Hz del DAC con
`turf_pack.resample`, sin ganancia (el nivel de MAME, como el resto del juego). Necesita `P3_LIBSRC`.

Muestras del cartucho frente a la captura a 55 556 Hz, señal/error en dB, cuatro ventanas de 1 s:

| Banda (Hz) | antes | ahora |
|---|---|---|
| 50-1000 | 55-58 | 74-78 |
| 1000-3000 | 41-43 | 64-67 |
| 3000-6000 | 30-32 | 60-62 |
| 6000-10000 | 20-25 | 58-59 |
| 10000-14000 | 17-20 | 53-54 |

Órdenes: `python3 tools/mame/run_neogeo_eyecatch.py --rom-dir /home/user/roms --output build/turfmast/eyecatch55
--end-frame 860 --dump-frames 400,600,800,850` y `python3 tools/build_neogeo_logo.py build/turfmast/eyecatch55 --frame 400`.
En ares: 541 fotogramas, 0 tardíos, sin saltos en el sonido. El remuestreador de ares tapa la diferencia en agudos:
la comparación es de las muestras del fichero, no de la salida de ares. Falta oírla en consola.
