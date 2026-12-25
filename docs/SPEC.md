# Especificación del usuario — Pulstar64 (ArkRetro)

Este port aplica a **Pulstar** (MAME 0.264, juego `pulstar`, BIOS de
`neogeo.zip`) la especificación que el usuario entregó el 6-12-2026 para el
port de KOF98 (abajo, sin cambios). Valen igual los objetivos no negociables
(fidelidad, 60 fps, N64 real, Expansion Pak, todo sacado de la ROM y comprobado
bit a bit contra MAME 0.264), la ingeniería inversa, la recompilación 68K, el
motor gráfico, memoria, audio, temporización, validación diferencial,
depuración, persistencia, compilador y criterios de finalización.

Lo que es propio de un juego de lucha se lee para Pulstar así:
§1 el juego es Pulstar (Aicom, 1995); §9 (personajes y combate) pasa a ser
la lógica del juego de naves de la ROM (fases, enemigos, armas, colisiones,
puntuación), sin nada recreado a mano; §11 (controles): el mapa de KOF98 no
vale, el de Pulstar se decide tras leer sus entradas en el código y se
documenta como decisión del port; §15 fase 3: primera fase jugable en vez de
primer combate. Estado y plan: `docs/PLAN.md` y
`docs/PORTING_NEW_GAME.md`.

---

## Especificación original (KOF98)

Documento de requisitos entregado por el usuario el 6-12-2026. Es la referencia
de alcance del port; las reglas de `CLAUDE.md` (nada inventado, todo
comprobado bit a bit contra MAME 0.264) se aplican a todo lo que pide.
El estado de cada punto está en `docs/PROGRESS.md` y lo siguiente en
`docs/NEXT_STEPS.md`.

## 1. Misión principal

Port nativo, completo y funcional de The King of Fighters '98: The Slugfest,
de Neo Geo AES/MVS a Nintendo 64. Resultado: ROM `.z64` que funcione en
emuladores y en hardware original mediante flashcart. No un clon, ni una demo
técnica, ni un emulador genérico de Neo Geo. Preservar al máximo el código
lógico, los recursos y el comportamiento original.

## 2. Objetivos no negociables

Fidelidad al original; 60 FPS estables; velocidad y cadencia originales del
combate; compatibilidad con N64 real; todos los personajes, animaciones,
escenarios, movimientos especiales, efectos gráficos y modos originales; IA,
colisiones y hitboxes originales; música, voces y efectos originales; menús,
introducción y finales; multijugador local para dos; Expansion Pak cuando sea
necesario. No sacrificar lógica jugable para resolver gráficos o rendimiento.

## 3. Hardware

| Componente | Neo Geo | Nintendo 64 |
|---|---|---|
| CPU principal | Motorola 68000, 12 MHz | MIPS R4300i, 93,75 MHz |
| CPU de sonido | Z80 | CPU principal y RSP |
| Gráficos | Hardware de sprites | RSP y RDP |
| Resolución | 320 × 224 | 320 × 240 |
| RAM principal | 64 KB | 4 MB u 8 MB |
| Audio | YM2610 | Audio digital por AI |
| Texturas | Tiles y sprites | Texturas RDP, TMEM de 4 KB |

Una CPU más rápida no garantiza que todas las rutinas quepan sin optimizar.
La dificultad principal es reproducir sprites, prioridades, paletas,
animaciones y audio de Neo Geo con el hardware de N64.

## 4. Herramientas y referencias

libdragon (rdpq, rspq, DragonFS), toolchain MIPS, Ghidra, Capstone, MAME como
referencia de comportamiento, ares, CEN64, Mupen64Plus. Repositorios:
DragonMinded/libdragon, mamedev/mame, n64decomp, ares-emulator/ares,
capstone-engine/capstone. Verificar licencias y versiones antes de incorporar
código externo.

## 5. Ingeniería inversa de la ROM

Componentes P-ROM, C-ROM, S-ROM, M-ROM y V-ROM. Detectar direcciones, tablas
de punteros, inicialización, bancos, interrupciones, protección, formatos de
sprites, tablas de animación, paletas, scripts, máquinas de estados, tablas de
personajes, datos de ataques, hitboxes, IA y comunicación con el sonido.
Identificar la revisión por hashes. No inventar offsets. Documentar cada
hallazgo con dirección, evidencia, función y grado de certeza. Mapa completo de
memoria y símbolos.

## 6. Recompilación 68000 → MIPS

Recompilación estática o traducción semántica que preserve D0-D7, A0-A7,
banderas XNZVC, operaciones de 8/16/32 bits, extensión de signo, modos de
direccionamiento, saltos condicionales e indirectos, tablas de funciones,
interrupciones, pila, memoria mapeada y bancos. Traducir a C optimizado o MIPS
nativo; lo que no se pueda recompilar, con una solución de compatibilidad
localizada y documentada. Sin sustituciones aproximadas. Pruebas diferenciales
de cada rutina contra la ejecución original.

## 7. Motor gráfico

Reproducir con el RDP la salida visual de Neo Geo: sprites encadenados, tiles
16×16, capa FIX 8×8, zoom, volteos, transparencias, prioridades y orden de
dibujo, coordenadas negativas, recortes, scroll, parallax, sombras, efectos,
paletas dinámicas, animaciones de escenario. CI4/CI8, TLUT, cachés de tiles y
paletas, carga bajo demanda, DMA asíncrono, doble búfer, texture rectangles,
point sampling, lotes. Respetar los 4 KB de TMEM. No cambiar el orden de dibujo
si altera la composición.

## 8. Memoria y cartucho

