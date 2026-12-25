# Pulstar: análisis de la ROM (carril C, fase 1)

Todo lo de este documento sale de los ficheros del usuario (`pulstar.zip`, `neogeo.zip`, comprobados por SHA-1
contra `mame -listxml pulstar` de MAME 0.264), del desensamblado de la P ROM y de la BIOS euro (`tools/m68k.py`) y de
capturas de MAME 0.264. Donde un dato viene de otra fuente se dice. Nada de esto entra en git salvo este texto y las
herramientas.

## 1. Juego y ficheros (MAME 0.264)

| | |
|---|---|
| Máquina MAME | `pulstar`, padre `neogeo`, clase `mvs_led_state`, configuración `neobase`, `empty_init` (sin protección ni cifrado), Aicom 1995, NGH-089 |
| P ROM | `089-p1.p1` 1 MB (SHA-1 b864d0ec…) en 0x000000; `089-p2.sp2` 2 MB (SHA-1 fc5da282…) en 0x100000 de la región `cslot1:maincpu` (0x300000, `ROM_LOAD16_WORD_SWAP`: el fichero va con los bytes de cada palabra intercambiados) |
| S ROM | `089-s1.s1` 128 KB |
| M ROM | `089-m1.m1` 128 KB |
| V ROM | `089-v1.v1`, `089-v2.v2`, 4 MB cada una (ADPCM-A, 8 MB) |
| C ROM | `089-c1`…`c6` 4 MB, `c7`/`c8` 2 MB (0x1c00000 de sprites) |
| BIOS usada | `euro` (`sp-s2.sp1`, SHA-1 4f5ed710…), byte de región en 0xc00401 = 0x02 (Europa), 0xc00400 = 0x80 |

Imagen de trabajo (no en git): `build/prog/pulstar_68k.bin`, p1 + sp2 con las palabras en orden 68000
(0x300000 bytes); `build/rom/sp-s2.be` igual para la BIOS. Mapa estático: `python3 tools/m68k_map.py --image
build/prog/pulstar_68k.bin --out build/map` (sale con el nombre `kof98_map.json`/`kof98.lst` heredado).

### Manifiesto de los ficheros

Calculado sobre los ficheros del usuario (contenido descomprimido de cada miembro del zip; `python3 -c` con `zipfile`,
`zlib.crc32` y `hashlib.sha256`). De `neogeo.zip` solo los que usa `pulstar` con la BIOS euro: `sp-s2.sp1` (BIOS),
`sm1.sm1` (Z80 de la BIOS), `sfix.sfix` (capa fija) y `000-lo.lo` (tabla de zoom, también la carga MAME). Solo hashes. Tamaños y CRC32 coinciden con `mame -listxml pulstar` de MAME 0.264.

| Zip | Fichero | Bytes | CRC32 | SHA-256 |
|---|---|---|---|---|
| `pulstar.zip` | `089-c1.c1` | 4194304 | `f4e97332` | `fc634e1b61fb1b7fa29d3175b50c802eb96fedad9e1704a347c4fbcf0b025188` |
| `pulstar.zip` | `089-c2.c2` | 4194304 | `836d14da` | `a6013ace9b5ae68399be9f6628c3642eedf21f0f53307e4ac861873cdd97d3c9` |
| `pulstar.zip` | `089-c3.c3` | 4194304 | `913611c4` | `10d2a47e50585aaa39925b9c43983aff28a8e08dd02604d88db23f50278712db` |
| `pulstar.zip` | `089-c4.c4` | 4194304 | `44cef0e3` | `4666c8499987b01176a2cbf6ff8f119665ba845efbc80b91d3f5dcbbf4b938f3` |
| `pulstar.zip` | `089-c5.c5` | 4194304 | `89baa1d7` | `84dc2d98ef2a2c2f49fa3bbb9cc24c3f58ce327e626eb18633b63b3dade5c519` |
| `pulstar.zip` | `089-c6.c6` | 4194304 | `b2594d56` | `4aa369d444609bbe10fcb546ac518d722bb0a905c1f083dc634c96ac02cd8c8b` |
| `pulstar.zip` | `089-c7.c7` | 2097152 | `6a5618ca` | `b492dfe7959c0358e9d8168534f9ffef001842207e8c7fe556a4041b4ae24631` |
| `pulstar.zip` | `089-c8.c8` | 2097152 | `a223572d` | `f2d533a993ba64aac01cb32aafb0593585f95cb7d246c74a82f53220cf256557` |
| `pulstar.zip` | `089-m1.m1` | 131072 | `ff3df7c7` | `62fdc51a4d8fefc4512b49077083d2dbcda096e70b5713d0d510adb6e1b64e40` |
| `pulstar.zip` | `089-p1.p1` | 1048576 | `5e5847a2` | `b96a30d2d92a93862a206a1f918cb97f1a486a4baba7f823698796570fc9d4bf` |
| `pulstar.zip` | `089-p2.sp2` | 2097152 | `028b774c` | `f96aed63564118ad5cfef8a2493661fef316a7edf153c1298c1993b667b728e6` |
| `pulstar.zip` | `089-s1.s1` | 131072 | `c79fc2c8` | `89562783baeaf27b81d345d388f7fc3c18f94a3d7fe1f3688fb2d3329e3395ed` |
| `pulstar.zip` | `089-v1.v1` | 4194304 | `6f726ecb` | `9f6fc895fa7707861c416ff4ae1888e4e2a6c0aa4a040cf51710897664d341ea` |
| `pulstar.zip` | `089-v2.v2` | 4194304 | `9d2db551` | `4a7a1fee5dcf931dfa61a4b35db7b4cca122091d0a012ddd39707ce9ef974151` |
| `neogeo.zip` | `000-lo.lo` | 131072 | `5a86cff2` | `2a76f023dc578804c6bcd58ed514ffc04fcb433b3bd75d4452575ffda57a0707` |
| `neogeo.zip` | `sfix.sfix` | 131072 | `c2ea0cfd` | `fcf51e688c006408be92c5adaf37d4302d05e7e681193dd0623072e53915c90e` |
| `neogeo.zip` | `sm1.sm1` | 131072 | `94416d67` | `fdc811988098d008d1aa6aed6fdc4e5c9ba034c5505ceb6808eef3af66fc95ab` |
| `neogeo.zip` | `sp-s2.sp1` | 131072 | `9036d879` | `ae1c5cc9a0acdead8a3d5a16ee84f575582f2209677464b05a2b8b0451f658a1` |

