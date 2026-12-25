# Mapa de memoria

## 68000 (Neo Geo, según MAME 0.264 `neogeo.cpp`; capa en `src/neo/neo_hw.c`)

| Rango | Contenido |
|---|---|
| 0x000000-0x0fffff | P ROM fija (242-p1 descifrado) |
| 0x100000-0x10ffff | RAM de trabajo (64 KB) |
| 0x200000-0x2fffff | banco de 242-p2; 0x2ffffe selecciona el banco; protección en 0x20aaaa/0x205554 |
| 0x300000-0x3fffff | E/S: mandos, latch de sonido, sistema, calendario, LSPC |
| 0x400000-0x7fffff | paletas |
| 0xc00000-0xcfffff | BIOS |
| 0xd00000-0xdfffff | RAM de respaldo |

Puntos del programa verificados con trazas: `SYMBOLS.md`.

## RDRAM de la N64 (perfil de 8 MB)

Reparto medido y recortes: `docs/MEMORY.md`. Resumen de `kof98.z64` con
sonido en vivo (`INTEGRATION.md` §3.1): estático 4,37 MB, montón antes de la
caché 2,42 MB, caché de sprites de 967 bloques de 1 KiB (la BIOS necesita
634), 133 KB libres.

El perfil de 4 MB (SPEC §8) no está estudiado.
