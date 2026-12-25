# Arquitectura

```
ROM del usuario (kof98.zip + neogeo.zip, verificada por hash)
   │  tools/verify_rom.py, tools/kof98_program.py (descifrado de p1, banco de p2)
   ▼
Compilación (fuera de git: build/, romfs/)
   ├─ tools/recomp68k.py   → C del programa 68000 (caliente residente, frío en superposiciones)
   ├─ tools/recompz80.py   → C del driver Z80 (m1)
   ├─ tools/build_sprites.c → C-ROM en bloques CI4 comprimidos
   └─ tools/build_romfs.py → ficheros del cartucho
   ▼
kof98.z64 (libdragon)
   ├─ src/neo/         hardware Neo Geo a nivel de registros: memoria, E/S, IRQ,
   │                   watchdog, bancos, uPD4990A, planificador de MAME (neo_sched.c)
   ├─ 68000            código recompilado + runtime (tools/recomp/m68k_rt.h)
   ├─ src/lspc.c       LSPC (neogeo_spr.cpp traducido) → rectángulos
   ├─ src/rdp_lspc.c   RDP: pens; src/rsp_rects.S y src/rsp_colour.S en la RSP
   ├─ src/spr_cache.c  caché de bloques de sprites en RDRAM
   ├─ src/audio/       snd_cpu: Z80 + YM2610 (ymfm traducido); FM en la RSP
   ├─ src/neo_vi.c     VI a la cadencia del Neo Geo
   └─ src/kof_main.c   bucle principal
```

Principios: se ejecuta el código original traducido, no una reimplementación;
el hardware se reproduce a nivel de registros y ciclos según MAME; cada pieza
se valida bit a bit contra capturas de MAME 0.264 (`TEST_RESULTS.md`).
Documentos de cada parte: `CPU.md`, `VIDEO.md`, `AUDIO.md`, `MEMORY.md`,
`INTEGRATION.md`.