## 2. Vectores (0x000000-0x0000ff)

| Vector | Valor | Nota |
|---|---|---|
| SP inicial | 0x0010f300 | |
| Reset | 0x00c00402 | BIOS (el cartucho no arranca solo: lo lanza la BIOS) |
| Bus, dirección, ilegal | 0xc00408, 0xc0040e, 0xc00414 | BIOS |
| División por cero, CHK, TRAPV | 0x570, 0x572, 0x574 | cartucho: `bra.s *` (cuelga) |
| Privilegio, traza | 0xc0041a, 0xc00420 | BIOS |
| Línea A / F | 0x576, 0x578 | cartucho: `bra.s *` |
| 12-23 | 0xc00426 (el 15, 0x3c: 0xc0042c) | BIOS |
| Espuria (24) | 0xc00432 | BIOS |
| **IRQ1 (25), VBlank** | **0x000584** | MAME `m_vblank_level = 1` |
| **IRQ2 (26), temporizador (posición de pantalla)** | **0x0005b8** | MAME `m_raster_level = 2`: Pulstar la usa |
| IRQ3 (27) | 0x00057a | `bra.s *` |
| IRQ4-7 | 0x57c, 0x57e, 0x580, 0x582 | `bra.s *` |

(0x570-0x583 son diez palabras `0x60fe` = `bra.s *`: las excepciones que van ahí cuelgan la CPU a propósito.)

Manejador IRQ1, 0x000584:

```
000584 tst.b  $10fd80          ; BIOS_SYSTEM_MODE
00058A bmi.w  $594             ; bit 7 = 1: el juego manda
00058E jmp    $c00438          ; si no, el de la BIOS (SYSTEM_INT1)
000594 movem.l d0-d7/a0-a6,-(sp)
000598 jsr    $1ef6
00059E move.w #4,$3c000c       ; reconoce la IRQ de VBlank
0005A6 move.b d0,$300001       ; perro guardián
0005AC jsr    $c0044a          ; SYSTEM_IO de la BIOS (mandos, monedas)
0005B2 movem.l (sp)+,d0-d7/a0-a6
0005B6 rte
```

Manejador IRQ2, 0x0005b8: guarda registros, `jsr $1e9c`, `move.w #2,$3c000c` (reconoce la IRQ de temporizador),
`rte` en 0x0005ce. 0x1e9c copia 32 bytes de paleta (0x4015a0→0x4015c0, o 0x401480→0x401400 según 0x101320 /
0x101006): cambios de paleta a mitad de pantalla.

Para las capturas en cadena (`tools/mame/capture_chain.lua`): `KOF_IRQ_PC=584 KOF_RTE_PC=5b6`; las de la BIOS
(0xc00438 y su RTE 0xc11678) son las mismas que en KOF '98 porque la BIOS es la misma.

## 3. Cabecera del cartucho (0x000100-0x000139)

| Dirección | Contenido | Valor | Quién lo lee (BIOS euro) |
|---|---|---|---|
| 0x100 | "NEO-GEO" + 0x00 | 4e 45 4f 2d 47 45 4f 00 | 0xc12ffa… (`lea $100.w`) |
| 0x108 | NGH (palabra) | **0x0089** | 0xc11f76 |
| 0x10a | dirección final de la suma de bytes desde 0 | 0x00080000 | 0xc16c1e (bucle `add.b (a0)+` de 0 a ese valor) |
| 0x10e | puntero a la zona de la RAM de trabajo que se guarda en la RAM de respaldo | 0x00100000 | 0xc12350 |
| 0x112 | longitud de esa zona | 0x1000 | 0xc12356 (copia a 0xd00320 + ranura·0x1000) |
| 0x114 | indicador de presentación (eye-catcher) | 0x00 (la hace la BIOS) | 0xc111ae, 0xc11f7c |
| 0x115 | banco de sprites del logo de la presentación | 0x01 | 0xc17f7e |
| 0x116 | tabla soft DIP, Japón | **0x000003b8** | |
| 0x11a | tabla soft DIP, EE. UU. | **0x00000200** | |
| 0x11e | tabla soft DIP, Europa | **0x00000200** | |
| 0x122 | `jmp $0005d0` USER | | 0xc112ce |
| 0x128 | `jmp $0008aa` PLAYER_START | | 0xc1174e |
| 0x12e | `jmp $0005f2` DEMO_END (`rts`) | | 0xc118c0 |
| 0x134 | `jmp $0005f4` COIN_SOUND (`move.b #$7f,$320000; rts`) | | 0xc12a06 |