Dos perfiles: 8 MB con Expansion Pak (prioritario, primero funcional y fiel) y
4 MB (estudiar viabilidad después; no garantizarlo sin demostrarlo).
Presupuestos de código, estado, framebuffers, cachés, escenarios, paletas,
audio, colas RSP/RDP, DMA y temporales. Cartucho para lo que no necesite estar
en RDRAM; compresión por bloques y descompresión bajo demanda; evitar
descompresiones caras en momentos críticos. Medir el tamaño de la ROM y la
compatibilidad con flashcarts.

## 9. Personajes y combate

Plantilla completa, versiones alternativas, ocultos, Rugal y Omega Rugal,
equipos, orden de combate, modos Advanced y Extra, combos, cancelaciones,
agarres, bloqueo, esquivas, rodadas, saltos cortos y largos, especiales,
Super Special y Desperation Moves, barras de energía y poder, hitstop,
hitstun, blockstun, invulnerabilidad, prioridades, colisiones, temporizadores,
transiciones. Nada recreado a mano si sale de la ROM; sin arreglos por
personaje cuando el fallo es de una rutina compartida.

## 10. Audio

Analizar Z80 e YM2610 (comandos, bancos, ADPCM-A/B, FM, SSG, voces, efectos,
prioridades, bucles, temporización). Evaluar A) reproducir el subsistema con
una implementación optimizada, o B) convertir música y muestras a formatos de
N64 manteniendo el sistema de comandos. Elegir por fidelidad, CPU, tamaño y
memoria. El audio no puede provocar caídas de rendimiento; sincronización con
golpes, voces y animaciones; mezcla con libdragon y RSP.

## 11. Controles

Configuración inicial:

| N64 | Acción | Botón Neo Geo |
|---|---|---|
| Cruceta | movimiento | palanca |
| B | puñetazo débil | A |
| A | patada débil | B |
| C izquierdo | puñetazo fuerte | C |
| C abajo | patada fuerte | D |
| START | pausa y confirmación | START |

Reasignación de botones; mando N64, dos jugadores, cruceta digital, stick
analógico opcional, combinaciones simultáneas, mandos arcade compatibles.
Preservar las ventanas de entrada originales; sin latencia añadida.

## 12. Temporización y rendimiento

Salida a 60 FPS NTSC. El juego original va a ~59,18 Hz: no son equivalentes.
Separar simulación, render, audio y lectura de controles; mantener la
velocidad original con una sincronización verificable. Presupuesto de
16,67 ms. Medir lógica, comandos, RSP, RDP, DMA, descompresión, audio y
esperas. Sin frameskip por defecto ni animaciones recortadas.

## 13. Validación diferencial

Comparar Neo Geo y N64 por tick: entradas, posiciones, estados, animación,
energía, poder, temporizadores, hitboxes, sonido, proyectiles, colisiones y
generador aleatorio. Entradas deterministas; primer tick de divergencia; no
solo capturas. Pruebas para todos los personajes, ataques, escenarios y modos.

## 14. Depuración

Modo DEBUG: FPS, tiempos de CPU/RSP/RDP, RAM, DMA, sprites, tiles, fallos de
caché, cambios de paleta, estado de personajes, hitboxes, animaciones, sonido,
registro de errores. Detectar desbordamientos, corrupción, punteros inválidos,
bloqueos, accesos fuera de rango, recursos que faltan, errores de sincronía y
comandos gráficos inválidos, con registros reproducibles.

## 15. Fases

0 Investigación · 1 Motor gráfico · 2 Lógica original hasta el título ·
3 Primer combate (Kyo contra Iori, un escenario, un asalto) · 4 Motor
generalizado · 5 Juego completo · 6 Optimización · 7 Hardware real
(flashcart, Expansion Pak, 4 MB, sesiones largas).

## 16. Errores sistémicos

Primera divergencia → rutina responsable → registros y memoria → causa raíz →
corrección general → regresión → todos los afectados. Prohibido ocultar
sprites, desactivar colisiones, saltar eventos, quitar animaciones, inventar
offsets, stubs silenciosos, hacks sin justificar, dar por terminado sin
pruebas o reescribirlo todo por un fallo local.

## 17. Persistencia

Mantener al día en `docs/`: ARCHITECTURE.md, MEMORY_MAP.md, SYMBOLS.md,
ROM_FORMAT.md, PROGRESS.md, BUGS.md, TEST_RESULTS.md, PERFORMANCE.md,
HARDWARE_VALIDATION.md y NEXT_STEPS.md. Consultar la documentación antes de
tocar código; cambios pequeños, verificables y reversibles; un commit por
avance; siempre compilable.

## 18. Compilador automático

Construcción reproducible en Windows y Linux: build.bat, build.sh, Makefile,
dependencias, hashes de la ROM, extracción, conversión de gráficos y audio,
compilación, `.z64` y registro de errores. Si Windows necesita WSL o Docker,
decirlo. El repositorio no distribuye recursos comerciales: el usuario aporta
su copia del juego y la ROM se genera en local.

## 19. Criterios de finalización

Compila desde cero; arranca en N64 real; todos los personajes, escenarios,
movimientos y modos; audio sincronizado; colisiones como el original; sin
bloqueos conocidos; rendimiento medido; fidelidad validada; documentación
completa.

## 20. Orden de ejecución

Inspeccionar, identificar la revisión, analizar antes de sustituir, decidir
la recompilación, diseñar, crear repositorio y herramientas, implementar por
fases, compilar y probar siempre que se pueda. Si una prueba no puede
ejecutarse, decir por qué y no inventar resultados.
