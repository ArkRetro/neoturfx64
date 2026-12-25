# Validación en hardware real

| Cartucho | Qué mide | Entregado | Resultado |
|---|---|---|---|
| `kof98-video-bench-2.z64` | vídeo por etapas (CPU, RSP, RDP) y fotogramas iguales a MAME | 6-12-2026 | pendiente de foto del usuario (MiSTer) |
| `kof98-cpu-bench-1.z64` | 68000 recompilado: ms por fotograma e IRQ iguales a MAME | 6-12-2026 | pendiente de foto del usuario (MiSTer) |

Cómo cargarlos y qué fotografiar: `docs/MISTER_BENCH.md`.

`kof98.z64` y `kof98-native.z64` traen además su propia medida: el panel DEBUG
(L + R) enseña los ms por fotograma cada 30 fotogramas, y el modo bench (L + R
al encender, soltar, no tocar nada) deja tras 3600 fotogramas de demo una
pantalla fija con medianas y máximos. Uso: `docs/CONTROLES.md`, «Modo bench».

Pendiente (SPEC §15, fase 7): flashcart en N64 real, Expansion Pak, perfil de
4 MB, sesiones largas, audio y vídeo en consola.