La BIOS elige la tabla soft DIP con su byte de región: `move.b $c00401,d0; add.w d0,d0; add.w d0,d0; addi.l
#$116,d0; movea.l d0,a1; movea.l (a1),a0` (0xc12286 y 0xc1a144). Con la BIOS euro (región 2) lee 0x11e →
**0x000200**: la misma tabla que EE. UU.

Los nombres de las entradas (USER, PLAYER_START…) son los habituales de la documentación de Neo Geo; lo que está
comprobado es que la BIOS salta a cada una desde las direcciones dadas.

### USER (0x5d0)

`moveq #0,d0; move.b $10fdae,d0` (BIOS_USER_REQUEST); salta por la tabla de 0x5e2:

| Petición | Destino | Qué hace |
|---|---|---|
| 0 (inicializar) | 0x5fe | `jsr $6c0` (borra 0x100000-0x101fff vía 0x1700), `bsr $a42` (soft DIPs a la RAM de respaldo, abajo), `bsr $612` (valores iniciales en 0x100000-0x100038), `jmp $c00444` |
| 1 (presentación) | 0xc00444 | directamente SYSTEM_RETURN de la BIOS (el juego no hace presentación propia; 0x114 = 0) |
| 2 (demo) | 0x68a | `jsr $6d0`, `clr.w $10100a`, `move.b #$ff,$10110c`, `jmp $202e` |
| 3 (título) | 0x6a4 | `jsr $6d0`, `move.w #$ffff,$10100a`, `move.b #$ff,$10103c`, `jmp $202e` |

0x6d0 rehace los valores iniciales si 0x100008…0x100028 están a cero, y si 0x10003a = 0 sigue con la puesta en marcha
del hardware: **`move.w #0,$2ffff0` (0x710, banco 0 de la P2)**, borrado de 0x101000-0x10ffff, LSPC, paleta…

## 4. Soft DIP

### Formato

Comprobado con la BIOS (0xc1a156: copia 16 bytes de nombre y luego los campos) y con la captura: tras el arranque
con NVRAM nueva la BIOS deja en 0x10fd84 (copia de trabajo) y el juego (0xa64) en la RAM de respaldo 0xd00220
(ranura 0) los 16 bytes

```
ff ff ff ff ff ff 00 00 00 00 03 00 00 01 00 00      (captura chain_boot, IRQ 2580)
```

que son exactamente lo que da la tabla con esta lectura: bytes 0x10-0x11 y 0x12-0x13 dos tiempos (0xffff = no hay),
0x14 y 0x15 dos cuentas (0xff = no hay), 0x16-0x1f diez opciones con el nibble alto = opción por defecto y el bajo =
número de opciones (0 = no hay); después, textos de 12 caracteres: por cada opción su título y sus valores.

### Tabla europea / EE. UU. (0x000200)

Nombre: `PULSTAR` (16 bytes). Tiempos y cuentas: ninguno (`ff ff ff ff ff ff`). Opciones (0x216):
`04 02 02 02 38 02 02 14 00 00`.

| # | Byte | Título (0x220…) | Valores | Por defecto | Copia de trabajo, lector en la P ROM |
|---|---|---|---|---|---|
| 1 | 0x04 | PLAYER | 3, 4, 5, 6 | 0 = **3** | 0x10fd8a (0x994) |
| 2 | 0x02 | CONTINUE | WITH, WITH OUT | 0 = **WITH** | 0x10fd8b (0x367fc) |
| 3 | 0x02 | DEMO SOUND | WITH, WITH OUT | 0 = **WITH** | 0x10fd8c (0x1248, 0x36244) |
| 4 | 0x02 | HOW TO PLAY | WITH, WITH OUT | 0 = **WITH** | 0x10fd8d (0x3a932, 0x3d838) |
| 5 | 0x38 | DIFFICULTY | LEVEL 1 … LEVEL 8 | 3 = **LEVEL 4** | 0x10fd8e (0x976, 0xf32, 0xb158, …) |
| 6 | 0x02 | CREDIT INDI. | WITH, WITH OUT | 0 = **WITH** | 0x10fd8f (0x2362) |
| 7 | 0x02 | LEVEL INDI. | WITH, WITH OUT | 0 = **WITH** | 0x10fd90 (0xf0c) |
| 8 | 0x14 | ONEUP TIMING | 200k / 200k, 300k / 200k, 300k / 300k, 400k / 300k | 1 = **300k / 200k** | 0x10fd91 (0x10a8, 0x10c4) |
| 9-10 | 0x00 | — | | | |

