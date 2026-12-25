# Neo Turf Masters: input scripts and frames per screen (lane C, item 6)

(Copia de `build/cap/turf_inputs/FRAMES.md`; los guiones están allí, fuera de git, junto a las capturas.)

Each `NAME.txt` is a token script for `tools/turf_inputs.py`, and `NAME.in` is the input file it generates (lines `frame port field value`).
All runs use MAME 0.264 `turfmast` with BIOS euro, DSW ff (no Free Play), a fresh nvram and the fixed date of `tools/mame/fixtime.c`.
No run writes to RAM.

Replay with frame numbers, watched variables and snapshots:

    GAME=turfmast KOF_DSW=ff KOF_PROBE_SCRIPT=probe_watch.lua KOF_INPUTS=build/cap/turf_inputs/NAME.in \
      KOF_WATCH="102ea6 10fdb6 10fdb7 107006 102eba" KOF_SNAP_EVERY=30 KOF_PROBE_END=N sh tools/mame/run_probe.sh DIR

Frame numbers are those of `probe_watch.lua`, where frame 1 is the first frame_done.
Snapshot frames come from runs with `KOF_SNAP_EVERY` set to 20, 30 or 60, so a screen's first and last frames are exact only to that step.
Event frames (the `watch.txt` changes) are exact.

