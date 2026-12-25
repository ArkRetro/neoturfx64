#!/bin/sh
# tools/p1_cases.sh DIR: P1 on the host (tools/p1_phase.sh) over the MAME captures of what the stage captures do not
# cover (lane P6, docs/P1_SIN_MAQUINA.md "P6"): each line below is CAPTURE FRAME NAME, a window from that frame's
# first wait interrupt to the logic counter's next reset (or the capture's end). Out: DIR/NAME.* and a line per window.
# The lane's own captures (tools/pul_game_cap.sh NAME INPUTS 1 END, DSW 0xbf):
#   p6_p2join, to 4600: "2400 :edge:joy:START 1 Player Start 1", 2406 ... 0, "3341 :edge:joy:START 2 Players Start 1",
#     3347 ... 0;
# The attract (chain_attract) gives p1host no window from its frames 300-15000 (0 steps paired): its demos are
# checked by tools/check_cases.py (demo) without MAME.
#   p6_test, to 3600: "1600 :TEST Service Mode 1", 1606 ... 0 (the BIOS's menu: no game step for p1host to pair).
set -e
D=$1; mkdir -p "$D"
while read c f n what; do
  [ -z "$c" ] && continue
  AT=f$f sh tools/p1_phase.sh $c "$D" $n > "$D/$n.log" 2>&1 || true
  printf '%-10s %-14s f%-6s %s\n  %s\n  %s\n' "$n" "$c" "$f" "$what" "$(sed -n 2p "$D/$n.log" | cut -c1-200)" "$(tail -1 "$D/$n.log" | cut -c1-220)"
done <<'LIST'
chain_2p 2410 2p_play two players from both STARTs
chain_2p 7000 2p_p1out P1 GAME OVER, P2 goes on
chain_2p 8000 2p_cont P2's continue screen left to run out
chain_2p 9000 2p_attract P2 GAME OVER and back to the attract
chain_best 22700 best_lose ships lost after 50000 points
chain_best 24500 best_name BEST PILOTS name entry
chain_irq2 14963 irq2_cont continues by START taps
chain_opts_s1 7700 opts_over GAME OVER with CONTINUE WITH OUT
chain_opts_s1 8600 opts_back back to the attract
p6_p2join 3300 p2join P2's START during P1's game
LIST