34 textos de 12 bytes desde 0x220 hasta 0x3b7; la tabla japonesa empieza justo después.

### Tabla japonesa (0x0003b8)

Mismo nombre, mismos tiempos/cuentas y los mismos bytes de opciones (`04 02 02 02 38 02 02 14 00 00`): las ocho
opciones son las mismas con los títulos en el juego de caracteres japonés de la S ROM de la BIOS (bytes ≥ 0x80) y los
valores numéricos (3-6, LEVEL 1-8, 200k / 200k…) en ASCII; termina en 0x56f.

Con la configuración de las capturas (BIOS euro, NVRAM nueva) rigen los valores por defecto: 3 vidas (el contador
0x10132a empieza en 2 y baja a 1 y 0 en cada pérdida, visto en las capturas), continuación sí, sonido en la demo,
pantalla de cómo jugar, dificultad LEVEL 4, indicador de crédito y de nivel, vida extra a 300 000 y luego cada 200 000.

## 5. Bancos de la P2 (sp2)

MAME (`neogeo_base_state::write_banksel`, instalado en 0x2ffff0-0x2fffff porque la región es mayor que 1 MB): el
banco es `dato & 7`; la ventana 0x200000-0x2fffff ve `(banco + 1) · 0x100000` de la región; si `(banco + 1) ·
0x100000 >= 0x300000` (banco ≥ 2) MAME avisa y usa el banco 0. Al encender (`init_cpu`) la ventana está en
0x100000 (banco 0). Así que hay **dos bancos útiles**: 0 = sp2 0x000000-0x0fffff, 1 = sp2 0x100000-0x1fffff.

Escrituras al registro de banco en la P ROM (búsqueda de toda referencia absoluta a 0x2ffff0-0x2fffff en p1+sp2;
solo hay dos):

| PC | Instrucción | Cuándo |
|---|---|---|
| 0x000710 | `move.w #0,$2ffff0` | puesta en marcha (0x6d0, peticiones 2 y 3 de USER) |
| 0x00c3ac | `move.w d4,$2ffff0` | rutina de objetos 0xc392: `d4 = tabla_0xc4c6[(31,a0)]` |

La tabla de 0xc4c6 tiene 18 palabras indexadas por el byte 31 del objeto: índices 0-11 → banco 0, 12-17 →
banco 1. A continuación 0xc3bc carga `a1 = tabla_0xb0002[(31,a0)]` (17 punteros largos: 0-3 en la P1, 0xb0046…;
4-11 en 0x200000-0x2eb000; 12-16 en 0x200000-0x2c0000) y de ahí `a1 = (a1)[(32,a0)]`: la P2 guarda datos de
animación/sprites que se leen por la ventana, con el banco puesto justo antes de cada lectura. No hay código
ejecutado en 0x200000-0x2fffff en las trazas (sección 7).

En la captura `chain_boot` (encendido → fotograma 3000, sin mandos) el registro de banco recibe: una vez 0 desde
0x710 y 13 866 escrituras desde 0xc3ac (11 296 de 0, 2570 de 1).

## 6. Uso de la BIOS

Llamadas y saltos del cartucho a la BIOS (búsqueda de `jsr/jmp $c00xxx` absolutos en p1+sp2):

| Entrada | Nombre habitual | Veces | Desde |
|---|---|---|---|
| 0xc00438 | SYSTEM_INT1 | 1 (jmp) | IRQ1, 0x58e, con BIOS_SYSTEM_MODE bit 7 = 0 |
| 0xc00444 | SYSTEM_RETURN | 5 (jmp) | 0x60c, 0x38186, 0x381fa, 0x3b770, 0x3e676 |
| 0xc0044a | SYSTEM_IO | 1 | IRQ1, 0x5ac |
| 0xc00450 | CREDIT_CHECK | 4 | 0xd82, 0xde8, 0xe54, 0x369da |
| 0xc00456 | CREDIT_DOWN | 1 | 0x369ea |
| 0xc00468 | CARD | 10 | 0x37a22, 0x37bc0, 0x37c1c, 0x37c9a, 0x3ab60, … |
| 0xc0046e | CARD_ERROR | 9 | 0x37a46, 0x37be4, 0x37cb2, 0x3ab78, … |
| 0xc004c8 | LSP_1st | 1 | 0xf70 |

Variables de la BIOS en 0x10fd80-0x10fdff que lee o escribe el cartucho (referencias absolutas): 0x10fd80
(BIOS_SYSTEM_MODE, 37), 0x10fd82 (8), 0x10fd84-0x10fd93 (soft DIPs, arriba), 0x10fd96-0x10fd9e (mandos P1/P2,
~80), 0x10fdad-0x10fdb7 (petición USER 0x10fdae, estado de jugadores 0x10fdaf, créditos 0x10fdb0-0x10fdb3, inicio
0x10fdb4, 0x10fdb6-0x10fdb7), 0x10fdc4-0x10fdd1 (tarjeta de memoria, con CARD) y 0x10fdda. Lista completa con su
recuento: el script de la sección 8.

Los nombres de las entradas de la BIOS son los de la documentación pública de Neo Geo; para el port vale lo que hace
el código de `sp-s2.sp1`, que se ejecuta desde las capturas (las trazas cubren la BIOS igual que el cartucho).

