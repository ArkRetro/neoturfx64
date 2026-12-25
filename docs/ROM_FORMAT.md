# Formato de la ROM

Revisión: `kof98` de MAME 0.264 (MVS, NGM-2420), BIOS `euro` (`sp-s2.sp1`) de
`neogeo.zip`. Se identifica por CRC-32 y SHA-1 con `tools/verify_rom.py`
(tabla sacada de `mame -listxml kof98`).

| Fichero | Tamaño | Región | Uso en el port |
|---|---|---|---|
| 242-p1.p1 | 2 MB | 68000, cifrado por páginas de 0x200 | descifrado en la compilación (`tools/kof98_program.py`), recompilado |
| 242-p2.sp2 | 4 MB | 68000, en bancos | banco por la palabra de 0x2ffffe: valor v → 0x100000·(1+v); leído del cartucho por páginas de 4 KB |
| 242-s1.s1 | 128 KB | capa fix | banco en uso en RDRAM |
| sfix.sfix | 128 KB | fix de la BIOS | ídem |
| 000-lo.lo | 128 KB | zoom vertical | solo los primeros 64 KB (los que lee el LSPC) |
| sp-s2.sp1 | 128 KB | BIOS 68000 | recompilada con el programa |
| sm1.sm1 | 128 KB | BIOS Z80 | intérprete del núcleo Z80 de MAME |
| 242-m1.m1 | 256 KB | driver de sonido Z80 «Ver 1.7 98/06/16» | recompilado |
| 242-v1..v4 | 4 × 4 MB | ADPCM-A/B | leído del cartucho con caché de líneas de 256 B |
| 242-c1..c8 | 8 × 8 MB | sprites | bloques CI4 comprimidos, caché en RDRAM |

## Protección

Secuencia AA/55/90 en 0x20aaaa / 0x205554 que devuelve 00C2 00FD en 0x100
(fotograma 1737 de la captura); el juego copia código a 0x10fc00 y a
0x100000 (desde 0x924 o 0xf6304). Detalle en `CPU.md` §1 y §7.

Los ficheros de la ROM y todo lo derivado viven en `build/`, `romfs/` y
`downloads/`, fuera de git.
