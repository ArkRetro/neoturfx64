# ROM de diagnóstico de Pulstar en una N64 real

La ROM de diagnóstico es el cartucho nativo normal (`pulstar-native.z64`) con un panel de medidas y un registro CSV.
Se compila aparte con `KOF_DIAG=1`. Solo mide: no cambia nada de la emulación, y la ROM normal no lleva nada de esto.
El código está en `src/diag/diag.c`. Los ganchos están en `src/kof_debug.c`, que `src/kof_main.c` ya llamaba en esos
puntos.

## Qué hace falta

- Una Nintendo 64 con Expansion Pak (8 MB).
- Un SummerCart64 (SC64) o un EverDrive 64 con ranura SD. Ver «SummerCart64» más abajo. La ROM 7adcf0c se colgaba en
  el SC64 tras el cuadro 0 (escribía la SD dentro del primer cuadro); desde 3793aaa la SD solo se toca en el volcado
  manual.
- Con un EverDrive X7 o un SC64 también se puede recoger el registro por USB con UNFLoader.
- La ROM `build/pulstar-diag-<commit>.z64`, que se compila con `make pulstar-diag` y la ROM del usuario. El commit de
  Git va en el nombre del fichero y arriba del panel. Si pone `-dirty`, se compiló con cambios sin commit.

## Copiarla y arrancar

1. Copia `pulstar-diag-<commit>.z64` a la SD del EverDrive. Puede ir en cualquier carpeta.
2. Pon el tipo de guardado en «FlashRAM», como para la ROM normal.
3. Arranca la ROM desde el menú del EverDrive. El panel sale arriba a la izquierda, encima de la imagen, desde el
   primer fotograma del juego. El logo de NEOGEO va antes, sin panel.

## Botones (mando 1)

Solo se usan L, R y C-arriba, que no llegan al juego. C-derecha es la moneda y no se toca.

| Botones | Qué hace |
|---|---|
| R + C-arriba, pulsar y soltar | Oculta o muestra el panel. El registro CSV sigue igual. |
| R + C-arriba, mantener 2 s | Escribe ya en la SD las filas que haya en memoria, y una línea de resumen. |
| L solo, pulsar y soltar | Para o vuelve a poner en marcha el muestreo de la RSP (ver `OVH`). Con el muestreo parado, `RSP~` no se mide y el panel pone `RSP SAMPLER OFF`. |
| L + R | Abre o cierra el panel DEBUG de siempre, que es otro (`CONTROLES.md`). No lo uses durante la medida: cambia los tiempos. |

## Qué muestra el panel

| Línea | Significado |
|---|---|
| `DIAG <commit> F<n>` | El commit de la ROM y el fotograma emulado. |
| `FPS` | Imágenes que llegan a la pantalla por segundo en el último segundo. El juego original va a 59,2. |
| `REP` | Campos de vídeo que repitieron la imagen anterior, acumulado. |
| `LOST` | Fotogramas emulados cuya imagen no llegó a la pantalla, acumulado. |
| `TOT` | El fotograma entero: desde el final del anterior hasta el final del CPU de este, o hasta que el RDP termina de verdad si eso llega después (interrupción del RDP). |
| `CPU` | 68000 + planificador + Z80 de ese fotograma, la misma cifra que `cpu68k` en los registros `KOF LIVE`. |
| `VID` | La parte de la CPU que prepara la imagen. |
| `AUD` | La parte de la CPU que alimenta el audio. |
| `RSP~` | Tiempo ocupado de la RSP. Se mide por muestreo a 10 kHz del bit de parada de la RSP, así que la resolución es de 100 µs (±1 muestra). |
| `RDP` | Tiempo ocupado del RDP, del contador del propio RDP (`DP_BUSY`). Es exacto. ares no emula este contador, así que esta cifra solo vale en la consola. |
| columnas `now avg max @frame` | Último fotograma, media desde el arranque, máximo y fotograma emulado del máximo. |
| `OVER a/b` | Fotogramas cuyo `TOT` pasa de 16 896 µs (un fotograma del Neo Geo), de cuántos. |
| `DRY` | Campos de vídeo en los que el audio se quedó sin datos (un corte de sonido), acumulado. |
| `RAM` | RDRAM en uso ahora y el máximo visto. Si sube sin parar en una partida larga, hay una fuga. |
| `AI` | Nivel del audio: muestras producidas por la lógica menos las que el AI ha consumido, y cuántos búferes del AI sonaron a 877 de cuántos (`docs/AUDIO.md` §10). En una partida dentro del presupuesto debe quedarse acotado, sin tendencia; la proporción tiende a 27/88. |
| `OVH` | Lo que cuesta el propio diagnóstico por fotograma, medido: su código (interrupciones de vídeo, cuentas, panel, registro) y las interrupciones de muestreo de la RSP. El coste de cada muestra, entrada y salida de la excepción incluidas, se mide al arrancar en esa misma consola (el mismo bucle con el muestreo parado y en marcha); sale en el registro USB como `DIAG sampler: ... us each`. |
| `PANEL` | De `OVH`, lo que cuesta dibujar el panel una vez (media por imagen mostrada, no por cuadro emulado). |
| `LOG` | `USB, SD R+C-UP` hasta el primer volcado; luego `SD` si se pudo escribir, o `USB, NO SD`. |