## 7. Capturas de MAME 0.264

Condiciones comunes: `pulstar`, BIOS euro, DSW 0xbf (SW:7 Free Play encendido, el resto apagado; MAME lo toma de
`cfg/pulstar.cfg`, copia en `cfg/pulstar.cfg.src`), NVRAM nueva, fecha de encendido fija `KOF_EPOCH=1796539434` con
`build/fixtime.so` (`tools/mame/fixtime.c`). Cada captura se rehace con su `run.sh`. Todo en `build/` (fuera de git).

Formato: el de `tools/mame/capture_chain_vidirq.lua` (el de las capturas `chain_*` de KOF que usan
`check_native.sh`/`framediff.py` y `kof98-native-check`): `debug.log` (registros + `totalcycles` en cada entrada de
IRQ1, `RESET`, toda la E/S, paleta y escrituras a la ventana del cartucho con su ciclo), `e{n}_ram/sram/bank/vec.bin`
en cada IRQ1, `init_*.bin`, `frames.txt`, `frame_N.bin` (capture_video) y `vidirq.bin` (VRAM y paleta en cada IRQ1).
Para que quepan, `tools/cap_chain.sh` las compacta mientras MAME escribe:

| Fichero de MAME | Se guarda como | Recuperar |
|---|---|---|
| `debug.log` | `debug.log.xz` | `xz -dk debug.log.xz` (o `xz -dc … \| …`) |
| `vidirq.bin` | `vidirq.bin.xz` | `xz -dk` |
| `frame_*.bin` | `frames_video.tar.xz` | `tar xJf frames_video.tar.xz` |
| `e{n}_*.bin` | `e_chunks/e?????.tar.xz` (bloques de 500 IRQ) | `python3 tools/cap_compact.py unpack DIR [PRIMERA [ÚLTIMA]]` |

(`debug.log` no puede ser una FIFO: MAME lo escribe con `pwrite` y con una FIFO reintenta sin fin.
`cap_compact.py stream` lo copia a xz según crece y libera con `fallocate PUNCH_HOLE` lo ya copiado; los ficheros
recuperados son los de MAME bit a bit.)

### Capturas hechas (`build/cap/`)

