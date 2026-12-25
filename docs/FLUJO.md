# Flujo de trabajo (desde 2026-12-19)

Objetivo: ROM 1:1 a 60 fps primero en ares; después consola (SC64).

## Ciclo por carril
1. Medir en el banco común (fase 1, cuadros 6000-9000, fuente canónica + layout I-cache).
2. Un cambio cada vez, sobre el mayor coste del perfil.
3. Regresión mínima: solo las capturas que toca el cambio (play_s1 y boot_vid siempre; FM_CHECK si toca audio/Z80).
4. Repetir el mismo banco; integrar si mejora, revertir si no.
5. La fase 4 (82690-82989, vía estados guardados de ares) solo para línea base y validación de hitos.
6. Commit local; el integrador fusiona en main y publica una ROM de vista previa por hito.

## Reparto
- A (vídeo): lspc_build_path, nhw_frame_state, rdp_lspc_run, frame_cb.
- B (CPU): nh_vrun (copias a VRAM), win_run/slice_rest, tamaño del nativo frente a la I-cache, Z80/YM.
- C (cobertura): jefe 0x0607 de la fase 6, fases 7-8, final y créditos.

## Prohibido repetir
- Pruebas cuya fuente no cambió (reutilizar resultados de docs/PERFORMANCE.md).
- Partidas desde el encendido salvo la prueba final (usar estados guardados de desarrollo).
- Sonido: máximo 1 h por prueba.

## Entregas
- ROM de vista previa por hito, con el commit en el nombre.
- ROM final solo cuando todas las capturas = MAME, sonido exacto, 60 fps en todo el juego.
