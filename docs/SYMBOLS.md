# Símbolos del programa 68000

Direcciones encontradas al traducir y validadas con trazas de MAME 0.264.
Certeza: «traza» = comprobado en capturas; «código» = leído de la rutina.

## Rutinas

| Dirección | Función | Evidencia | Certeza |
|---|---|---|---|
| 0x005be8 | intérprete de guiones de animación (entradas de 6 bytes) | trazas de SCB1 | traza |
| 0x005c74 | fotograma k de un juego de sprites | ídem | traza |
| 0x005da2 | juego de sprites de un objeto (palabra +112) | ídem | traza |
| 0x005f24 | dibujo de objetos (pone el banco 1 de p2) | ídem | traza |
| 0x006118 | lista de piezas de un fotograma | ídem | traza |
| 0x0063d4-0x0067ae | 11 formatos de pieza | ídem | código |
| 0x007b20, 0x007bba | formato de mapa de fondo | ídem | traza |
| 0x008906 | tiras animadas de escenario | ídem | código |
| 0x000824 | copia 0x829 palabras de 0x000924 a 0x100000 y salta allí (`JSR $100000`) | trazas, código | traza |
| 0x0008bc | copia palabras de 0x0008d0 a 0x10fc00 hasta el RTS | ídem | traza |
| 0x0f6204 | lo mismo que 0x000824 desde 0x0f6304 | código | código |
| 0x0f6282 | decodifica palabras de 0x0f6330 (`ROL.W #2`) a 0x10fc00 hasta la primera cero (protección) | ídem | traza |
| 0x100454 (copia de 0x924) | `move.l #$10045a,(a4)`: guarda la continuación 0x10045a, a la que se salta en un fotograma posterior (6072 desde el encendido) | `tr_live7400`, `chain_live7300` | traza |
| 0x00a142 | bucle de espera de vblank (`tst.b (10117,a5)` / `beq.s`) | trazas de IRQ | traza |
| 0x0119ce, 0x027338, 0x02d914, 0x02d930 | pantallas fijas (selección, orden, VS, resultado) | trazas de SCB1 | traza |
| 0x016a0a | escribe el juego del luchador actual (+112) | volcados de RAM | traza |
| 0x0910d4, 0x0910ea | id de escenario e inicio de escenario (+4·id) | ídem | traza |
| 0x091f52 | avance de los guiones de tiras de escenario | ídem | código |

## RAM de trabajo (a5 = 0x108000)

| Dirección | Contenido | Se fija (captura) |
|---|---|---|
| 0x10a84e-50 | equipo 1P (juegos de sprites de los tres) | fotograma 5341 |
| 0x10a85f-61 | equipo 2P | 5341 |
| 0x10a84d / 0x10a85e | luchador actual de cada equipo | — |
| 0x10a854-56 | orden 1P | 6947 |
| 0x10a865-67 | orden 2P | 5701 |
| 0x10a7ea | escenario (nibble bajo) | 5341 |
| 0x10a7f1 | variante del escenario | 7088 |

## Tablas en ROM

| Dirección | Contenido |
|---|---|
| 0x240000 + 4·S (banco 1) | tabla de piezas del juego S |
| 0x200002 + 4·S (banco 2) | tabla de guiones del juego S |
| 0x0b9536 + 4·S | animación → número de guion |
| 0xb4d24 | nueve pantallas fijas |

## Variables de partida y de luchador (validación por tick, SPEC §5 y §13)

Cómo se sacan. Primero se buscan los candidatos por su comportamiento en los
volcados por IRQ de `chain_pv_cmb` y `chain_kyo_iori`. Después se confirman
con los PC que escriben cada byte: `tools/mame/watch_ram_pcs.lua`, sobre la
misma partida que `chain_kyo_iori` (`build/cap/pcs_kyo_iori/run.sh`, que deja
`ram_pcs.tsv`). Por último se lee el código de esos PC (`build/map/kof98.lst`,
`tools/m68k.py`).

Certeza:
- **alta**: el comportamiento y el código dicen lo mismo;
- **media**: el código no deja dudas del mecanismo, pero el nombre del campo es
  una interpretación;
- **baja**: solo hay comportamiento.

`tools/tick_diff.py` compara estas variables en cada IRQ.

### Partida

