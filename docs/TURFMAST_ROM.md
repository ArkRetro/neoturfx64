# Neo Turf Masters / Big Tournament Golf (`turfmast`, NGM-200, Nazca 1996)

## 1. Ficheros

La ROM del usuario viene como `.neo` (TerraOnion). `tools/neo_split.py FICHERO turfmast turfmast.zip` la separa
en los 9 ficheros de MAME 0.264 y comprueba tamaño, CRC-32 y SHA-1 de cada uno; `mame -verifyroms turfmast` da
el juego por bueno. Tabla: `tools/game.py`.

| Región | Fichero | Tamaño |
|---|---|---|
| 68000 | `200-p1.p1` | 2 MB: 0x000000-0x0fffff fijo y un banco de 1 MB en 0x200000 |
| fix | `200-s1.s1` | 128 KB |
| Z80 | `200-m1.m1` | 128 KB |
| ADPCM (A y B) | `200-v1` a `200-v4` | 8 MB |
| sprites | `200-c1`, `200-c2` | 8 MB (0x10000 teselas, `sprite_tiles`) |

* Cartucho `rom` de MAME: sin protección ni cifrado (`neobase`).
* El `p1` lleva sus dos megabytes cambiados de orden (`ROM_LOAD16_WORD_SWAP` en 0x100000 y `ROM_CONTINUE` en 0):
  `p1_halves` en `tools/game.py`. En el `.neo` ya vienen en el orden de la CPU.
* La imagen de `tools/game_program.py` es idéntica a la región de MAME (2 097 152 bytes) y a lo que ve la CPU en
  0x000000 y 0x200000 en el cuadro 900 (`tools/mame/dump_program.lua`).

## 2. Interrupciones (desensamblado)

* **IRQ1** (vector 25): 0xE440; si el bit 7 de 0x10FD80 está a 0 salta a la BIOS (0xC00438). RTE en 0xE4AC. Llama a
  0xD430 y 0xE4AE, a la BIOS (0xC004CE, 0xC0044A) y copia 0x102EAC al modo del LSPC (0x3C0006).
* **IRQ2** (vector 26): 0xE41C; la reconoce (0x3C000C = 2) y llama a la rutina cuyo puntero está en 0x102EA8. RTE en
  0xE43A. Las pantallas que la encienden: `docs/TURFMAST_NATIVO.md`.
* 0xE4AE lee el modo del LSPC y guarda su bit 3 (50/60 Hz) en 0x102EAE.

## 3. Capturas de MAME 0.264 (BIOS euro, DSW 0xbf, fecha fija; `build/cap/`, nunca en git)

* `chain_boot`: encendido sin mando, cuadros 1-3000.
* `chain_hole1`: moneda (1500), START (1600) y A cada 90 cuadros desde 1800, cuadros 1-5500: Alemania, primer hoyo.
  Con ese mismo guion se llega al segundo hoyo antes del cuadro 7000.

## 4. Pendiente

* Programa de sonido: comparte unos 10 KB con `250-m1` (Metal Slug X), medidos con ventanas de 12 bytes iguales en
  cualquier posición. Falta desensamblarlo y comparar rutinas y formatos.
* `tools/winbuilder` pide todavía los ficheros de Pulstar; el de este juego debe aceptar también el `.neo`.