| Captura | Qué | Fotogramas | IRQ1 | Tamaño |
|---|---|---|---|---|
| `chain_boot` | NVRAM nueva, sin mandos: arranque de la BIOS, reinicio del watchdog tras el fotograma 290, presentación, logo de Aicom, intro, inicio de la primera demo | 1-3000 | 2587 | 15 MB |
| `chain_attract` | NVRAM nueva, sin mandos: el ciclo de attract completo (demos con palabra de fase 0x101320 = 2 en 2117, 4 en 6962, 3 en 11804, 1 en 16634; título, BEST PILOTS y la presentación entre ellas) hasta la presentación del ciclo siguiente (~19950) | 1-20100 | 19672 | 98 MB |
| `chain_warm` | RAM de respaldo ya inicializada (`saveram0` = la NVRAM que dejó la pasada `chain_boot`; `init_sram.bin`), sin mandos: la BIOS no reinicia por watchdog | 1-3000 | 2815 | 15 MB |
| `chain_play_s2` | NVRAM nueva; START 2400, A 2856, Down 2984, A 2994 → STAGE 2 (0x101320 = 3 en el 3807), luego sin mandos | 1-5000 | 4585 | 23 MB |
| `chain_opts_s1` | `saveram0` con las soft DIP de la ranura 0 a `03 01 01 01 07 01 01 03 00 00` (PLAYER 6, sin continuación, sin sonido en demo, sin cómo jugar, LEVEL 8, sin indicadores, ONEUP 400k/300k); START 2400; la selección de fase se agota en STAGE 1, se pierden las 6 vidas, GAME OVER sin continuación (~7800), BEST PILOTS, attract (~8700). En la captura 0x10fd84 = `ff ff ff ff ff ff 03 01 01 01 07 01 01 03 00 00` y 0x10132a = 5 | 1-9000 | 8810 | 45 MB |
| `chain_play_s1` | STAGE 1 entera jugada (entradas de `tools/mame/pul_search.lua`), sin perder vidas hasta el jefe y STAGE CLEAR (~20700); 0x101320 = 3 (fase siguiente) desde el 20787; desde el 21387 se deja perder vidas: pantalla CONTINUE (~23100) y continuación con START | 1-24387 | 23970 | 144 MB |
| `chain_irq2` | STAGE 2 (Down en la selección) jugada hasta que 0x101a9a != 0 (fotograma 14363): desde ahí 0x1ef6 escribe 0x6d0 en 0x3c0006 y salta la IRQ2 (0x5b8); desde el 14963 pérdidas y continuación. Primera escritura 0x6d0 en la IRQ1 13950 (pc 0x1f10), 889 IRQ2 reconocidas (escrituras 2 a 0x3c000c) | 1-16163 | 15749 | 102 MB |
| `chain_boot_vid` | como `chain_boot`, con fotograma de vídeo en 70-345, 527, 528, 531, 1003-1005 y 1007 (los pedidos por el carril A) | 1-1010 | 597 | 4,9 MB |
| `chain_game_s2` | ventana de la partida completa (`build/cov/game`): sigue a `chain_play_s1` desde su STAGE CLEAR (20787), fase de palabra 3 (contador de fases 0x101adc = 2) hasta su STAGE CLEAR; 8689 IRQ2 reconocidas, primera escritura 0x6d0 en pc 0x1f10 | 20787-41391 | 20604 | 146 MB |
| `chain_game_s3` | ventana siguiente: contador 3, palabra 2, hasta su STAGE CLEAR (2 IRQ2) | 41391-67541 | 26149 | 176 MB |
| `chain_game_s4` | ventana siguiente: contador 4, palabra 4, hasta su STAGE CLEAR (sin IRQ2) | 67541-89746 | 22205 | 147 MB |
| `chain_game_s5` | ventana siguiente: contador 5, palabra 5, hasta su STAGE CLEAR; 10004 IRQ2 reconocidas, primera escritura 0x6d0 en pc 0x1f62 | 89746-108347 | 18601 | 137 MB |
| `chain_game_s6a` | ventana siguiente: contador 6, palabra 6, desde la STAGE CLEAR de la fase 5 hasta el punto más lejano de la búsqueda guiada (la fase no se termina en la ventana), sin pérdidas; reproducción desde el encendido ramsum b8fb8bab en el 145998; `init_sram.bin` de la IRQ 0 de la ventana. Allí matan sobre todo los misiles 0x0604 (0x2a0ae): salen de (176,32), (144,96), (144,224) o (176,288) (tabla 0x2a0fa) a velocidad 0x500 y, con (62) entre 5 y 192, giran hacia la nave (0xbb5a, 0xbafe con 0x9c) | 108347-145998 | 37651 | 246 MB |
| `chain_game_s6b` | partida completa `build/cov/game/full_197008.txt` (docs/REGRESSION_TESTS.md 3; mismas entradas que `chain_game_s6a` hasta el 140000): fase 6 desde el 140000, jefe 0x0607 vencido, palabra 6 en el 142662 | 140000-143262 | 3262 | 28 MB |
| `chain_game_s7` | la misma partida: fase siguiente, del 142662 a su cambio de palabra en el 159126 | 142662-159726 | 17064 | 127 MB |
| `chain_game_s8` | la misma partida: fase siguiente, del 159126 al 176760 | 159126-177360 | 18234 | 137 MB |
| `chain_game_s9` | la misma partida: última fase (contador 9, palabra 9) desde el 176760, su jefe y la entrada en el final (estado de jugador de la BIOS 0x10fdb6 = 0 en el 193008) | 176760-193100 | 16340 | 113 MB |
| `chain_ending` | la misma partida sin pulsar nada desde el 193008: el final entero (tarea 0x3899c, docs/COVERAGE.md), los créditos, el contador a 10, ENTER YOUR INITIALS, GAME OVER, BEST PILOTS y el attract; reproducción desde el encendido: ramsum 13e5231f en el 201000 | 193008-201000 | 7992 | 42 MB |
| `chain_easy_s2` | partida LEVEL 1 / PLAYER 6 (`saveram0`, soft DIP de la ranura 0 `03 00 00 00 00 00 00 01 00 00`): fase de palabra 3 (contador 2) desde la STAGE CLEAR de la fase 1 (18079) hasta la suya (34265), sin perder vidas; reproducción ramsum 4f70a26a en el 34865; `init_sram.bin` de la IRQ 0 de la ventana | 18079-34265 | 16187 | 112 MB |
| `chain_2p` | dos jugadores por turnos (P2 copia los mandos de P1, ambos START en 2400: 0x904 y 0x938), cambio de jugador 0x101736 en cada nave perdida, GAME OVER de P1 antes del 7000, CONTINUE de P2 agotado, GAME OVER de P2 antes del 9000, attract | 1-9600 | 9182 | 51 MB |
| `chain_best` | `saveram0` (tabla por defecto); STAGE 1 hasta 50000 puntos y STAGE CLEAR, luego se pierden las naves sin continuar: 102670 puntos, entrada de nombre (0x10fdb6 = 3, ~24600), récord en segundo lugar de la tabla de 0x100000 y en la NVRAM (0x320-0x359 de `saveram`, palabras con bytes invertidos), GAME OVER ~25200, attract | 1-26500 | 26308 | 159 MB |

Total en disco de las siete primeras capturas: 442 MB (descomprimidas pasarían de 10 GB: solo `debug.log` de `chain_play_s1`
son 2-3 GB). Ritmo: unos 10 fotogramas por segundo de MAME con depurador en una sola CPU libre.

El fotograma N es el mismo estado en todas las herramientas (MAME sin depurador cuenta desde 1; con depurador hay un
`frame_done` más al encender, docs/BUGS.md). Las entradas (`inputs.txt`) usan ese número.

### Mandos, pausa y continuación

- Mandos (MAME `:edge:joy:JOY1`): palanca, `P1 A` = disparo (mantenido = carga), START (`:edge:joy:START`).
  Free Play: START empieza sin moneda.
