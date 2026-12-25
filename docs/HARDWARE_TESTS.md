# Pruebas en consola real

Registro de las ROMs probadas en una N64 real, con su commit y el resultado. Las instrucciones de cada ROM están en
docs/DIAG_N64.md.

| Fecha | ROM (commit) | Cartucho | Resultado |
| --- | --- | --- | --- |
| 2026-12-17 | pulstar-diag-7adcf0c | SummerCart64 | Se cuelga tras el cuadro 0 con el fondo verde de la BIOS. El panel dibuja el cuadro 0 (CPU 35 ms, `LOG SD`, `AI clock off`), TOT y RDP siguen a 0. |
| pendiente | batería 3793aaa g0-g8 | SummerCart64 | Bisección incremental (DIAG_N64.md «Etapas de arranque»). |

Lo que dice la foto de 7adcf0c:
- `AI clock off`: `ai_clock_init` no lo activa si la TV no es NTSC o la frecuencia no es la de NTSC. En ares sale `on`.
  Si la consola es PAL, la cifra 7 de la batería lo dirá (0 PAL, 1 NTSC, 2 MPAL).
- `LOG SD`: la SD se detectó. 7adcf0c escribía la SD dentro del cuadro 0 (resumen en `n_frames % 3600 == 0`) y después
  en bloques. En ares nunca hay SD, así que esa ruta no se había ejecutado nunca.