| Dirección | Contenido | Evidencia (PC) | Certeza |
|---|---|---|---|
| 0x10a83a | reloj de la ronda, BCD (también el TIME de la selección). Empieza en 0x60 (0x09109e) | resta BCD `sbcd` en 0x030698 y escritura en 0x03069c, por la rutina 0x030656 (llamada desde 0x030628) | alta |
| 0x10a83b | subcontador del reloj: −1 por IRQ; a cero, baja el reloj | 0x030670 (`subq.b`), 0x0306a0 (recarga) | alta |
| 0x10a83c | recarga del subcontador: 0x32 = 50 IRQ por unidad | leído en 0x0306a0 | alta |
| 0x10a83d | banderas del reloj: bit 7 = tiempo agotado o parado, bit 2 = cuenta de 1 IRQ | 0x030656, 0x0306c2 | media |
| 0x10008c (long) | contador de IRQ: +1 en cada interrupción | 0x00a428 (`addq.l #1`) | alta |
| 0x100090 (word) | contador de llamadas al aleatorio | 0x0033b8 | alta |

**Generador aleatorio: rutina 0x0033a8.** Tiene 37 llamadores en el listado y
se ejecutó 249 veces en la partida de Kyo contra Iori. Hace esto:

```
d0 = (d0 + word(0x3c0006)) >> 3
d0 += word(0x100090) + word(0x10008e)
word(0x100090) += 1
d0 = byte(0xc04200 + (d0 & 0xff))      ; tabla aleatoria de la BIOS
```

- `word(0x3c0006)` es el registro del LSPC: línea de barrido y contador de
  autoanimación.
- `word(0x10008e)` es la palabra baja del contador de IRQ.

La semilla es, por tanto, el estado de 0x10008e y 0x100090 más el instante,
en la línea de vídeo, en que se llama: no hay una semilla guardada aparte.
Dos pasadas de MAME con distinta hora de encendido difieren en 0x10008e desde
el arranque: el calendario cambia la duración del arranque. Por eso las
capturas nuevas fijan la fecha con `tools/mame/fixtime.c`.

Otros usos de 0x10008e:
- 0x095194 y 0x0361e2 leen su bit 0 (paridad de cuadro, parpadeos);
- no son aleatorios.

### Luchadores

Hay dos estructuras de 0x200 bytes, P1 en 0x108100 y P2 en 0x108300. Usan el
formato de los objetos del juego: la rutina 0x0033d0 crea la lista de
objetos y 0x003434 da de alta un objeto. Los desplazamientos de la tabla
valen para las dos.

| Despl. | Contenido | Evidencia (PC) | Certeza |
|---|---|---|---|
| +0x00 (long) | estado actual: dirección de la rutina que se ejecuta en cada cuadro (máquina de estados) | `move.l #$14258,(a4)` en 0x014252; `move.l #$13ac8,(a4)` en 0x013ac2; 0x0145b0, 0x0145be, 0x003b98… | alta |
| +0x18 (long) | X en el mundo, 16.16 (palabra +0x18 entera: P1 0x130 y P2 0x1d0 al empezar) | `add.l d0,(24,a4)` con la velocidad +0x50 en 0x014262; empuje entre los dos en 0x003f74 y 0x003f78 | alta |
| +0x50 (long) | velocidad X | leída en 0x01425e | alta |
| +0x20 (long) | altura Y sobre el suelo, 16.16 | `add.l d0,(32,a4)` en 0x0037f2 | alta |
| +0x58 (long) | velocidad Y; se le resta la gravedad +0x5c | 0x0037ea | alta |
| +0x24, +0x26 | X e Y en pantalla | comportamiento: siguen a +0x18 y +0x20 menos la cámara | baja |
| +0x70 (word) | personaje (0 = Kyo, 0x1b = Iori; P2 de `chain_pv_cmb` 0x0e = 0x10a85f[2]) | volcados; 0x005ba6 lo compara con +0x76 | media |
| +0x72 (word) | acción o animación pedida | `move.w #$1,(114,a4)` en 0x014246; 0x013aa8 | alta |
| +0x76, +0x78 | personaje y acción en curso; −1 en +0x78 obliga a reiniciar la animación | 0x005bc4, 0x005bc8 (rutina 0x005ba6, 114 llamadores) | alta |
| +0x74 (word) | temporizador del cuadro de animación | 0x005bcc (puesta a cero), 0x005c0a | media |
| +0x138 (word) | vida: 0x67 al empezar; negativa = K.O. | `sub.w d0,(312,a4)` en 0x018320 (daño); tope 0x67 en 0x018244-0x01824e | alta |
| +0x13a (word) | daño acumulado: se suma con el daño y baja 1 cada dos cuadros | 0x01831c, 0x018230 | media |
| +0x150 (word) | vida que muestra el marcador | 0x0342c6 (lee +0x138 y +0x13a) | media |
| +0xe8 (word) | barra de poder (Advanced); llena, vuelve a 0 | `add.w d0,(232,a4)` en 0x0155de y 0x01564c; puesta a cero en 0x0155ea y 0x015658 | alta |
| +0x1e3 (byte) | reservas de poder | `addq.b #1,(483,a4)` en 0x0155ee y 0x01565c | alta |
| +0x14e (word) | barra de poder del marcador | 0x03363e | media |
| +0x1d4 (byte) | contador tras recibir un golpe: 0x0a, −1 por cuadro. Puede ser la parada del golpe o el aturdimiento; el nombre no está confirmado | 0x01bc5e (`move.b #$a`, después de 0x01902c), 0x016fd2 (`subq.b`) | baja |