Para medir lo que cuesta el panel, juega o deja el attract un rato con el panel puesto y otro rato oculto
(R + C-arriba). Compara después las columnas `tot_us` y `cpu_us` del CSV en los dos tramos: la columna `flags` dice en
qué fotogramas estaba el panel (bit 2). Lo mismo con el muestreo de la RSP (L, bit 4).

## El CSV

Fichero `pulstar_diag_<commit>.csv` en la raíz de la SD. Lleva una fila por fotograma emulado:

`frame,tot_us,cpu_us,video_us,audio_us,rsp_us,rdp_us,ram_kb,dry_fields,rep_fields,flags,ovh_us,ai_lvl`

- `flags`: suma de 1 (fotograma del volcado manual), 2 (panel visible) y 4 (muestreo de la RSP parado: `rsp_us` vale 0
  y no es una medida).
- `ovh_us`: lo que costó el diagnóstico en ese fotograma (ver `OVH`).
- `ai_lvl`: el nivel del audio en ese fotograma (ver `AI`). Para la prueba de 1 h: sin tendencia y `dry_fields` a 0.

- Las filas se guardan en memoria, en un anillo de las últimas 4096, y solo se escriben en el volcado manual (R +
  C-arriba 2 s), que también añade una línea `#` de resumen: fotogramas, cuántos pasan del presupuesto, perdidos, y
  los 8 fotogramas más lentos con su número (`frame:µs`). El fotograma del volcado lleva `flags` 1.
- Cada 3600 fotogramas el mismo resumen sale por USB/ISViewer (`DIAG every3600`), sin tocar la SD.
- `ram_kb` se toma cada 64 fotogramas.
- Sin SD, las mismas líneas de resumen (`DIAG ...`) salen por USB (UNFLoader, `unfloader -d`) o ISViewer.
- Las filas por fotograma solo van a la SD.

Antes de apagar, mantén R + C-arriba 2 s. Para guardar una prueba larga entera, vuelca al menos cada minuto (4096
filas, unos 68 s): cada volcado añade al fichero las filas nuevas.

## Prueba larga

Deja el attract o una partida al menos 30 minutos. Luego mira en el CSV o en el panel:

- `RAM` debe quedarse estable.
- `DRY` debe seguir a 0 (sin cortes de sonido).
- `LOST` y `REP` no deberían crecer en la partida normal.

La desincronización con la recreativa no se puede comprobar en la consola sin una referencia. Se comprueba con la
ROM de réplica descrita abajo, cuyos hashes de RAM se comparan con los de MAME.

## SummerCart64

- Copia la ROM a la SD del SC64 y arráncala desde el menú del SC64 (N64FlashcartMenu).
- Tipo de guardado: la cabecera de la ROM lleva el formato de cabecera homebrew («ED» en 0x3C, 0x50 en 0x3F: FlashRAM
  de 128 KB). El menú lo toma de ahí. Si el menú deja elegirlo, pon «FlashRAM».
- El CSV solo se escribe al mantener R+C-arriba 2 s (volcado manual): entonces se abre la SD, se escriben las últimas
  4096 filas y el resumen en `sd:/pulstar_diag_<commit>.csv` y se cierra. Ningún otro cuadro toca la SD.
- Por USB (UNFLoader con el SC64 conectado), el registro sale por `debugf`.

## Etapas de arranque (bisección en consola)