- Tras START: pantalla de cómo jugar (si la soft DIP HOW TO PLAY = WITH; A la termina), luego STAGE SELECT (STAGE 1-4;
  no acepta mandos hasta ~70 fotogramas después de aparecer; con HOW TO PLAY = WITH OUT tiene cuenta atrás y elige la
  marcada). Palabra de fase 0x101320 según la entrada elegida: STAGE1 → 1, STAGE2 → 3, STAGE3 → 2, STAGE4 → 4; tras
  STAGE 1 viene la fase con palabra 3.
- Vidas: 0x10132a (PLAYER 3 → empieza en 2). Al perder la última: CONTINUE con cuenta atrás desde 9; START continúa
  (con CONTINUE = WITH). Tras una pérdida se reaparece en un punto de control.
- Pausa: el juego sí tiene una, con SELECT (0x2A8C en el bucle de la fase, 0x3602A en la tarea de pausa: «PAUSED»
  parpadeando en la fila 14), pero en el MVS es inalcanzable: la BIOS enmascara SELECT (`andi.b #$55` en 0xC185B2
  antes de guardar 0x10FDAC/AD). El port no la usa: tiene su propia pausa con START, que para la máquina entera y
  dibuja el «PAUSED» del juego (`docs/CONTROLES.md`, «Pausa con START»). Aparte, el MVS
  tiene el interruptor «Freeze» (bit 7 del puerto DSW en MAME), que para el hardware, no el código; no se ha
  capturado.

### Partidas con entradas grabadas (`tools/pul_search.sh`, `tools/mame/pul_search.lua`)

Estímulo, no lógica del juego: MAME sin depurador, apertura fija (START, A, selección), luego tramos de 20 fotogramas
de entradas al azar (dirección durante parte del tramo, A pulsado a ráfagas, mantenido o suelto). Al empezar cada tramo
se guarda un estado de MAME; si al acabar un tramo bajó el contador de vidas, se carga el estado de 4 tramos antes (más
atrás cuantas más veces falle el mismo punto) y se prueba otra cosa. Solo quedan en `inputs.txt` las entradas de la
rama que siguió. Al cargar un estado se reponen los mandos que tenía la máquina al guardarlo (la parte del fotograma
que corre tras el `frame_done` usa esos), y así la partida reproducida desde el encendido es idéntica: comprobado con
`cov_sum.lua` (suma de toda la RAM de trabajo) en el último fotograma: `play_s1` 6e125172 en el 24387 (2762 cargas),
`play_s2` bc1b1b5c en el 16163 (3513 cargas), prueba corta 3d0a8540 en el 5000 (65 cargas).


Las ventanas (`chain_game_sN`, `KOF_FIRST` > 1) se hacen con `tools/pul_game_cap.sh NOMBRE ENTRADAS PRIMERO ÚLTIMO`:
la máquina corre desde el encendido con las mismas entradas y solo se escribe la ventana (`KOF_VIDIRQ_WINDOW=1`); cada
una empieza en el fotograma del STAGE CLEAR anterior. Las fases de la partida completa salen de `tools/pul_stages.sh`:
una búsqueda por fase que reanuda reproduciendo las entradas anteriores (`PUL_PREFIX`/`PUL_RESUME`) y termina cuando
cambia el contador 0x101adc. Cuando un punto no tiene salida (`PUL_MAXDEPTH`), con `PUL_ACCEPT=1` se acepta la
pérdida (y la continuación con START si sale CONTINUE) y no se vuelve atrás de ese punto. Comprobación por
reproducción sin estados (`tools/pul_replay.sh`): fase 2 bca36e8a en 41991, fase 3 00d17990 en 68141, fase 4 85b34a7d
en 89746, 2P e1799c79 en 16000, BEST PILOTS 10b0437d en 30685 (con `saveram0`).

## 8. Cobertura

Trazas de PC de MAME 0.264 (como las `tr_*` de KOF): cada captura se reproduce con el depurador y su traza de
instrucciones (`tools/cov_trace.sh`, `tools/mame/trace_pcs.lua` → FIFO → `tools/cov_pcs.py`) con las mismas
condiciones (fecha, DSW, `saveram0`, `inputs.txt`). Salida `pcs.jsonl` en el formato que leen `native68k.py`,
`native_funcs.py` y `m68k_map.py` (`--trace`/`--cover`): cada PC en el primer fotograma que lo ejecuta, más las aristas
de los saltos indirectos. Directorios en `build/cov/` (cada uno con su `run.sh`):

| Traza | Reproduce | Fotogramas | PCs | Aristas indirectas |
|---|---|---|---|---|
| `tr_attract` | `chain_attract` (incluye todo `chain_boot`) | 20100 | 13 793 | 411 |
| `tr_warm` | `chain_warm` | 3000 | 9568 | 234 |
| `tr_opts_s1` | `chain_opts_s1` | 9000 | 10 779 | 264 |
| `tr_play_s1` | `chain_play_s1` | 24387 | 17 593 | 560 |
| `tr_irq2` | `chain_irq2` (incluye la partida de `chain_play_s2`) | 16163 | 14 516 | 444 |