### Cajas de colisión

Los luchadores y los objetos usan el mismo formato de cajas.

**Cajas de golpe y de cuerpo.**
- Son cuatro cajas de 5 bytes en +0x90…+0xa3 (alta).
- El guion de animación las carga en 0x005d7a (el comando de cajas):
  - los bits 1-0 de la palabra del guion eligen la caja;
  - los bits 7-2, desplazados, dan el tipo (0x005d94);
  - después se copian 4 bytes (0x005d96-0x005d9c).
- Formato de cada caja: tipo, desplazamiento X con signo, desplazamiento Y con
  signo, media anchura, media altura.
- La caja i está activa con el bit i de +0x7c (alta). Ese byte sale del
  byte 4 de cada paso del guion (0x005c4a) y se borra al dar el golpe
  (0x003b1c).
- Ataque o cuerpo:
  - en `chain_kyo_iori`, la caja 0 tiene los tipos 0x0a, 0x0c y 0x0d y casi
    siempre está apagada: es la de ataque;
  - las cajas 1 a 3 tienen los tipos 1, 2, 3, 5 y 6 y casi siempre están
    encendidas: son las del cuerpo;
  - el reparto sale de los datos; la rutina que distingue los tipos es la
    tabla 0x003c54, indexada por el tipo de la caja atacante (media).

**Caja de empuje.**
- Está en +0xa4, en el mismo formato, y siempre está activa.
- La rutina 0x003f0c la usa entre P1 y P2, con la prueba 0x004366, y separa
  a los dos en 0x003f74-0x003f84 (alta).

**Listas de cada cuadro** (alta). Las dos se vacían en 0x003c4a, así que en
la entrada de la IRQ están vacías.

| Lista | Direcciones | Alta del objeto | Rutina |
|---|---|---|---|
| atacantes | palabras en 0x10bf20, cuenta (bytes) en 0x10c020 | 0x0039f0 | — |
| defensores | 0x10bfa0, cuenta en 0x10c022 | 0x003a08 | — |
| colisión | — | — | 0x003a1a: cada atacante (a1) contra cada defensor (a4) de otro bando (+0x170) |

**Prueba de solape 0x004366** (alta):
- X: |x1 − x2| < w1 + w2, con x = +0x18 + dx, y dx negado si el bit 0 de
  +0x31 indica que el luchador mira a la izquierda;
- Y: |y1 − y2| < h1 + h2, con y = +0x1c − +0x20 + dy;
- deja las distancias en 0x10dbac-0x10dbb6.

**Qué pasa al tocar** (0x003b82-0x003be2, alta):
- el atacante guarda en +0xaa y +0xab los tipos de las dos cajas, y el
  defensor en +0xac y +0xad;
- cada uno apunta al otro en +0xb2;
- cada uno cambia su estado +0x00 por el guardado en +0xae y marca el bit 7
  de +0xe6.

**Del golpe al daño:**
- la rutina del golpe recibido es 0x01aca2;
- desde ella se llama a 0x0182ba;
- 0x0182ba resta el daño en 0x018320 y lo suma a +0x13a.

**Cajas en pantalla** (`src/kof_debug.c`):
- se ponen restando a la posición en el mundo la cámara de P1, que es
  +0x18 − +0x24 en X y +0x1c − +0x20 − +0x26 en Y;
- en `chain_kyo_iori`, la X de la cámara de P1 y la de P2 coinciden en el
  93,6 % de los tick y la Y en el 100 %;
- media: falta compararlas con la imagen renderizada.