Con `make KOF_BOOTSTAGE=1`, la interrupción del VI pinta la pantalla en cada campo (`src/diag/bootstage.c`):
- Antes de que arranque el 68000 (etapas menores que 10), la pantalla entera va del color de la etapa. Antes de
  `display_init` (etapas 01-03 en las ROMs completas) el VI está apagado y la pantalla queda negra.
- Desde la etapa 10, solo una franja de 12 líneas arriba.
- Siempre, arriba a la izquierda, siete cifras hexadecimales en blanco sobre negro:
  - las dos primeras son la etapa;
  - las cuatro siguientes, los 16 bits bajos del cuadro Neo Geo emulado;
  - la última, separada, el tipo de TV que ve libdragon: 0 PAL, 1 NTSC, 2 MPAL.
- Si el programa se cuelga con las interrupciones activas, color y etapa quedan fijos y el cuadro deja de contar.
- Con `KOF_HALT_AT=etapa` el programa se para a propósito en esa etapa y la pantalla parpadea cada medio segundo
  entre el color de la etapa y el negro. Parpadeo quiere decir que todo hasta ahí funcionó.

| Etapa | Color | Dónde |
| --- | --- | --- |
| 01 | rojo | inicio de `main` |
| 02 | naranja | ISViewer |
| 03 | amarillo | DragonFS y compresión |
| 04 | verde | `display_init` y `neo_vi_init` (VI) |
| 05 | cian | `rdpq_init` (RSP y RDP) |
| 06 | azul | mando |
| 07 | morado | sonido (`audio_init`, `mixer_init`) |
| 08 | magenta | `lspc_init` |
| 09 | rosa | `rdp_lspc_init` |
| 0A | marrón | `colour_init` |
| 0B | gris | caché de sprites |
| 0C | oliva | `nhw_init`, antes de leer la FlashRAM |
| 0D | verde azulado | FlashRAM leída |
| 10 | azul marino | arranca el 68000 |
| 11 | blanco | primer cuadro terminado |
| 20 / 21 | rojo oscuro / verde oscuro | antes / después de `video_frame` en cada cuadro |
| 40-4C | ámbar | diagnóstico: 40 `diag_frame`, 41-47 `diag_init`, 48-4C volcado manual a la SD, 4A/4B panel |

Batería incremental (`build/bisect/pulstar-<commit>-gN.z64`, todas con las etapas):

| ROM | Qué hace | Qué debe verse |
| --- | --- | --- |
| g0 | solo el arranque de libdragon; se para en 01 | rojo parpadeando |
| g1 | + VI (`display_init`, `neo_vi_init`); se para en 04 | verde parpadeando |
| g2 | + RSP y RDP (`rdpq_init` y un relleno por el RDP); se para en 05 | cian parpadeando |
| g3 | + mando y sonido (AI); se para en 07 | morado parpadeando |
| g4 | + cargas del cartucho (PI, DragonFS), caché de sprites y lectura de la FlashRAM; se para en 0D | verde azulado parpadeando |
| g5 | + el 68000 y su primer cuadro; se para en 11 | blanco parpadeando |
| g6 | juego completo sin diagnóstico | el juego, con la franja y el contador de cuadros avanzando |
| g7 | diagnóstico sin SD (registro solo por USB) | el juego con el panel |
| g8 | diagnóstico con la SD solo en el volcado manual (R+C-arriba 2 s) | el juego con el panel; `LOG USB, SD R+C-UP` |

Por cada ROM, apunta el color, las siete cifras de arriba a la izquierda y si el cuadro sigue contando. La primera ROM
que no llegue a su color parpadeante señala el paso que falla.

## Qué enviar

- El fichero `pulstar_diag_<commit>.csv` de la SD.
- Una foto del panel al final de la prueba, que se vean `OVER`, `DRY`, `LOST` y `RAM`.
- El nombre exacto de la ROM, que incluye el commit.
- El cartucho (SC64 y versión del firmware, o el modelo de EverDrive) y si había Expansion Pak.

## Pendiente

- ROM de réplica de los tramos de máxima carga: las entradas de `tools/pul_maxload.sh` desde el encendido. Necesita
  que la réplica arranque con la RAM de respaldo de la captura (`init_sram.bin`: LEVEL 1, PLAYER 6). Ese gancho en
  `src/kof_main.c` está pedido al carril A.

