#!/bin/sh
# Pasada de lane C para un candidato: tools/pul_bench.sh desde el encendido hasta PUL_END (por defecto 193006), con las
# ventanas por defecto de pul_bench (fase1_banco, w1-w9), sin perfil, estados cada 6000 (PUL_KEEP_STATES=1).
# Uso: sh tools/pul_cand.sh REV   (el árbol se copia con PUL_REF=/home/user/pul-b: su build/native da layout y ovl_place;
#      compruébalo con md5sum contra lo que entregue B antes de lanzar)
# Comprobación de cache_slots (KOF LIVE del arranque del build del banco) frente a c4d6496: falla, y para la pasada, con
# más de 32 slots menos. Al terminar quedan solo los estados de antes de w3, w5 y w7 (states_kept.txt). c4d6496: 432 (build de medida de B, build/meas/v5/r2_lay, static=5074464; cuadra con 94b0768,
# 455 a static=5049888, a 1052 B por slot). PUL_REF_SLOTS lo cambia. PUL_BASE_MAP: mapa de la base; falla si `end` (el comienzo
# del heap) no cae en la misma posición módulo 8 KB (PUL_HEAP_MOVE=1 para aceptarlo y declararlo).
ROOT=$(cd "$(dirname "$0")/.." && pwd); REV=${1:?REV}; cd "$ROOT"; SHA=$(git rev-parse --short=7 "$REV^{commit}"); O=$ROOT/build/bench/out-$SHA; mkdir -p "$O"
REF_SLOTS=${PUL_REF_SLOTS:-432}; MIN_SLOTS=${PUL_MIN_SLOTS:-$((REF_SLOTS - 32))}   # PUL_MIN_SLOTS: el mínimo, si la candidata lo cambia
rm -f "$O/bench.pid"
PUL_KEEP_STATES=1 PUL_STATE_EVERY=6000 PUL_END=${PUL_END:-193006} setsid sh -c 'echo $$ > "$1/bench.pid"; exec sh tools/pul_bench.sh "$2" "$1"' sh "$O" "$SHA" > "$O/run.out" 2>&1 &
while [ ! -s "$O/bench.pid" ]; do sleep 1; done
P=$(cat "$O/bench.pid")   # líder de su grupo (setsid, que puede bifurcarse: $! no vale): kill -- -$P para la pasada entera, ares incluido
while kill -0 $P 2>/dev/null; do
  S=$(grep -aom1 'cache_slots=[0-9]*' "$O/ares/replay/ares.log" 2>/dev/null | cut -d= -f2)
  [ -n "$S" ] && break; sleep 10
done
if [ -z "$S" ] || [ "$S" -lt $MIN_SLOTS ]; then
  echo "SLOTS FAIL: $SHA cache_slots=${S:-?}, mínimo $MIN_SLOTS (c4d6496 $REF_SLOTS)" | tee -a "$O/slots.txt"; kill -- -$P 2>/dev/null; exit 1
fi
echo "SLOTS PASS: $SHA cache_slots=$S, mínimo $MIN_SLOTS (c4d6496 $REF_SLOTS)" | tee -a "$O/slots.txt"
# el comienzo del heap (`end` del mapa) módulo 8 KB igual al de la base (PUL_BASE_MAP): 768 B de desplazamiento cuestan
# 0,42 ms en item_job (docs/BANCO_PULSTAR.md, «Regla del heap»). PUL_HEAP_MOVE=1 lo acepta (se declara en heap.txt).
TM=${PUL_TREE:-$ROOT/build/bench/$SHA}/build/pulstar-native.map
endof() { awk '$2 == "end" && $3 == "=" {print $1; exit}' "$1"; }
if [ -n "${PUL_BASE_MAP:-}" ]; then
  E1=$(endof "$PUL_BASE_MAP"); E2=$(endof "$TM")
  if [ $(( E1 & 0x1fff )) -ne $(( E2 & 0x1fff )) ]; then
    if [ "${PUL_HEAP_MOVE:-}" = 1 ]; then echo "HEAP MOVED (declarado): end $E2 frente a $E1 de la base" | tee -a "$O/heap.txt"
    else echo "HEAP FAIL: end $E2 frente a $E1 de la base ($PUL_BASE_MAP), distinto módulo 8 KB (PUL_HEAP_MOVE=1 para aceptarlo)" | tee -a "$O/heap.txt"; kill -- -$P 2>/dev/null; exit 1; fi
  else echo "HEAP PASS: end $E2, base $E1 (igual módulo 8 KB)" | tee -a "$O/heap.txt"; fi
