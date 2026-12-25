# Reglas del port (obligatorias para toda sesión y agente)

- No inventar recursos ni lógica. Todo sale de la ROM del usuario (MAME 0.264,
  juego `turfmast`, BIOS de `neogeo.zip`): código 68K traducido rutina a rutina y
  datos (sprites, paletas, tablas, sonido) extraídos de la ROM o de capturas de
  MAME 0.264 de esa ROM.
- Nada de cálculos aproximados: ni constantes elegidas porque "coinciden casi
  siempre", ni desfases, tiempos o cadencias ajustados a ojo. Si un valor no
  está en la ROM o en una captura, se desensambla la rutina que lo produce y se
  traduce. Si falta la captura, se hace; si no se puede, se registra como
  pendiente (no se rellena).
- Cada cambio se prueba bit a bit contra MAME (`make check`;
  para Turf Masters, `tools/check_native.sh` contra las capturas `build/cap/`).
- Como máximo tres agentes a la vez, con tareas que no se pisen (cada uno en su
  worktree y su pantalla Xvfb). ROM y datos derivados nunca en git.
- Las decisiones propias del port (mando de N64, créditos, planificación de
  cargas) se documentan como tales en `docs/`, separadas de lo traducido.
- Alcance: `docs/SPEC.md` (especificación del usuario). Plan y fases: `docs/PLAN.md`.
- El árbol procede del port de Pulstar (ArkRetro/pulstar64, 6b4c8a3), que a su
  vez viene del de KOF98. Lo propio de este juego está en `docs/TURFMAST_ROM.md`;
  los demás documentos de `docs/` son los de Pulstar mientras no digan otra cosa.
  No se reutiliza nada de Pulstar ni de KOF98 que dependa del juego
  (direcciones, tablas, audio, ganchos, disposición del código) sin comprobarlo
  en la ROM de Turf Masters.
- Método (el de Metal Slug X64 y Pulstar): lógica nativa sin ciclos, un paso por
  VBlank, sonido grabado por órdenes. No se busca la exactitud de ciclos.
- Arranque obligatorio, igual que en todos los ports (petición del usuario):
  letras NEOGEO girando en 3D con «Port by ArkRetro» debajo
  (`src/neogeo_logo.c`, `src/logo_credit.c`), luego el menú de DIP switches,
  navegable y seleccionable con el mando (`src/kof_options.c`), y después el
  juego. Nada de emulación en el cartucho que se entrega: ni intérprete del
  68000, ni Z80, ni YM2610.
- Al cerrar cada avance, actualiza en `docs/` los documentos de estado que toque:
  ARCHITECTURE, MEMORY_MAP, SYMBOLS, ROM_FORMAT, PROGRESS, BUGS, TEST_RESULTS,
  PERFORMANCE, HARDWARE_VALIDATION y NEXT_STEPS (`.md`). Mando: `docs/CONTROLES.md`.

Al traducir código de MAME, conserva su licencia y autores en la cabecera
del fichero y añádelo a `THIRD_PARTY.md`.