Unión: **23 222 PCs** (P1 21 327, BIOS 1895; ninguno en la ventana 0x200000-0x2fffff ni en RAM: la P2 son solo datos),
775 aristas indirectas. `python3 tools/pul_cov.py build/cov/tr_*/pcs.jsonl --out build/cov/uncovered.txt`.

Mapa de la P1 por descenso recursivo (`tools/m68k.py`) desde los vectores, las entradas de la cabecera, los destinos
indirectos vistos y todos los PCs trazados: 23 020 instrucciones (93 000 bytes), de las que las trazas ejecutan
21 327 (85 430 bytes, 91,9 %). Rutinas (destinos de llamada) en ese mapa: 927; entradas por alguna traza: 915.

Rutinas del mapa que ninguna traza ejecuta (12, 205 instrucciones; `build/cov/uncovered.txt`):

| Rutina | Instr. | Llamada desde |
|---|---|---|
| 0x000938 | 9 | 0x8e2, 0x8f2 |
| 0x000afe | 2 | 0xa9e |
| 0x000b50 | 19 | 0xb38, 0xb44 |
| 0x000b92 | 11 | 0xb2c |
| 0x002d78 | 15 | 0x2ce0, 0x2d56 |
| 0x00b5ea | 5 | 0x1070 |
| 0x015e24 | 6 | 0x15dd8, 0x15dfc |
| 0x01f9b2 | 7 | 0x1f6e0, 0x1f810 |
| 0x022d62 | 16 | 0x22d54 |
| 0x022e2c | 79 | 0x22d48, 0x22fc8 |
| 0x037d02 | 18 | 0x37b26, 0x37b80 |
| 0x03ad90 | 18 | 0x3abfa, 0x3ac70 |

Límite de esta lista: el mapa solo llega al código alcanzable desde lo trazado por saltos directos; el código al
que solo se entra por tablas que ninguna traza recorrió (fases que no se han jugado) no aparece en él. Pendiente de
cubrir con capturas nuevas (registrado, no rellenado):

- Fases STAGE 3 y STAGE 4 jugadas (solo salen en las demos del attract) y las fases 5 en adelante (palabra 0x101320
  = 5: la otra rama de IRQ2, 0x1f50 con 0x101aa9 != 0), el final del juego.
- Partida a dos jugadores y entrada de 2P a mitad de partida.
- Entrada de nombre en BEST PILOTS (hace falta superar 40 000 puntos) y su escritura en la RAM de respaldo.
- Tarjeta de memoria: el MVS de MAME arranca sin tarjeta.
- Menú de test de la BIOS y pantalla de ajustes de soft DIP (botón TEST / SW:1).


## 9. Reproducir el análisis

- Cabecera, vectores, soft DIP, bancos, BIOS: `python3 tools/pulstar_rom.py` (lee `pulstar.zip` y `neogeo.zip`,
  imprime todas las tablas de este documento).
- Capturas: `build/cap/<captura>/run.sh` (tools/cap_chain.sh). Partidas: `tools/pul_search.sh DIR FIN` con
  `PUL_AFTER_CLEAR=600,3000` (STAGE 1) o `PUL_STAGE_DOWN=1 PUL_UNTIL=101a9a PUL_AFTER_CLEAR=600,1200` (STAGE 2), y la
  comprobación por reproducción con `tools/mame/cov_sum.lua` (`KOF_INPUTS`, `KOF_SUM_FRAMES`).
- Exploración (escenarios de `tools/mame/cov_scen_pulstar.lua` con `tools/cov_run.sh`, `KOF_GAME=pulstar
  KOF_SCEN_FILE=cov_scen_pulstar.lua KOF_DSW=bf`): `idle`, `opening` (con `PUL_STAGE_DOWN`), `watch` (palabra de fase
  y banderas de IRQ2), `start_only`, `probe`/`play1` (pruebas iniciales).
- Trazas: `build/cov/tr_*/run.sh`; cobertura: `tools/pul_cov.py`.

### Prueba de máxima carga (para la ROM N64)

`tools/pul_maxload.sh INPUTS END OUT` repite desde el encendido las entradas de una partida capturada (MAME 0.264, las
mismas condiciones que la búsqueda). Escribe tres ficheros:

- `obj.txt`: los objetos en uso en cada cuadro. Son las ranuras de 64 bytes cuya palabra (0) no es cero, en los pools
  del jugador (0x104554-0x105b13) y del enemigo (0x105b14-0x107513), configurados en 0xbfac-0xc16a.
- `windows.txt`: los cuadros que hay que medir. Son los 10 tramos de 300 cuadros con más objetos y el más cargado de cada
  fase.
- `pads_inputs.txt`: el guion de mando. Son las propias entradas, con cuadros contados desde el encendido.
  `tools/replay_pads.py` lo convierte para la build N64, con DSW 0xbf.

Con la partida LEVEL 4 (`build/cov/game/s6_145998.inputs.txt`, END 145998) los tramos más cargados son:

- 82690-82989 (fase 4): media 137,8 objetos, máximo 167.
- 125896-126195, 132196-132495, 138700-138999 y otros (fase 6): medias de 130 a 142, máximos de 142 a 160.
- 105379-105678 (fase 5): media 123,7.

Los cuadros anteriores al 3900 no cuentan: son el arranque, con la RAM aún sin inicializar.