else echo "HEAP sin comprobar: falta PUL_BASE_MAP (el mapa de la base)" | tee -a "$O/heap.txt"; fi
# las tablas del heap donde de verdad quedan (regla, no opción): `end` no basta, porque los huecos de los memalign del
# arranque y cache_slots también las mueven (docs/BANCO_PULSTAR.md, Regla del heap). En el primer estado de la pasada
# (state.s1.6000) tools/pul_heapptr.py lee sus punteros y se comparan módulo 8 KB con los de la base (PUL_HEAP_REF: la
# salida de pul_heapptr.py para la base, p. ej. build/bench/heapref_5dce2bc.txt). Falla y para la pasada si alguna se
# mueve; PUL_HEAP_MOVE=1 lo acepta e imprime cuáles y cuánto (heap.txt).
if [ -z "${PUL_HEAP_REF:-}" ] || [ ! -f "${PUL_HEAP_REF:-}" ]; then
  echo "HEAP TABLES FAIL: falta PUL_HEAP_REF (la salida de tools/pul_heapptr.py para la base, p. ej. build/bench/heapref_5dce2bc.txt)" | tee -a "$O/heap.txt"
  kill -- -$P 2>/dev/null; exit 1
fi
cp -p "$TM" "$O/bench.map"; cp -p "${TM%.map}.elf" "$O/bench.elf"
while kill -0 $P 2>/dev/null && [ ! -f "$O/state.s1.6000" ]; do sleep 20; done
sleep 10
if [ -f "$O/state.s1.6000" ] && python3 -I "$ROOT/tools/pul_heapptr.py" "$O/bench.elf" "$O/bench.map" "$O/state.s1.6000" > "$O/heapptr.txt"; then
  if python3 -I "$ROOT/tools/pul_heapptr.py" --cmp "$PUL_HEAP_REF" "$O/heapptr.txt" > "$O/heapcmp.txt"; then
    echo "HEAP TABLES PASS: $(wc -l < "$O/heapptr.txt") tablas en su sitio módulo 8 KB ($PUL_HEAP_REF)" | tee -a "$O/heap.txt"
  elif [ "${PUL_HEAP_MOVE:-}" = 1 ]; then
    echo "HEAP TABLES MOVED (declarado): $(tr '\n' ';' < "$O/heapcmp.txt")" | tee -a "$O/heap.txt"
  else
    echo "HEAP TABLES FAIL: $(tr '\n' ';' < "$O/heapcmp.txt") (PUL_HEAP_MOVE=1 para aceptarlo)" | tee -a "$O/heap.txt"; kill -- -$P 2>/dev/null; exit 1
  fi
else echo "HEAP TABLES FAIL: sin estado s1.6000 o sin leerlo (heapptr.txt)" | tee -a "$O/heap.txt"; kill -- -$P 2>/dev/null; exit 1; fi
while kill -0 $P 2>/dev/null; do sleep 30; done
# de los estados (states.txt: cuadro y fichero), solo el último antes del dibujo de w3, w5 y w7 (40391, 105079, 156942)
for f in 40391 105079 156942; do awk -v f=$f '$1 < f {s=$2} END {print s}' "$O/states.txt"; done | sort -u > "$O/states_kept.txt"
for s in "$O"/state.*; do grep -qxF "$s" "$O/states_kept.txt" || rm -f "$s"; done
# después: python3 -I tools/ovl_n64.py build/bench/$SHA/build/pulstar/romfs-native/novl.bin <seqs> --max 16
#          cargas en 151500-158400: grep -ah 'KOF NATOVL irqs=' $O/seg*.log
#          hashes: diff $O/hash.txt contra build/bench/out-94b0768/hash.txt (igual a MAME)