The variables used (all from the 68000's code, see docs/CONTROLES.md):

- 0x10FDB6 / 0x10FDB7: BIOS player status for P1 / P2 (0 not playing, 1 playing, 2 continue countdown, 3 game over).
- 0x102EA6: the game's "pausable" flag (its home-mode pause at 0xD8EA).
- 0x107006: the number of the stroke about to be played (it jumps by 2 on a penalty).
- 0x102EBA: the game mode.
  - 0 = 1P stroke play;
  - 1 = 2P stroke play (alternate);
  - 2 = match play;
  - 0xFF = attract or intro.

## basic_1credit: 1 credit, A every 90 frames (Germany)

| Frames | Screen |
|---|---|
| 1528 | START: P1 status 1 |
| 1540-1722 | HOW TO PLAY. The A at 1723 skips it (it reads A/B/C, or D of P1, at 0xE76E) |
| 1740-1890 | Game Selection (STROKE PLAY / MATCH PLAY) |
| 1920-1960 | Golfer Selection |
| 2000-2140 | Course Selection (Germany) |
| 2160-2220 | Course title (South Europe International) |
| 2280-2380 | FINAL DAY START |
| 2440-2470 | Hole 1 map |
| 2500-2590 | "PLAYER 1 TEE SHOT" |
| 2597 | First aim (0x102EA6 = FF) |
| 4560-4600 | FAIRWAY |
| 5160 | ON THE GREEN |
| 5320-6000 | Putting view (aim at 5381: 16.63 m; aim at 5797: 5.14 m) |
| 6580-6620 | Ball lands in the bunker |
| 6640-6700 | BUNKER |
| 6740-6780 | "You must give up playing this hole" |
| 6820-6860 | Golfer reaction |
| 7458 | Hole 2, tee aim |
| 7680-7860 | Ball flight out of bounds |
| 7880-7980 | O.B. |
| 8000-8120 | +1 STROKE PENALTY (0x107006 goes 1 → 3) |
| 10560 | MISSED |
| 10900-10960 | Give up |
| 11040-11340 | Golfer, "REST 0 HOLE" |
| 11349-12254 | Continue countdown 9 → 0 (P1 status 2) |
| 12255 | Status 3 |
| 12360-12720 | GAME OVER |
| 12315 | Status 0 |
| 12830 on | Attract |

## round_18: a complete round of 18 holes with continues (Germany)

The script inserts 8 coins, then repeats `A w74 A w58 S`, with 4 more coins every 40 repetitions.
P1's START only acts in the continue countdown.

| Frames | Screen |
|---|---|
| 1703 | START |
| 2657, 8058, 13018, 17078, 21758, 26898, 31443, 36448, 40778, 44828, 50238, 53218, 57538, 61633, 64838, 69258, 73578, 78628 | Holes 1-18 begin (0x107006 = 1) |
| 12434-12603, 21264-21343, 30634-30803, 40194-40363, 49654-49823, 56954-57123, 64344-64423, 72994-73163 | Continue countdowns (status 2 → 1) |
| 81600-81780 | O.B. and +1 STROKE PENALTY on hole 18 |
| 81900-82200 | "You have finished the final round" |
| 82280 | Leaderboard (FINAL ROUND) |
| 82380-82500 | Score card |
| 82620-83020 | "32th PLACE / Try next play!" |
| 83160-83280 | BEST SCORE |
| 83400-83820 | GAME OVER |
| 83836 | Status 0 |

After 83900, the script's START with credits left begins a new game (83983): use frames up to 83900.

## course_germany / course_japan / course_usa / course_australia: hole 1 of each course

Each script moves the cursor on Course Selection, then confirms with A at 2040 or later.

| Course | Selection | Title | Hole 1 map | Tee aim (0x102EA6) |
|---|---|---|---|---|
| Germany (Baden National, 454 y par 4) | none | 2100-2220 | 2600-2700 | 3168 |
| Japan (Fujiyama Oriental, 426 y par 4, water in front of the tee) | R | 2100-2220 | 2600-2700 | 3166 |
| USA (Grand Canyon, 460 y par 4) | D | 2100-2220 | 2600-2700 | 3167 |
| Australia (409 y par 4, water on the left) | R D | 2100-2230 | 2610-2710 | 3181 |

## water_japan: tee shot into the water (Japan, hole 1)

The tee shot is A at 3200, then A 25 frames later.

| Frames | Screen |
|---|---|
| 3166 | Tee aim |
| 3390-3570 | Splash, ball under water |
| 3600-3720 | O.B. |
| 3720-3840 | +1 STROKE PENALTY (0x107006 goes 2 → 3 at 3901) |
| 3930-3960 | "PLAYER 1 3RD SHOT" |

## putt_holein: putt holed (Germany, hole 1)

The script is basic_1credit up to 5789, then the putt: A at 5817, then A 20 frames later.

| Frames | Screen |
|---|---|
| 5797 | Putt aim, 5.14 m |
| 5900-5960 | Ball rolls into the cup (REST 0m 0cm) |
| 6000-6160 | DOUBLE BOGEY (putting view) |
| 6180-6400 | Golfer reaction, DOUBLE BOGEY |
| 6420-6660 | "-2 HOLE / REST 1 HOLE" |
| 6675 | 0x102EA6 = 0 |
| 6700 on | Leaderboard (FINAL ROUND) |

## match_join: P2 joins P1's game for match play

The script plays P1 as in basic_1credit. P2 inserts a coin at 3360 and presses START at 3390.

| Frames | Screen |
|---|---|
| 3306 | P1 aiming (0x102EA6 = FF, P1 status 1) |
| 3416 | P2's START reaches the BIOS while P1 is aiming. At that frame: P2 status 0 → 1, 0x102EBA 0 → 2, 0x102EA6 FF → 0 |
| 3460-3630 | "Here we go into the match play finals with new comer" |
| 3750-3870 | Golfer Selection (P1 and P2) |
| 3930-4050 | Course Selection |
| 4110 | The German Tournament |
| 4170-4290 | FINAL MATCH |
| 4570 | P1 tee aim |
| 4900-4960 | MISSED |
| 5097 | P1's turn ends |
| 5160-5200 | "PLAYER 2 TEE SHOT" |
| 5210 | P2 aiming: the opponent's turn, with both statuses 1 |
| 5610-5910 | P2's ball flight, FAIRWAY |
| 6051 | P1's 2nd shot |

## match_2p / stroke_2p: two players from the start

Two coins, then P1 START and P2 START.
match_2p confirms the Game Selection cursor where it is: MATCH PLAY, 0x102EBA = 2.
stroke_2p moves it with L first: 2P stroke play (alternate), 0x102EBA = 1.

| Frames (match_2p / stroke_2p) | Screen |
|---|---|
| 1553 / 1553 | P1 status 1 |
| 1589 / 1589 | P2 status 1 |
| 1620-1700 | HOW TO PLAY |
| 1740-1890 | Game Selection |
| 1920 / 1920-2100 | Golfer Selection |
| 2040 / 2160 | Course Selection |
| 2100-2160 / 2220-2280 | Course title |
| 2220-2280 | FINAL MATCH vs (match_2p) |
| 2340-2400 | FINAL DAY START (stroke_2p) |
| 2486 / 2711 | P1 tee aim |
| 3000-3060 / 3240 | "PLAYER 2 TEE SHOT" |
| 3070 / 3282 | P2 aiming |

## d_button_match: D during match play

This is match_join with P1's D held 40 frames at 6080, 6380 and 7020, and P2's D held at 6141.
0x10D514 shows bit 7 set while D is held.
Nothing changes on screen.
The read at 0xF4CC (match play with D held) never runs, and 0x10D4BC does not change.

## ne_search: a full round in the top 5 (host search; MAME follows it)

Name entry needs a top-5 score on BEST SCORE (the 5th entry is +4 over 18 holes); `round_18` ends 32nd.

The search runs on the host (`p1boot`, the cartridge's own code), shot by shot, with legitimate inputs only and no
memory writes:
- `P1_FORK=N` makes p1boot a fork server at VBlank N. `T FILE MIN MAX ADDR VAL` tries an input file in a child, which
  stops when byte ADDR turns VAL (after being something else) and prints the watched bytes (`P1_FORKOUT`).
  `F FILE N` makes a child the server at N; `Q` ends it and the parent serves again (backtracking).
- A shot is aim (U/D club, L/R aim), A for power, A for impact. Each trial runs to the next aim (0x102EA6 = FF) and
  is scored by the distance to the pin (0x10D4AA). Continues: START, then A every 90 frames until the next aim;
  5 credits (coins at 1182-1282).

Result (about 25 min of search; the inputs are in `build/cap/turf_inputs/ne_search.in`, MAME frames, 380 events):
- 18 holes in 68 strokes (−4): 3 3 2 3 4 3 3 3 4 6 2 3 3 2 8 4 5 7, "South Europe International", 3rd place;
- the host writes the record at VBlank 76302 (0x100004: `FC 00 E6 E6 01`: −4, first place, the letters left to the
  timer) and saves at 77608 (0x10FDB6 1 → 0, backup RAM fnv1a 3d798060).

On the cartridge (ares, 83500 steps, 48 min): the same save request, fnv1a 3d798060; 0 dry; no error. Pictures at
74300 (TRIPLE BOGEY on 18), 75200 (FINAL ROUND leaderboard), 76200 (PLAYER 1 3rd PLACE), 77200 (the ending's
sunset), then the title's countdown and a new game.

MAME follows it to the end with the count of today: `tools/turf_vb.py` on a `probe_vb.lua` capture of it (84000 frames, the port's own
sound replies): 83244 VBlanks, 0x102E55 the same in all, 2094 of them inside a step here and there. `round_18` the same way: 51244 and
2079, its command 1196 (MAME frame 47683) in them. The difference first seen at interrupt 28904 is gone, and that build is no longer
there to repeat it: the step before that VBlank ends 57 cycles before it, so any routine left out of the count moves it. The list of the
first version had 877 functions and that of d7befde has 1441; today's code with the list of 877 has 642 of the 1165 VBlanks inside
steps up to there. The routines still outside the list (1487 of 2928) are those no capture or random game has run: one of them inside a
long step would shorten it (Pulstar's list is `all`, which has no such gap; here its size in memory is still to be measured).

Variables for that search (MAME 0.264, found in `basic_1credit` dumps):
- distance to the pin: word 0x10D4AA (also 0x102CF6), about 4 units per yard; e.g. 1792 at the tee of Germany 1
  (448 y), 72 and 22 for putts of 16.63 m and 5.14 m;
- stroke about to be played: 0x107006; hole result 0x107026 (0x01 holed, 0xFF given up), cleared with 0x107006;
- per-hole scores: 18 bytes at 0x107014 (P1) and 0x10703A (P2); player structs 0x107004 / 0x10702A, current player
  0x107076; course index 0x10D4B8 (byte 0x10D4B9 stored with the record).

Entry points in the 68000 program (static reading):
- 0x73B72: the end-of-round ranking task (spawned from 0xEEA4). 0x73BB0: 1P stroke play (0x102EBA = 0) sums the
  player's 18 hole scores (0x73B28) and compares with the 5th record's score at 0x100018 + 0x48 (par 72) at 0x73BF4;
  if better it spawns 0x73D3C with flag (17,a0) = 1 (0x73C06). 2P (0x102EBA ≠ 0): 0x73C2A orders both players and
  compares the same way.
- 0x73D34 / 0x73D3C: the BEST SCORE screen (also from the attract at 0x6B8AC); with the flag it spawns 0x73DC4
  (0x73D50).
- 0x73DC4: name entry. Computes the total - 72, finds the rank in the table at 0x100004 (5 entries of 5 bytes:
  score - 72, three letters initialised to 0xE6, course from 0x10D4B9), shifts the lower entries (0x73DF6-0x73E16),
  then the input loop at 0x73E74: P1's 0x10D515/0x10D516, or P2's 0x10D520/0x10D521 when 0x107076 = 0x10702A;
  A (bit 4) confirms a letter (sound 0x1061), three letters; timers (20,a6) = 600 and (74,a6) = 1800 frames; ends at
  0x74014. The records live in the game's backup block (header: 0xD4 bytes from 0x100000).