### Proyectiles

- Son objetos de la lista de 0x0033d0 (0x200 bytes, de 0x100300 a 0x107fff).
- Los crea el comando del guion 0x005d1c (alta):
  - la rutina sale de la tabla 0x036382, según el byte del guion;
  - llama a 0x003434;
  - el creador queda en +0x84 (0x005d52), y la X y la Y del guion en +0x18 y
    +0x1c.
- El Yami Barai de Iori, en `chain_kyo_iori_sp` (`inputs_kyo_iori.py
  --specials`):
  - es el objeto con +0x84 = 0x108300, rutinas 0x07161e y 0x071672 y acción
    0x9b;
  - lleva las cajas 0 (tipo 0x1e) y 1 (tipo 0x3a);
  - avanza su X con la velocidad +0x50 en 0x071658 (alta).
- `tick_diff` compara toda la zona de objetos y cuenta los tick con
  proyectil: cualquier objeto creado por un luchador que tenga cajas.

### Parada y aturdimiento por golpe

| Campo | Contenido | Evidencia (PC) | Certeza |
|---|---|---|---|
| +0x124 (byte) | parada por golpe (hitstop): −1 por cuadro; 0xff fuera de ella | se fija en 0x01b35a (atacante, valor de 0x10ebc2) y en 0x01b4cc (defensor, valor de 0x10ebc3); baja en 0x01b3aa (atacante) y en 0x01db2c y 0x01db46 (defensor), que al terminar devuelven el estado guardado en +0x36 (0x01db38, 0x01db4e). En `chain_kyo_iori`, cada golpe pone 0x0a al atacante y 0x0b al defensor | alta |
| +0x125 (byte) | aturdimiento del defensor después de la parada (hitstun o blockstun). No está separado qué rama es golpe y cuál bloqueo | se fija en 0x01b4d2 con el valor de 0x10ebc4 (0x0b en los golpes de la captura); el atacante lo pone a 0 en 0x01b360 | media |
| 0x10ebc2-0x10ebc4 | valores de parada (atacante, defensor) y de aturdimiento del golpe en curso | leídos en 0x01b35a, 0x01b4cc y 0x01b4d2 | media |
| +0x13e (word) | barra de mareo: se resta con cada golpe y vuelve a 0x67 | 0x018368 (resta), 0x018f5c | media |
| +0x140 (word) | mareo acumulado | 0x018364 (suma), 0x018260 | media |
| +0x176 (word) | espera hasta que la barra de mareo vuelve a llenarse: 0x77 en cada golpe | 0x01835e (copia de +0x122 del atacante), 0x018f54 (−1 por cuadro) | media |
| +0x1d4 (byte) | contador de 0x0a tras un golpe (0x01bc5e), −1 por cuadro (0x016fd2); función sin confirmar | — | baja |

### IA

- **Entrada**: rutina 0x039090 (alta).
- **Llamada**: la tarea de cada luchador en cada cuadro. Para P2 es 0x03332e
  (con a4 = 0x108300) y para P1 la rutina gemela que llega a 0x0332f0.
- **Condición**: el bit 7 de +0x170 (control por la máquina). En
  `chain_pv_cmb` P2 tiene +0x170 = 0x81; en `chain_kyo_iori`, con P2 humano,
  vale 0x01. El bit 0 es el bando.
- **Mando**:
  - con la IA, a6 apunta a un mando virtual: 0x10da88 (P1) o 0x10daa0 (P2);
  - sin ella, a los bloques del mando real: 0x10da46 y 0x10da5e;
  - cuando 0x10a849 vale 6 se llama a 0x01b0ce en lugar de 0x039090.
- **Qué hace**:
  - usa el aleatorio 0x0033a8 (por ejemplo, en 0x03913e y 0x039152);
  - salta a sus acciones por la tabla de 0x0392a6 (0x03a97e…0x03baba);
  - las acciones escriben los botones (0x10, 0x20, 0x40, 0x80) en el bloque
    de entradas del luchador, el puntero +0x1a6 (0x03b370, 0x03b384,
    0x03b3fc…);
  - en `pcs_cmb`, esas tres escrituras solo aparecen en el bloque de P2
    (0x10e97c), que es el de la máquina.
- **Mando real**: 0x00a4f4 copia el mando de P1 a 0x10da40 y 0x00a554 el de
  P2 a 0x10da41 (alta).
- **Pendiente**: el contenido de cada acción de la IA, que no hace falta
  para la validación por tick.
