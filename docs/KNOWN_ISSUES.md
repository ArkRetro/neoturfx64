# Problemas conocidos

Último commit estable en ares (bit a bit en el host): el de lane-b anterior a cada entrada.

## Arranque en SummerCart64 (abierto, máxima prioridad)

- Síntoma: pulstar-diag-7adcf0c se cuelga tras el cuadro 0 (HARDWARE_TESTS.md).
- Hipótesis, por orden:
  1. Escritura síncrona a la SD en los cuadros del juego (la primera, en el cuadro 0). Quitada en 3793aaa: la SD solo
     se toca en el volcado manual. Sin confirmar en consola.
  2. Consola PAL (`AI clock off`): rutas que solo se ejecutan fuera de NTSC. La cifra de TV de la batería lo dirá.
  3. Espera al RDP o a un syncpoint en el primer cuadro (TOT y RDP a 0).
  4. Muestreo de la RSP a 10 kHz.
- Revisado por lectura, sin fallo encontrado:
  - Lectura de la FlashRAM al arrancar: solo DMA, con búfer alineado y la caché invalidada antes; no espera el estado.
  - Cabecera: FlashRAM en el formato homebrew («ED» en 0x3C, 0x50 en 0x3F).
  - No se toca la temporización del PI dominio 1.
- Siguiente acción: resultados de la batería g0-g8 (DIAG_N64.md).

## Hipótesis descartadas (rendimiento)

- Cerrar las ventanas del Z80 cada 32 tramos: exacto, pero +1,36 ms/cuadro de cpu68k en ares (CPU.md).
- Puntos de control dentro de la ventana del Z80: solo ahorrarían 24 tramos por cuadro (CPU.md).
