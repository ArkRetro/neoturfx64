.DEFAULT_GOAL := all
N64_INST ?= /workspace/toolchains/package/opt/libdragon
export N64_INST
# The game (tools/game.py, docs/PORTING_NEW_GAME.md): pulstar, or kof98 (the port this tree comes from).
GAME ?= turfmast
# Pulstar's product mode by default: live VRAM (KOF_LIVE, NHW_LIVE) and the scheduler without slices (KOF_NSCHED,
# src/neo/nsched.c), the mode every ROM and measure is made in (docs/FLUJO.md). The old mode only when asked for:
# make KOF_LIVE= KOF_NSCHED= (empty: neo_sched.c and the VRAM write log)
ifneq ($(filter pulstar turfmast,$(GAME)),)
KOF_LIVE ?= 1
KOF_NSCHED ?= 1
# the sprites' lines into runs on the RSP (src/rdp_lspc.c KOF_RECTS_JOBS, two record buffers;
# docs/RENDER_PULSTAR.md 3.2); make KOF_RECTS_JOBS=0: the runs on the CPU
KOF_RECTS_JOBS ?= 1
endif
# The user's MAME 0.264 files (never in git, CLAUDE.md).
GAME_ZIP ?= /home/user/roms/$(GAME).zip
KOF98_ZIP ?= $(GAME_ZIP)
NEOGEO_ZIP ?= /home/user/roms/neogeo.zip
# what changes with the game, from tools/game.py (MAME 0.264's ROM table and driver): the P ROM the cartridge pages,
# the sprite tiles (MAME's address mask), the C ROMs, the cartridge's title; GAME_<GAME> (GAME_KOF98: kof98's protection in
# nhw.c; GAME_PULSTAR, GAME_KOF98: the N64 pad mapping in kof_main.c, docs/CONTROLES.md)
GAME_PROM_SIZE := $(shell python3 tools/game.py $(GAME) prom_size)
GAME_SPRITE_TILES := $(shell python3 tools/game.py $(GAME) sprite_tiles)
GAME_TITLE := $(shell python3 tools/game.py $(GAME) title)
GAME_UC := $(shell echo $(GAME) | tr a-z A-Z)
GAME_DEFS := -DGAME_PROM_SIZE=$(GAME_PROM_SIZE) '-DGAME_NAME="$(GAME_UC)"' -DGAME_$(GAME_UC)
BUILD_DIR := build
# the flags of the kof_main variants (KOF_MAIN_FLAGS: KOF_BENCH_* and the rest) and of the native code's objects
# (NAT_OPT, NAT_DIAG, RECOMP_OPT) in stamp files, rewritten when they change (the $(shell) calls after NAT_DIAG): a
# prerequisite of those objects, so no build keeps an object made with other flags
KOF_FLAGS_STAMP := $(BUILD_DIR)/kof98/main_flags.cfg
# the build's commit for the speed panel (kof_debug_git): its own stamp, so only kof_debug.o is built again
KOF_GIT_STAMP := $(BUILD_DIR)/kof98/git_id.txt
KOF_PANEL_GIT := $(shell git rev-parse --short=7 HEAD 2>/dev/null)$(shell git diff --quiet HEAD -- src tools Makefile 2>/dev/null || echo -dirty)
$(shell mkdir -p $(BUILD_DIR)/kof98; echo '$(KOF_PANEL_GIT)' | cmp -s - $(KOF_GIT_STAMP) || echo '$(KOF_PANEL_GIT)' > $(KOF_GIT_STAMP))
NAT_FLAGS_STAMP := $(BUILD_DIR)/native/nat_flags.cfg
N64_MKDFS_ROOT := romfs
HOST_GOALS := check clean cache-sim print-CAPTURE_FRAMES
ifeq ($(MAKECMDGOALS),)
NEED_SDK := 1
else ifneq ($(filter-out $(HOST_GOALS),$(MAKECMDGOALS)),)
NEED_SDK := 1
endif
ifdef NEED_SDK
include $(N64_INST)/include/n64.mk
endif
HOST_CC ?= cc
HOST_CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror
$(BUILD_DIR)/src/%.o: CC = $(N64_CC)
$(BUILD_DIR)/src/%.o: CFLAGS = $(N64_CFLAGS) -MMD
# the reply model's driver is the game's (GAME_PULSTAR: 089-m1, tools/pulstar_proto_cycles.py)
$(BUILD_DIR)/src/audio/snd_proto.o: CFLAGS += $(GAME_DEFS)
$(BUILD_DIR)/src/audio/snd_proto.o: $(KOF_FLAGS_STAMP)
ifeq ($(GAME),turfmast)   # (200-m1's times: run on the host's Z80, about two minutes)
$(BUILD_DIR)/src/audio/snd_proto.o: CFLAGS += -I$(BUILD_DIR)
$(BUILD_DIR)/src/audio/snd_proto.o: $(BUILD_DIR)/p1/turf_replies.h
$(BUILD_DIR)/p1/turf_replies.h: tools/turf_replies.py tools/recomp/z80replay.c
	python3 tools/turf_replies.py $@
endif
# lane C's audio-only PC sampler (src/audio/kof_audio.c): make KOF_AUDIO_PROF=from,to (calls of kof_audio_frame)
$(BUILD_DIR)/src/audio/kof_audio.o: CFLAGS += $(if $(KOF_AUDIO_PROF),-DKOF_AUDIO_PROF=$(KOF_AUDIO_PROF)) $(if $(KOF_AUDIO_TRACE),-DKOF_AUDIO_TRACE)

# ROM regions (tools/verify_rom.py): checked by content against MAME 0.264.
ROM_STAMP := $(BUILD_DIR)/rom/.verified-$(GAME)
$(ROM_STAMP): tools/verify_rom.py tools/game.py
	rm -f $(BUILD_DIR)/rom/.verified-*
	python3 tools/verify_rom.py --game $(GAME) $(GAME_ZIP) $(NEOGEO_ZIP) $(BUILD_DIR)/rom && touch $@
C_ROMS := $(addprefix $(BUILD_DIR)/rom/,$(shell python3 tools/game.py $(GAME) sprites))

# Sprite tiles: CI4, LZ4 blocks (tools/build_sprites.c, docs/VIDEO.md).
$(BUILD_DIR)/host/build_sprites: tools/build_sprites.c tools/lz4opt.c src/lz4_block.h src/sprite_pack.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $< -o $@
romfs/sprites.pak: $(BUILD_DIR)/host/build_sprites $(ROM_STAMP)
	@mkdir -p romfs
	$(BUILD_DIR)/host/build_sprites --tiles $(GAME_SPRITE_TILES) $@ $(C_ROMS)

# Fix tiles, zoom table, palette levels and the captured frames (tools/build_romfs.py).
# The captures come from tools/capture_video.py (MAME 0.264): `make capture`.
CAPTURE_FRAMES ?= 300,420,480,520,600,960,1020,1080,1345,1350,1640,1800,2040,2280,2420,2500,2545,2720,2800,2880,3000,3780,3785,3850,3900,4020,4065,4135,4140,4190,4200,4250,4360,4390,4420,4620,4680,5910,5950
.PHONY: capture
capture: $(ROM_STAMP)
	python3 tools/capture_video.py lut --lut --last 3
	python3 tools/capture_video.py attract --frames $(CAPTURE_FRAMES)
# A match from coin to round 3 (docs/VIDEO.md, sprite cache in real play), consecutive frames: about 2.3 GB.
PLAY_FRAMES = $(shell python3 -c "print(','.join(str(f) for a,b in ((5300,5720),(6900,8460),(9440,10340),(12240,13260)) for f in range(a,b+1)))")
.PHONY: capture-play
capture-play: $(ROM_STAMP)
	python3 tools/capture_video.py play --frames $(PLAY_FRAMES) --inputs "$$(cat tools/mame/play_inputs.txt)" --last 13262
$(BUILD_DIR)/capture/lut/lut.bin:
	@echo "No MAME capture yet: run 'make capture' (MAME 0.264, docs/VIDEO.md)"; exit 1
romfs/frames.txt: tools/build_romfs.py $(ROM_STAMP) $(wildcard $(BUILD_DIR)/capture/attract/frame_*.bin) $(BUILD_DIR)/capture/lut/lut.bin
	python3 tools/build_romfs.py

# Tiles each sprite set and stage can draw, from the 68000 program (tools/sprite_sets.py, docs/VIDEO.md).
$(BUILD_DIR)/prog/p68k.bin: tools/game_program.py tools/kof98_program.py $(ROM_STAMP)
	python3 tools/game_program.py --game $(GAME) --rom $(BUILD_DIR)/rom --out $@
$(BUILD_DIR)/prog/sprite_sets.txt: tools/sprite_sets.py tools/m68k.py $(BUILD_DIR)/prog/p68k.bin
	python3 tools/sprite_sets.py --image $(BUILD_DIR)/prog/p68k.bin --out $@

ROMFS_FILES := romfs/sprites.pak romfs/frames.txt $(BUILD_DIR)/prog/sprite_sets.txt

SRCS := src/main.c src/lspc.c src/lspc_win.c src/rdp_lspc.c src/spr_cache.c src/blk_pack.c src/neo_vi.c src/colour.c src/kof_debug.c src/kof_reset.c
# rsp_*.S: RSP microcode (n64.mk tells it by the name)
OBJS := $(patsubst src/%.c,$(BUILD_DIR)/src/%.o,$(SRCS)) $(BUILD_DIR)/src/rsp_colour.o $(BUILD_DIR)/src/rsp_rects.o
$(BUILD_DIR)/kof98-video.dfs: $(ROMFS_FILES)
$(BUILD_DIR)/kof98-video.elf: $(OBJS)
# .text.0hot (src/lspc.h: LSPC_HOT) first, in one stretch
$(BUILD_DIR)/kof98-video.elf: LDFLAGS += --sort-section=name
kof98-video.z64: N64_ROM_TITLE = "KOF98 VIDEO TEST"
kof98-video.z64: $(BUILD_DIR)/kof98-video.dfs

# Timing cartridge for real hardware (docs/MISTER_BENCH.md): the same program built with KOF_BENCH, the combat and
# attract frames in BENCH_ROMFS (tools/build_bench.sh makes it from the user's ROM and MAME captures).
BENCH_ROMFS ?= $(BUILD_DIR)/bench/romfs
BENCH_OBJS := $(filter-out $(BUILD_DIR)/src/main.o,$(OBJS)) $(BUILD_DIR)/bench/main.o
$(BUILD_DIR)/bench/main.o: src/main.c
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -MMD -DKOF_BENCH -c -o $@ $<
-include $(BUILD_DIR)/bench/main.d
$(BUILD_DIR)/kof98-video-bench.dfs: N64_MKDFS_ROOT := $(BENCH_ROMFS)
$(BUILD_DIR)/kof98-video-bench.dfs: $(BENCH_ROMFS)/frames.txt
$(BUILD_DIR)/kof98-video-bench.elf: $(BENCH_OBJS)
$(BUILD_DIR)/kof98-video-bench.elf: LDFLAGS += --sort-section=name
kof98-video-bench.z64: N64_ROM_TITLE = "KOF98 VIDEO BENCH"
kof98-video-bench.z64: $(BUILD_DIR)/kof98-video-bench.dfs

# CPU benchmark cartridge (src/cpu_main.c, docs/CPU.md): the recompiled 68000
# program on the hardware layer src/neo/, timed in ares. Needs
# build/recomp/ (tools/check_chain.sh) and romfs-cpu/ (tools/build_cpu_romfs.py).
# the recompiled 68000 code (docs/CPU.md 7): in ares -O2 is slower than -Os in the
# attract (13.2-13.8 vs 12.7-13.0 ms) and in combat (27.6 vs 26.6 ms), and 440 KB larger
RECOMP_OPT ?= -Os
# The cold chunks stay in the cartridge as overlays (docs/CPU.md "Superposiciones";
# build/recomp_ovl/ from tools/check_chain.sh with RECOMP_HOT): CPU_OVL_WINDOWS
# windows in the main program, each group linked at its own one.
CPU_OVL_WINDOWS ?= 16
CPU_OVL_SRCS := $(sort $(wildcard $(BUILD_DIR)/recomp_ovl/ovl/ovl_*.c))
CPU_OVL_OBJS := $(patsubst $(BUILD_DIR)/recomp_ovl/ovl/%.c,$(BUILD_DIR)/cpu/ovl/%.o,$(CPU_OVL_SRCS))
CPU_OVL_EXTERNS := R __ctzdi2 __popcountdi2 m68k_exc_raised m68k_exception m68k_mask_changed mr16 mr32 mr8 mw16 mw32 mw8 recomp_find recomp_irq_poll
COMMA := ,
EMPTY :=
SPACE := $(EMPTY) $(EMPTY)
CPU_OBJS := $(BUILD_DIR)/cpu/cpu_main.o $(BUILD_DIR)/cpu/neo_hw.o $(BUILD_DIR)/cpu/neo_sched.o $(BUILD_DIR)/cpu/upd4990a.o $(BUILD_DIR)/cpu/kof98_main.o $(BUILD_DIR)/cpu/irqpoints.o
$(BUILD_DIR)/cpu/kof98_main.o: $(BUILD_DIR)/recomp_ovl/kof98_main.c tools/recomp/m68k_rt.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(RECOMP_OPT) -w -DRECOMP_IRQCHECK -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/cpu/ovl/%.o: $(BUILD_DIR)/recomp_ovl/ovl/%.c tools/recomp/m68k_rt.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(RECOMP_OPT) -G0 -w -DRECOMP_IRQCHECK -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/cpu/ovl_cfg.h: $(CPU_OVL_OBJS) tools/link_cpu_overlays.py
	python3 tools/link_cpu_overlays.py cfg $@ $(CPU_OVL_WINDOWS) $(subst $(SPACE),$(COMMA),$(CPU_OVL_EXTERNS)) $(CPU_OVL_OBJS)
romfs-cpu/ovl.bin: $(BUILD_DIR)/kof98-cpu.elf $(CPU_OVL_OBJS) $(BUILD_DIR)/recomp_ovl/ovl/groups.txt tools/link_cpu_overlays.py
	python3 tools/link_cpu_overlays.py link $< $(BUILD_DIR)/recomp_ovl/ovl/groups.txt $@ $(CPU_OVL_OBJS)
# MAME 0.264's 68000 interrupt and access points (tools/m68k_mame_irq.py on MAME's src/devices/cpu/m68000, then
# tools/m68k_irqtable.py; tools/check_chain.sh makes both): generated from MAME's code alone, so the same for every
# worktree. irqpoints.c goes into every cartridge (irqt_access, irqt_checks, irqt_path) and m68k_irqpoints.py into
# the native code (tools/native68k.py --irqpoints); an older generator's tables built a different cartridge from
# the same sha, so a make with any other content stops here. Both are in git (tools/recomp/mame0264/, MAME's code
# only: THIRD_PARTY.md), copied to build/recomp when missing; tools/check_chain.sh makes them again from MAME's tree
# when it has one (MAME_SRC) and stops if they differ from the copies in git.
IRQPOINTS_MD5 := build/recomp/m68k_irqpoints.py:c382e70550f576eaa4a260fe9741ae05 build/recomp/irqpoints.c:a37fd8cbe5c22b201baf22f661e8973e
IRQPOINTS_BAD := $(strip $(foreach e,$(IRQPOINTS_MD5),$(if $(wildcard $(word 1,$(subst :, ,$(e)))),$(if $(filter $(word 2,$(subst :, ,$(e))),$(firstword $(shell md5sum $(word 1,$(subst :, ,$(e)))))),,$(word 1,$(subst :, ,$(e)))))))
ifneq ($(IRQPOINTS_BAD),)
$(error $(IRQPOINTS_BAD): not MAME 0.264's tables of the current tools/m68k_mame_irq.py (Makefile IRQPOINTS_MD5): cp tools/recomp/mame0264/m68k_irqpoints.py tools/recomp/mame0264/irqpoints.c build/recomp/)
endif
$(BUILD_DIR)/recomp/irqpoints.c $(BUILD_DIR)/recomp/m68k_irqpoints.py: $(BUILD_DIR)/recomp/%: | tools/recomp/mame0264/%
	@mkdir -p $(dir $@)
	cp tools/recomp/mame0264/$* $@
$(BUILD_DIR)/cpu/irqpoints.o: $(BUILD_DIR)/recomp/irqpoints.c
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -w -c -o $@ $<
$(BUILD_DIR)/cpu/neo_sched.o: src/neo/neo_sched.c src/neo/neo_sched.h src/neo/upd4990a.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -c -o $@ $<
# KOF_NSCHED=1: src/neo/nsched.c, the scheduler without slices (docs/ARQ_NATIVA.md step 2), instead of neo_sched.c
$(BUILD_DIR)/cpu/nsched.o: src/neo/nsched.c src/neo/neo_sched.c src/neo/neo_sched.h src/neo/upd4990a.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -c -o $@ $<
$(BUILD_DIR)/cpu/upd4990a.o: src/neo/upd4990a.c src/neo/upd4990a.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -c -o $@ $<
$(BUILD_DIR)/cpu/neo_hw.o: src/neo/neo_hw.c src/neo/neo_hw.h src/neo/neo_sched.h src/neo/upd4990a.h tools/recomp/m68k_rt.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DRECOMP_IRQCHECK -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/cpu/cpu_main.o: src/cpu_main.c src/neo/neo_hw.h tools/recomp/m68k_rt.h $(BUILD_DIR)/cpu/ovl_cfg.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DCPU_OVL -I$(BUILD_DIR)/cpu -Isrc -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/kof98-cpu.dfs: N64_MKDFS_ROOT := romfs-cpu
$(BUILD_DIR)/kof98-cpu.dfs: $(wildcard romfs-cpu/*) romfs-cpu/ovl.bin
$(BUILD_DIR)/kof98-cpu.elf: LDFLAGS += $(foreach s,$(CPU_OVL_EXTERNS),--undefined=$(s))
$(BUILD_DIR)/kof98-cpu.elf: $(CPU_OBJS)
kof98-cpu.z64: N64_ROM_TITLE = "KOF98 CPU TEST"
kof98-cpu.z64: $(BUILD_DIR)/kof98-cpu.dfs

# MiSTer timing cartridge of the CPU (docs/MISTER_BENCH.md, tools/build_cpu_bench.sh):
# the attract and the combat in a row, results on screen. Files in CPU_BENCH_ROMFS.
CPU_BENCH_ROMFS ?= $(BUILD_DIR)/cpu_bench/romfs
# -DCPU_PROF: sampling profile of the steady combat (tools/cpu_prof.py)
CPU_BENCH_FLAGS ?=
CPU_BENCH_OBJS := $(BUILD_DIR)/cpu/cpu_bench.o $(filter-out $(BUILD_DIR)/cpu/cpu_main.o,$(CPU_OBJS))
$(BUILD_DIR)/cpu/cpu_bench.o: src/cpu_main.c src/neo/neo_hw.h tools/recomp/m68k_rt.h $(BUILD_DIR)/cpu/ovl_cfg.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DCPU_OVL -DCPU_BENCH $(CPU_BENCH_FLAGS) -I$(BUILD_DIR)/cpu -Isrc -Itools/recomp -c -o $@ $<
$(CPU_BENCH_ROMFS)/ovl.bin: $(BUILD_DIR)/kof98-cpu-bench.elf $(CPU_OVL_OBJS) $(BUILD_DIR)/recomp_ovl/ovl/groups.txt tools/link_cpu_overlays.py
	python3 tools/link_cpu_overlays.py link $< $(BUILD_DIR)/recomp_ovl/ovl/groups.txt $@ $(CPU_OVL_OBJS)
$(BUILD_DIR)/kof98-cpu-bench.dfs: N64_MKDFS_ROOT := $(CPU_BENCH_ROMFS)
$(BUILD_DIR)/kof98-cpu-bench.dfs: $(wildcard $(CPU_BENCH_ROMFS)/*) $(CPU_BENCH_ROMFS)/ovl.bin
$(BUILD_DIR)/kof98-cpu-bench.elf: LDFLAGS += $(foreach s,$(CPU_OVL_EXTERNS),--undefined=$(s))
$(BUILD_DIR)/kof98-cpu-bench.elf: $(CPU_BENCH_OBJS)
kof98-cpu-bench.z64: N64_ROM_TITLE = "KOF98 CPU BENCH"
kof98-cpu-bench.z64: $(BUILD_DIR)/kof98-cpu-bench.dfs

# the native code's resident part (tools/gen_native.sh). In ares -O2 -freorder-blocks-and-partition -fno-dwarf2-cfi-asm
# (the slow paths, native_rt.h's cold calls, out of the hot code) is slower than -Os on the bench: 5944/13036 against
# 5618/11771 us (attract/combat steady medians)
NAT_OPT ?= -Os
# not an optimisation choice, always on: the generated code keeps g_d0..g_left in s0-s5 as global register variables
# (tools/native68k.py head) and GCC's -fipa-ra drops their writes around a call to a function of the same file that it
# knows leaves those registers alone (nf_007662's g_left -= 10 and -= 162 around nf_ror.constprop.0: the cycle count
# goes wrong and the ares check of chain_playv fails at irq 523, docs/CPU.md 10)
# KOF_LIVE=1: live VRAM with the beam guard (src/native/nhw.c NHW_LIVE, docs/ARQ_NATIVA.md 3.2): every file that
# includes nhw.h (the native code through this variable and NAT_DIAG, kof_main.c and nhw.c through KOF_CFG_DEFS)
NAT_LIVE = $(if $(KOF_LIVE),-DNHW_LIVE)
NAT_GREG_CFLAGS := -fno-ipa-ra $(NAT_LIVE)
# Native timing cartridge (tools/native68k.py, docs/CPU.md 10): the same two captures as kof98-cpu-bench.z64 with the
# native code of kof98-native.z64's resident part (build/native/ovl/main.c, ROM-derived; every function of the vsall
# coverage would not fit) and its cold functions as exact runs (native_rt.h NAT_OVL_INTERP); its romfs is
# CPU_BENCH_ROMFS without ovl.bin.
NATIVE_BENCH_OBJS := $(BUILD_DIR)/native/cpu_nbench.o $(BUILD_DIR)/native/kof98_native_n64.o $(BUILD_DIR)/cpu/neo_hw.o \
  $(BUILD_DIR)/cpu/neo_sched.o $(BUILD_DIR)/cpu/upd4990a.o $(BUILD_DIR)/cpu/irqpoints.o
$(BUILD_DIR)/native/kof98_native_n64.o: $(BUILD_DIR)/native/ovl/main.c tools/recomp/m68k_rt.h tools/recomp/native_rt.h tools/recomp/nat_hand.h tools/recomp/m68k_interp.h $(NAT_FLAGS_STAMP)
	$(N64_CC) $(N64_CFLAGS) $(NAT_OPT) $(NAT_GREG_CFLAGS) -w -DRECOMP_IRQCHECK -DNATIVE -DNAT_OVL_INTERP -Itools/recomp -Isrc -c -o $@ $<
$(BUILD_DIR)/native/cpu_nbench.o: src/cpu_main.c src/neo/neo_hw.h tools/recomp/m68k_rt.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DCPU_BENCH -DNATIVE $(CPU_BENCH_FLAGS) -Isrc -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/kof98-native-bench.dfs: N64_MKDFS_ROOT := $(BUILD_DIR)/native/romfs
$(BUILD_DIR)/kof98-native-bench.dfs: $(wildcard $(BUILD_DIR)/native/romfs/*)
$(BUILD_DIR)/kof98-native-bench.elf: $(NATIVE_BENCH_OBJS)
kof98-native-bench.z64: N64_ROM_TITLE = "KOF98 NATIVE BENCH"
kof98-native-bench.z64: $(BUILD_DIR)/kof98-native-bench.dfs

# Integrated cartridge (src/kof_main.c, docs/INTEGRATION.md): the recompiled 68000 (lane A, the objects above),
# lane B's video pipeline and lane C's live sound side (below). Files in KOF98_ROMFS (tools/build_kof98.sh makes them from the
# user's ROM and a MAME capture); its ovl.bin is linked against this ELF.
# kof98-check.z64 is the validation build (-DKOF_CHECK): KOF98_CHECK_ROMFS holds KOF98_ROMFS's files plus the capture's.
KOF98_ROMFS ?= $(BUILD_DIR)/kof98/romfs
KOF98_CHECK_ROMFS ?= $(BUILD_DIR)/kof98/romfs-check
# The live sound side (lane C): snd_cpu.c with the recompiled sm1 and m1 Z80 code (SND_GEN: kof98_z80.c and
# sm1_z80.c from tools/recompz80.py, ROM-derived, never in git), the YM2610 model, and lane A's scheduler glue
# (tools/recomp/hwsnd.c, as tools/check_chain.sh builds it for hwchain_snd). Z80_OP_ATTR stays plain inline
# (docs/MEMORY.md: 768 KB of code with sm1).
SND_GEN ?= $(BUILD_DIR)/z80/gen
# KOF_FM_RSP (default 1): the FM on the RSP (lane C's overlays, src/kof_main.c; exact: KOF_FM_CHECK=1 with it, a CPU
# chip that checks every sample, gives 0 different across the watchdog reset); KOF_FM_RSP= runs the whole YM2610 on
# the CPU. Change either with make clean of build/kof98/kof_main.o.
KOF_FM_RSP ?= 1
# KOF_FULL_RATE=1 (a slow frame slows the game instead of skipping its animation): every picture built and drawn
# (kof98.z64 skips pictures while the frames are behind the Neo Geo's 16 896 us, at most KOF_MAX_SKIP in a row,
# default 1, the user's choice; kof98-check.z64 never does). Same make clean of
# build/kof98/kof_main.o.
# KOF_CHECK_SKIP=3 (kof98-native-check.z64): the combat's picture skipping in the check, 3 pictures skipped and the
# next built and compared with MAME's, whatever the time (the skipped frames' log and fix rows carried over to it).
# KOF_SOUND_EXACT=1: that exact sound side (validation and DEBUG). Unset (production, docs/AUDIO.md 10): no Z80 and
# no YM2610; the commands play through src/audio/kof_audio.c (renders and the V-ROM's ADPCM-A data, rom:/audio/) and
# the reply latch comes from the protocol model src/audio/snd_proto.c (tools/recomp/hwproto.c). Its romfs is
# KOF98_ROMFS without the Z80 ROMs and the V-ROM, plus audio/ (tools/kof98_prod_romfs.py). Change it with make clean
# of build/kof98/kof_main.o.
# For any other game (Pulstar: docs/AUDIO.md P4) the default is the exact side: its music is ADPCM-B from the V-ROM,
# nothing to render, and the replies need the driver's own timing.
# turfmast (docs/TURFMAST_NATIVO.md): neither, KOF_NO_SOUND: no Z80 program, no YM2610 and no sound yet (src/audio/snd_none.c).
KOF_NO_SOUND := $(if $(filter turfmast,$(GAME)),1)
KOF_SOUND_EXACT ?= $(if $(filter kof98,$(GAME))$(KOF_NO_SOUND),,1)
# kof_audio.o's Opus music: libdragon's Opus RSP glue with an FFT plan for any CELT mode and the de-emphasis below
# 40 kHz (tools/patch_opus_rsp.py, docs/AUDIO.md 9.5), linked before libdragon.a in place of its libopus_rsp.o
LIBDRAGON_SRC ?= /workspace/toolchains/libdragon
KOF_OPUS_RSP_O := $(BUILD_DIR)/src/audio/opus/libopus_rsp.o
$(BUILD_DIR)/src/audio/opus/libopus_rsp.c: $(LIBDRAGON_SRC)/src/audio/libopus_rsp.c tools/patch_opus_rsp.py
	@mkdir -p $(dir $@)
	python3 tools/patch_opus_rsp.py $< $@
$(KOF_OPUS_RSP_O): $(BUILD_DIR)/src/audio/opus/libopus_rsp.c tools/opus_text_order.py
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -I$(LIBDRAGON_SRC)/src/audio -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -Wno-all -c -o $@ $<
	python3 tools/opus_text_order.py $(N64_OBJCOPY) $(N64_OBJDUMP) 5000 $@
# ... and its two-tap de-emphasis on the RSP (src/audio/rsp/rsp_deemph.S, docs/AUDIO.md 9.5)
KOF_OPUS_RSP_O += $(BUILD_DIR)/src/audio/rsp/rsp_deemph.o
# ... and libdragon's libopus (the CELT decoder) with tools/patch_libopus.py's changes, also in place of its libopus.o:
# the same output bit for bit, less CPU (docs/AUDIO.md 9.5)
KOF_OPUS_LIB_O := $(BUILD_DIR)/src/audio/opuslib/libopus.o
$(BUILD_DIR)/src/audio/opuslib/libopus.c: $(LIBDRAGON_SRC)/src/audio/libopus.c $(wildcard $(LIBDRAGON_SRC)/src/audio/opus/*) tools/patch_libopus.py
	@mkdir -p $(dir $@)
	python3 tools/patch_libopus.py $(LIBDRAGON_SRC)/src/audio $(dir $@)
$(KOF_OPUS_LIB_O): $(BUILD_DIR)/src/audio/opuslib/libopus.c tools/patch_libopus.py tools/opus_text_order.py
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -ftrivial-auto-var-init=uninitialized -include malloc.h -c -o $@ $<
	python3 tools/opus_text_order.py $(N64_OBJCOPY) $(N64_OBJDUMP) 0 $@
ifeq ($(KOF_SOUND_EXACT),)
KOF98_ROMFS := $(BUILD_DIR)/kof98/romfs-prod
KOF98_SND_OBJS := $(BUILD_DIR)/src/audio/kof_audio.o $(BUILD_DIR)/src/audio/adpcma.o $(BUILD_DIR)/src/audio/snd_proto.o \
                  $(BUILD_DIR)/kof98/hwproto.o $(KOF_OPUS_RSP_O) $(KOF_OPUS_LIB_O)
else
KOF98_SND_OBJS := $(BUILD_DIR)/kof98/snd_cpu.o $(BUILD_DIR)/kof98/ym2610.o $(BUILD_DIR)/kof98/hwsnd.o \
                  $(if $(KOF_FM_RSP),$(BUILD_DIR)/src/audio/rsp/rsp_fmv.o $(BUILD_DIR)/src/audio/rsp/rsp_fmeng.o $(BUILD_DIR)/src/audio/rsp/rsp_mix.o)
endif
# The manifest of the romfs (ROM-derived, never in git; docs/BUILD.md): the MD5 of each file in
# $(BUILD_DIR)/kof98/romfs-prod.md5 and the KOFROMFS tag line (total MD5 and file count) in romfs.md5 inside the
# romfs, so that every cartridge built from it carries it. Its rule runs in every make that builds a cartridge from
# the romfs, after ovl.bin (the recompiled code's overlays, which this make links into the romfs) and before the
# romfs is copied or packed; the files are rewritten only if they change.
# `make romfs-check REF=<romfs dir or .md5 manifest>` lists the files that differ.
ifneq ($(KOF98_ROMFS),)
KOF98_ROMFS_TAG := $(KOF98_ROMFS)/romfs.md5
.PHONY: romfs-manifest
romfs-manifest: $(KOF98_ROMFS)/ovl.bin
	@python3 tools/romfs_manifest.py write $(KOF98_ROMFS) $(BUILD_DIR)/kof98/romfs-prod.md5
$(KOF98_ROMFS_TAG): romfs-manifest ;
endif
.PHONY: romfs-check
romfs-check:
	@test -n "$(REF)" || { echo "usage: make romfs-check REF=<romfs dir or .md5 manifest>"; exit 2; }
	python3 tools/romfs_manifest.py check $(KOF98_ROMFS) $(REF)
KOF98_OBJS := $(BUILD_DIR)/src/neogeo_logo.o $(BUILD_DIR)/src/logo_credit.o $(BUILD_DIR)/kof98/kof_main.o $(filter-out $(BUILD_DIR)/cpu/cpu_main.o,$(CPU_OBJS)) \
              $(filter-out $(BUILD_DIR)/src/main.o,$(OBJS)) $(KOF98_SND_OBJS)
$(BUILD_DIR)/kof98/snd_cpu.o: src/audio/snd_cpu.c src/audio/snd_cpu.h src/z80/z80_core.h src/z80/z80_rt.h $(SND_GEN)/kof98_z80.c $(SND_GEN)/sm1_z80.c
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -O2 -ftrivial-auto-var-init=uninitialized -Wno-error -Wno-unused-function -Wno-unused-label \
	  -Isrc/audio -Isrc/z80 '-DZ80_SYS_H="z80_rt.h"' '-DZ80_GEN="$(realpath $(SND_GEN))/kof98_z80.c"' \
	  '-DZ80_GEN_BIOS="$(realpath $(SND_GEN))/sm1_z80.c"' -c -o $@ $<
$(BUILD_DIR)/kof98/ym2610.o: src/audio/ym2610.c src/audio/ym2610.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -ftrivial-auto-var-init=uninitialized $(if $(YM2610_PROFILE),-DYM2610_PROFILE) $(if $(KOF_DIRTY_POISON),-DKOF_DIRTY_POISON) -c -o $@ $<
$(BUILD_DIR)/kof98/hwproto.o: tools/recomp/hwproto.c tools/recomp/hwz80.h src/audio/snd_proto.h src/neo/neo_sched.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -Wno-format -c -o $@ $<
$(BUILD_DIR)/kof98/hwsnd.o: tools/recomp/hwsnd.c tools/recomp/hwz80.h src/audio/snd_cpu.h src/neo/neo_sched.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -Wno-format -Isrc/audio -Isrc/z80 -c -o $@ $<
# The DIP switches of the game cartridges as the 68000 reads them at 0x300001 (active low; src/kof_main.c dsw_port):
# MAME 0.264's SW:7 (0x40) on, Free Play; the others off, as in the captures. The check build takes the capture's.
KOF_DSW ?= 0xbf
# The configuration variables reach the C code through one generated header, $(KOF_CONFIG_H) (tools/config_h.py,
# rewritten only when a value changes), given to each object with -include; -MMD puts it, and replay_pads.h, into the
# object's .d file, so a change of KOF_REPLAY, KOF_MAX_SKIP, KOF_DSW, GAME... rebuilds exactly the objects that use it.
KOF_CONFIG_H := $(BUILD_DIR)/config/kof_config.h
# KOF_REPLAY_ROM=1 (with KOF_REPLAY): the replay table in the romfs (replay.bin, tools/replay_pads.py REPLAY_BIN), not in RAM
# KOF_BENCH_WIN=A:B:C:D... (with KOF_REPLAY): per window frame times on the screen at the end (src/kof_main.c bench_win_frame)
# KOF_BENCH_DRAW=A:B:C:D... (measurement, with KOF_REPLAY; tools/pul_bench.sh): pictures only in the frames A-B, C-D...
# (src/kof_main.c pace), to reach a replay's windows sooner in ares
KOF_COMMA := ,
KOF_CFG_DEFS = $(GAME_DEFS) $(NAT_LIVE) $(if $(KOF_SOUND_EXACT),-DKOF_SOUND_EXACT) $(if $(KOF_FM_RSP),-DKOF_FM_RSP) $(if $(KOF_FM_CHECK),-DKOF_FM_CHECK) $(if $(KOF_DEBUG_ON),-DKOF_DEBUG_ON) $(if $(KOF_FULL_RATE),-DKOF_FULL_RATE) $(if $(KOF_MAX_SKIP),-DKOF_MAX_SKIP=$(KOF_MAX_SKIP)) $(if $(KOF_BENCH_AUTO),-DKOF_BENCH_AUTO=$(KOF_BENCH_AUTO)) $(if $(KOF_BENCH_FRAMES),-DKOF_BENCH_FRAMES=$(KOF_BENCH_FRAMES)) $(if $(KOF_PROF),-DKOF_PROF=$(KOF_PROF)) $(if $(KOF_PROF_LATE_US),-DKOF_PROF_LATE_US=$(KOF_PROF_LATE_US)u) $(if $(KOF_SLOW_US),-DKOF_SLOW_US=$(KOF_SLOW_US)u -DKOF_SLOW_DETAIL) $(if $(KOF_NO_PREFETCH),-DKOF_NO_PREFETCH) $(if $(KOF_RSP_MEASURE),-DKOF_RSP_MEASURE) $(if $(KOF_SND_RSP_MEASURE),-DKOF_SND_RSP_MEASURE) $(if $(KOF_CHECK_SKIP),-DKOF_CHECK_SKIP=$(KOF_CHECK_SKIP)) $(if $(NHW_PAGE_SIM),-DNHW_PAGE_SIM) $(if $(NHW_WSTAT),-DNHW_WSTAT) $(if $(KOF_COLOUR_STAT),-DKOF_COLOUR_STAT) $(if $(KOF_COLOUR_VERIFY),-DKOF_COLOUR_VERIFY)$(if $(KOF_COLOUR_PASS_IDS), -DCOLOUR_PASS_IDS=$(KOF_COLOUR_PASS_IDS)) $(if $(KOF_LIVE_STAT),-DKOF_LIVE_STAT) $(if $(KOF_PIC_CRC_ALL),-DKOF_PIC_CRC_ALL) $(if $(KOF_SND_CRC),-DKOF_SND_CRC) $(if $(KOF_WAITSTAT),-DKOF_WAITSTAT) $(if $(KOF_FRAME_LOG),-DKOF_FRAME_LOG) $(if $(KOF_BENCH_DRAW),-DKOF_BENCH_DRAW=$(subst :,$(KOF_COMMA),$(KOF_BENCH_DRAW))) $(if $(KOF_BENCH_WIN),-DKOF_BENCH_WIN=$(subst :,$(KOF_COMMA),$(KOF_BENCH_WIN)) '-DKOF_GIT_ID="$(shell git rev-parse --short=7 HEAD)$(shell git diff --quiet HEAD -- src tools Makefile || echo -dirty)"') $(if $(KOF_REPLAY),-DKOF_REPLAY) $(if $(KOF_REPLAY_HASH),-DKOF_REPLAY_HASH) $(if $(KOF_LATCH_LOG),-DKOF_LATCH_LOG=$(subst :,$(KOF_COMMA),$(KOF_LATCH_LOG))) $(if $(KOF_REPLAY_SAVE),-DKOF_REPLAY_SAVE) $(if $(KOF_PAD_LOG_MAX),-DKOF_PAD_LOG_MAX=$(KOF_PAD_LOG_MAX)) $(if $(KOF_COLOUR_ID_BASE),-DKOF_COLOUR_ID_BASE=$(KOF_COLOUR_ID_BASE)) $(if $(KOF_AUDIO_TRACE),-DKOF_AUDIO_TRACE) $(if $(KOF_DIAG),-DKOF_DIAG '-DKOF_GIT="$(KOF_GIT)"') -DKOF_DSW=$(KOF_DSW) $(if $(KOF_SLOW_US),-DNHW_FS_PROF) $(if $(KOF_END_FRAME),-DKOF_END_FRAME=$(KOF_END_FRAME)u) $(if $(KOF_BOOTSTAGE),-DKOF_BOOTSTAGE) $(if $(KOF_HALT_AT),-DKOF_HALT_AT=$(KOF_HALT_AT)) $(if $(KOF_HALT_RDP),-DKOF_HALT_RDP) $(if $(KOF_NO_AICLOCK),-DKOF_NO_AICLOCK) $(KOF_DIAG_NO)
# KOF_RESET_TEST=N (test): the RESET button's handler called at read_pads' N-th call, as its interrupt would
# (src/kof_reset.c; ares does not give the pre-NMI interrupt)
# KOF_ENERGY_ON=1 / =0 (test): the P1 measurement cartridge (no options screen) with Pulstar's energy bar on / off, the
# same code either way (its cost: the two runs of one window)
KOF_MAIN_FLAGS = -MMD -include $(KOF_CONFIG_H) $(if $(KOF_REPLAY),-I$(BUILD_DIR)/kof98) -I$(BUILD_DIR)/cpu -Isrc -Itools/recomp $(if $(KOF_ENERGY_ON),-DKOF_ENERGY_ON=$(KOF_ENERGY_ON)) $(if $(KOF_RESET_TEST),-DKOF_RESET_TEST=$(KOF_RESET_TEST))
# make KOF_REPLAY=ares.log: the native ROM takes that playtest's inputs (its KOF PAD lines) at their frames
# (tools/replay_pads.py), with KOF_REPLAY_HASH=1 a hash of the 68000's RAM every 600 frames; make KOF_PAD_LOG_MAX=n: the playtest logs its first n input changes (400), all of
# them for a replay; make KOF_COLOUR_STAT=1: why pictures go to the CPU colour pass (colour.h colour_stat);
# make KOF_COLOUR_ID_BASE=213 (checks): the colour ids from 213, so that the pictures use the RSP table's end
# romfs.md5 newer, so that the cartridge's filesystem is made again: on a copy of its own first, because the trees of
# tools/pul_tree.sh share the romfs with PUL_REF by hard links and touching the shared file would date PUL_REF's too
GAME_ROMFS_RETOUCH = f=$(BUILD_DIR)/$(GAME)/romfs/romfs.md5; cp -p $$f $$f.t && mv -f $$f.t $$f && touch $$f
ifneq ($(KOF_REPLAY),)
KOF_REPLAY_ERR := $(shell mkdir -p $(BUILD_DIR)/kof98; $(if $(KOF_REPLAY_ROM),REPLAY_BIN=$(BUILD_DIR)/$(GAME)/romfs/replay.bin) python3 tools/replay_pads.py $(KOF_REPLAY) $(BUILD_DIR)/kof98/replay_pads.h >&2 || echo failed)
ifneq ($(KOF_REPLAY_ERR),)
$(error tools/replay_pads.py $(KOF_REPLAY) failed: the replay table would be an older one)
endif
# Pulstar: the replay's power-on date in the romfs (calendar.bin), the capture's (KOF_EPOCH of its run.sh, as MAME and
# the host checks have it): without it the BIOS reads another date at boot and the 68000's cycles drift
# (tools/replay_calendar.py; kof98's romfs has its own, tools/build_kof98_romfs.py --calendar)
ifneq ($(filter pulstar turfmast,$(GAME)),)
KOF_REPLAY_CAL := $(shell mkdir -p $(BUILD_DIR)/$(GAME)/romfs; python3 tools/replay_calendar.py $(KOF_REPLAY) $(BUILD_DIR)/$(GAME)/romfs/calendar.bin >&2 || echo failed)
ifneq ($(KOF_REPLAY_CAL),)
$(error tools/replay_calendar.py $(KOF_REPLAY) failed)
endif
endif
else ifeq ($(GAME),pulstar)
# no replay (the release and the other builds): no fixed date, the N64's default; a replay build's calendar.bin goes,
# and romfs.md5 is touched so that the cartridge's filesystem is made again without it
$(shell [ -f $(BUILD_DIR)/$(GAME)/romfs/calendar.bin ] && rm -f $(BUILD_DIR)/$(GAME)/romfs/calendar.bin && { $(GAME_ROMFS_RETOUCH); })
endif
# Pulstar: replay.bin (KOF_REPLAY_ROM's table of inputs, 246 KB) only in a replay build that asks for it; any other
# (the release) drops a replay build's, as calendar.bin above: without KOF_REPLAY nothing reads it, but it went into
# the cartridge's filesystem (tools/pul_release.sh checks that filesystem's list of files)
ifneq ($(filter pulstar turfmast,$(GAME)),)
ifeq ($(and $(KOF_REPLAY),$(KOF_REPLAY_ROM)),)
$(shell [ -f $(BUILD_DIR)/$(GAME)/romfs/replay.bin ] && rm -f $(BUILD_DIR)/$(GAME)/romfs/replay.bin && { $(GAME_ROMFS_RETOUCH); })
endif
endif
# Pulstar: sram0.bin, the backup RAM MAME 0.264 is left with by a boot of this ROM with no nvram (chain_boot; the
# init_sram.bin chain_warm starts from): what the soft DIP screen's changes go on when the FlashRAM holds none
# (src/kof_options.c)
ifneq ($(filter pulstar turfmast,$(GAME)),)
$(if $(wildcard $(BUILD_DIR)/cap/chain_warm/init_sram.bin),,$(if $(P1_PLAY),$(warning no build/cap/chain_warm/init_sram.bin: the options screen could not change a value (tools/turf_sram.py))))
$(shell s=$(BUILD_DIR)/cap/chain_warm/init_sram.bin; d=$(BUILD_DIR)/$(GAME)/romfs/sram0.bin; [ -f $$s ] && [ -d $(BUILD_DIR)/$(GAME)/romfs ] && ! cmp -s $$s $$d && rm -f $$d && cp $$s $$d && chmod 644 $$d && { $(GAME_ROMFS_RETOUCH); })
endif
$(BUILD_DIR)/src/colour.o: CFLAGS = $(N64_CFLAGS) -MMD $(if $(KOF_COLOUR_STAT),-DKOF_COLOUR_STAT) $(if $(KOF_COLOUR_ID_BASE),-DKOF_COLOUR_ID_BASE=$(KOF_COLOUR_ID_BASE))
$(BUILD_DIR)/src/colour.o: $(KOF_FLAGS_STAMP)
# make KOF_RSP_LOST_TEST=N (test): at the logo's frame N, the state a lost RSP wakeup leaves, then a wait that does not
# flush (src/neogeo_logo.c); KOF_NO_KICK=1: without the watch that wakes it (src/logo_credit.c), the 200 ms timeout
$(BUILD_DIR)/src/neogeo_logo.o $(BUILD_DIR)/src/logo_credit.o: $(KOF_FLAGS_STAMP)
$(BUILD_DIR)/src/neogeo_logo.o: CFLAGS += $(if $(KOF_RSP_LOST_TEST),-DKOF_RSP_LOST_TEST=$(KOF_RSP_LOST_TEST))
$(BUILD_DIR)/src/logo_credit.o: CFLAGS += $(if $(KOF_NO_KICK),-DKOF_NO_KICK)
# KOF_SAVE_CUT=k (test): the options screen's save stops after the journal's k-th op (src/kof_save.c)
$(BUILD_DIR)/src/kof_save.o: $(KOF_FLAGS_STAMP)
# KOF_SAVE_HASH=1 (or any KOF_REPLAY build): "KOF SAVE request" with the copy's fnv1a, to match the next power-on's
$(BUILD_DIR)/src/kof_save.o: CFLAGS += $(if $(KOF_SAVE_CUT),-DKOF_SAVE_CUT=$(KOF_SAVE_CUT)) $(if $(KOF_SAVE_HASH),-DKOF_SAVE_HASH) $(if $(KOF_REPLAY),-DKOF_REPLAY)
# the diagnostic build (KOF_DIAG=1, src/diag/diag.h, docs/DIAG_N64.md): kof_debug.c calls src/diag/diag.c; both take
# the configuration header (KOF_DIAG, KOF_GIT: the commit, "-dirty" with local changes)
KOF_GIT := $(shell git rev-parse --short HEAD 2>/dev/null)$(shell git diff --quiet HEAD 2>/dev/null || echo -dirty)
$(BUILD_DIR)/src/kof_debug.o: CFLAGS = $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H)
# src/lspc_win.c: kof_main.c's live band sinks (NHW_LIVE), in .text.0hot
$(BUILD_DIR)/src/lspc_win.o: CFLAGS = $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H)
# KOF_LIVE_STAT=1: src/lspc.c's simple-sprite counters (lspc_simple, docs/RENDER_PULSTAR.md step 1)
ifneq ($(KOF_COLOUR_PASS_IDS),)
$(BUILD_DIR)/src/colour.o: CFLAGS = $(N64_CFLAGS) -MMD -DCOLOUR_PASS_IDS=$(KOF_COLOUR_PASS_IDS)
endif
ifneq ($(KOF_RECTS_JOBS),)
$(BUILD_DIR)/src/rdp_lspc.o: CFLAGS = $(N64_CFLAGS) -MMD -DKOF_RECTS_JOBS=$(KOF_RECTS_JOBS) $(if $(KOF_REUSE_STAT),-DKOF_REUSE_STAT)
$(BUILD_DIR)/src/rdp_lspc.o: $(BUILD_DIR)/config/rects_jobs.$(KOF_RECTS_JOBS)
$(BUILD_DIR)/config/rects_jobs.$(KOF_RECTS_JOBS):
	@mkdir -p $(dir $@); rm -f $(BUILD_DIR)/config/rects_jobs.*; touch $@
endif
ifneq ($(KOF_LIVE_STAT),)
$(BUILD_DIR)/src/lspc.o: CFLAGS = $(N64_CFLAGS) -MMD -DKOF_LIVE_STAT
endif
# KOF_FUSED_CHECK=1: src/lspc.c's item_job both ways (its records, and the job then rdp_lspc_job), compared (KOF FCHK lines)
ifneq ($(KOF_FUSED_CHECK),)
$(BUILD_DIR)/src/lspc.o: CFLAGS += -DLSPC_FUSED_CHECK
endif
# KOF_REUSE_STAT=1: src/lspc.c's tile-list reuse counters (lspc_rs, docs/RSP_ITEMS.md; kof_main.c's KOF RS lines)
ifneq ($(KOF_REUSE_STAT),)
$(BUILD_DIR)/src/lspc.o: CFLAGS = $(N64_CFLAGS) -MMD $(if $(KOF_LIVE_STAT),-DKOF_LIVE_STAT) -DKOF_REUSE_STAT
KOF_CFG_DEFS += -DKOF_REUSE_STAT
endif
# KOF_PRE_CHECK=1: the check build of src/lspc.c's kept SCB3 parse and sprite counts (LSPC_PRE_CHECK: worked out
# again and compared at each build that takes them; kof_main.c's KOF PRE lines)
ifneq ($(KOF_PRE_CHECK),)
$(BUILD_DIR)/src/lspc.o: CFLAGS += -DLSPC_PRE_CHECK
KOF_CFG_DEFS += -DKOF_PRE_CHECK
endif
# make KOF_DIRTY_POISON=1 (check build, lane B 20): garbage in each line made dirty ahead of the stores that write it
# whole (every CACHE 0x0D that is not tclear's: lspc.c items[] and chain_items, colour.c's palette words, spr_cache.c's
# slots, ym2610.c), so that a read before them would show in the pictures or the sound
ifneq ($(KOF_DIRTY_POISON),)
$(BUILD_DIR)/src/lspc.o $(BUILD_DIR)/src/colour.o $(BUILD_DIR)/src/spr_cache.o: CFLAGS += -DKOF_DIRTY_POISON
endif
$(BUILD_DIR)/src/lspc.o $(BUILD_DIR)/src/colour.o $(BUILD_DIR)/src/spr_cache.o $(BUILD_DIR)/kof98/ym2610.o: $(BUILD_DIR)/config/poison.$(if $(KOF_DIRTY_POISON),1,0)
$(BUILD_DIR)/config/poison.$(if $(KOF_DIRTY_POISON),1,0):
	@mkdir -p $(dir $@); rm -f $(BUILD_DIR)/config/poison.*; touch $@
$(BUILD_DIR)/src/lspc.o: $(BUILD_DIR)/config/pre_check.$(if $(KOF_PRE_CHECK),1,0)
$(BUILD_DIR)/config/pre_check.$(if $(KOF_PRE_CHECK),1,0):
	@mkdir -p $(dir $@); rm -f $(BUILD_DIR)/config/pre_check.*; touch $@
$(BUILD_DIR)/src/kof_debug.o: $(KOF_FLAGS_STAMP) $(KOF_GIT_STAMP)
$(BUILD_DIR)/src/kof_debug.o: CFLAGS += '-DKOF_PANEL_GIT="$(KOF_PANEL_GIT)"'
$(BUILD_DIR)/src/diag/diag.o: CFLAGS = $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H)
$(BUILD_DIR)/src/diag/diag.o: $(KOF_FLAGS_STAMP)
# the console bisection (docs/DIAG_N64.md "Etapas de arranque"): make KOF_BOOTSTAGE=1 (the boot stage on the screen,
# src/diag/bootstage.c), KOF_DIAG_NO="-DDIAG_NO_RSP -DDIAG_NO_SD -DDIAG_NO_DP" (the diagnostic without its sampling
# timer, its SD card, its DP interrupt), KOF_HALT_AT=0xNN (stop for good at that stage, the incremental battery;
# KOF_HALT_RDP=1: with one RDP fill first), KOF_NO_AICLOCK=1 (the AI's rate left at libdragon's, src/audio/ai_clock.c)
$(BUILD_DIR)/src/audio/ai_clock.o: CFLAGS = $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H)
$(BUILD_DIR)/src/diag/bootstage.o: CFLAGS = $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H)
$(BUILD_DIR)/src/diag/bootstage.o: $(KOF_FLAGS_STAMP)
$(BUILD_DIR)/src/audio/ai_clock.o: $(KOF_FLAGS_STAMP)
$(BUILD_DIR)/kof98/kof_main.o: src/kof_main.c src/neo/neo_hw.h tools/recomp/m68k_rt.h $(BUILD_DIR)/cpu/ovl_cfg.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -c -o $@ $<
$(BUILD_DIR)/kof98/kof_main_check.o: src/kof_main.c src/neo/neo_hw.h tools/recomp/m68k_rt.h $(BUILD_DIR)/cpu/ovl_cfg.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_CHECK -c -o $@ $<
-include $(BUILD_DIR)/kof98/kof_main.d $(BUILD_DIR)/kof98/kof_main_check.d
# kof98-native.z64 (KOF_NATIVE, docs/PLAN_NATIVO.md N1/N2): kof_main.c on src/native/nhw.c with lane A's native
# kof98 code (KOF98_NATIVE_OBJS: kof98_native_reset and what it calls) in place of the recompiled code, neo_hw.c and
# the overlays; production sound (WAV64). The romfs is KOF98_ROMFS's (p.blk, bios.bin, calendar.bin, video, audio).
# With build/native/ovl (tools/native68k.py --hot build/native/hot.txt --ovl-dir build/native/ovl; the hot list from
# tools/native_hot.sh) the functions out of the hot list stay in the cartridge (docs/CPU.md 10, "Superposiciones"):
# main.c holds the resident ones, each group ovl_NNN.c is linked at its window (tools/link_cpu_overlays.py, the
# windows' count from groups.txt) into the romfs's novl.bin; the romfs is KOF98_ROMFS's plus novl.bin (kof_main.c
# still reads the recompiler's ovl.bin with KOF_NATIVE).
NAT_OVL_DIR := $(BUILD_DIR)/native/ovl
NAT_OVL_SRCS := $(sort $(wildcard $(NAT_OVL_DIR)/ovl_*.c))
NAT_OVL_OBJS := $(patsubst $(NAT_OVL_DIR)/%.c,$(NAT_OVL_DIR)/obj/%.o,$(NAT_OVL_SRCS))
NAT_ROMFS := $(BUILD_DIR)/kof98/romfs-native
# diagnostic builds of the native glue: make NAT_ZPROF=from,to (src/native/nat_nhw.c, a sampling profile of NEO frames
# [from, to) as KOF ZPROF lines; NAT_ZPROF_SHIFT=6 for 64-byte buckets)
# novl.bin's format (below, NAT_OVL_PACK): 1, LZ4 (long bench with NAT_BACK's profile: 762 ms of loads, 1252 with
# aPLib; docs/CPU.md 10)
NAT_OVL_LEVEL ?= 1
NAT_DIAG = $(NAT_LIVE) $(if $(NAT_ZPROF),-DNAT_ZPROF=$(NAT_ZPROF))$(if $(NAT_ZPROF_SHIFT), -DNAT_ZPROF_SHIFT=$(NAT_ZPROF_SHIFT))$(if $(filter-out 2,$(NAT_OVL_LEVEL)), -DNAT_OVL_LEVEL=$(NAT_OVL_LEVEL))
$(shell python3 tools/config_h.py $(KOF_CONFIG_H) $(KOF_CFG_DEFS))
# (the stamp also holds the P1 cartridge's own flags: p1_n64.o and kof_main_p1.o take them, and a p1_n64.o left with
# the sampler's timer made every later measurement about 50 % slower; docs/P1_SIN_MAQUINA.md P6)
KOF_STAMP_TEXT = $(KOF_MAIN_FLAGS) | P1 $(P1_PLAY) $(P1_ZPROF) $(P1_ZPROF_MIN) $(P1_ZPROF_CB) $(P1_ZPROF_SH) $(P1_HASH) $(TF_WATCH) $(TF_HOLD) $(KOF_SAVE_HASH) $(KOF_STACKTEST) $(KOF_CRASH_TEST) $(KOF_HWSTRESS) | $(KOF_RSP_LOST_TEST) $(KOF_NO_KICK) $(KOF_SAVE_CUT) $(KOF_RESET_TEST)
$(shell mkdir -p $(BUILD_DIR)/kof98; echo '$(KOF_STAMP_TEXT)' | cmp -s - $(KOF_FLAGS_STAMP) || echo '$(KOF_STAMP_TEXT)' > $(KOF_FLAGS_STAMP))
$(shell mkdir -p $(BUILD_DIR)/native; echo '$(NAT_OPT) $(NAT_DIAG) $(RECOMP_OPT) $(NAT_GREG_CFLAGS)' | cmp -s - $(NAT_FLAGS_STAMP) || echo '$(NAT_OPT) $(NAT_DIAG) $(RECOMP_OPT) $(NAT_GREG_CFLAGS)' > $(NAT_FLAGS_STAMP))
ifneq ($(NAT_OVL_SRCS),)
KOF98_NATIVE_OBJS ?= $(BUILD_DIR)/native/nat_nhw_ovl_n64.o $(NAT_OVL_DIR)/obj/main.o
endif
KOF98_NATIVE_OBJS ?= $(BUILD_DIR)/native/nat_nhw_n64.o $(BUILD_DIR)/native/kof98_native_nhw_n64.o
NAT_OVL_CC = $(N64_CC) $(N64_CFLAGS) $(NAT_GREG_CFLAGS) -w -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -Itools/recomp -Isrc
$(NAT_OVL_DIR)/obj/main.o: $(NAT_OVL_DIR)/main.c tools/recomp/m68k_rt.h tools/recomp/native_rt.h tools/recomp/nat_hand.h $(wildcard tools/recomp/nat_hand_$(GAME).h) tools/recomp/m68k_interp.h src/native/nhw.h $(NAT_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(NAT_OVL_CC) $(NAT_OPT) -c -o $@ $<
$(NAT_OVL_DIR)/obj/%.o: $(NAT_OVL_DIR)/%.c tools/recomp/m68k_rt.h tools/recomp/native_rt.h src/native/nhw.h $(NAT_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(NAT_OVL_CC) $(RECOMP_OPT) -G0 -c -o $@ $<
# no direct call from a group to another function or the runtime's calls (native_rt.h: only through the trampolines)
# windows of NAT_OVL_WINDOW_BYTES: a bigger group (a big cold function alone) spans several
NAT_OVL_WINDOW_BYTES ?= 8192
# novl.bin as ovl.bin: each group compressed on its own with libdragon's level NAT_OVL_LEVEL (tools/asset_blocks.c ovl;
# decoded in its windows behind the PI DMA, src/native/nat_nhw.c nat_ovl_fetch): 2 aPLib ('KOVZ'), 1 LZ4
# ('KOV1', the default), 0 every group as it is ('KOV0', a plain PI DMA). nat_nhw.c is built for the same level (NAT_DIAG)
NAT_OVL_PACK = $(BUILD_DIR)/host/asset_blocks ovl $@ $(NAT_OVL_LEVEL) $@
NAT_OVL_LINK = python3 tools/link_cpu_overlays.py --prefix NAT_OVL --sym nat_ovl_windows --cfg $(NAT_OVL_DIR)/nat_ovl_cfg.h \
  --window-bytes $(NAT_OVL_WINDOW_BYTES) --no-call 'nf_[0-9A-F]{6}|nat_call_pc|nat_continue'
$(NAT_OVL_DIR)/nat_ovl_cfg.h: $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py
	$(NAT_OVL_LINK) cfg $@ $$(awk 'BEGIN{n=0} $$2+1>n{n=$$2+1} END{print n}' $(NAT_OVL_DIR)/groups.txt) @$(NAT_OVL_DIR)/ovl.externs $(NAT_OVL_OBJS)
$(NAT_OVL_DIR)/ovl.externs: $(NAT_OVL_DIR)/nat_ovl_cfg.h
	@test -f $@
$(BUILD_DIR)/native/nat_nhw_ovl_n64.o: src/native/nat_nhw.c src/native/nhw.h src/neo/neo_hw.h tools/recomp/m68k_rt.h $(NAT_OVL_DIR)/nat_ovl_cfg.h $(NAT_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DRECOMP_IRQCHECK -DNAT_OVL $(NAT_DIAG) -I$(NAT_OVL_DIR) -Isrc -Itools/recomp -c -o $@ $<
# (the recompiler's ovl.bin stays out: kof_main.c with KOF_NATIVE does not read it)
NAT_ROMFS_FILES = $(sort $(filter-out %/ovl.bin,$(wildcard $(KOF98_ROMFS)/*)) $(KOF98_ROMFS_TAG))
$(NAT_ROMFS)/novl.bin: $(BUILD_DIR)/kof98-native.elf $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(NAT_ROMFS_FILES) $(BUILD_DIR)/host/asset_blocks
	@mkdir -p $(dir $@)
	cp -rlf $(NAT_ROMFS_FILES) $(NAT_ROMFS)/
	$(NAT_OVL_LINK) link $< $(NAT_OVL_DIR)/groups.txt $@ $(NAT_OVL_OBJS)
	$(NAT_OVL_PACK)
# the same generated code with nhw.h's inline hot writes (native_rt.h NAT_NHW)
$(BUILD_DIR)/native/kof98_native_nhw_n64.o: $(BUILD_DIR)/native/kof98_native.c tools/recomp/m68k_rt.h tools/recomp/native_rt.h tools/recomp/nat_hand.h tools/recomp/m68k_interp.h src/native/nhw.h $(NAT_FLAGS_STAMP)
	$(N64_CC) $(N64_CFLAGS) $(NAT_OPT) $(NAT_GREG_CFLAGS) -w -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -Itools/recomp -Isrc -c -o $@ $<
$(BUILD_DIR)/native/nat_nhw_n64.o: src/native/nat_nhw.c src/native/nhw.h src/neo/neo_hw.h tools/recomp/m68k_rt.h $(NAT_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DRECOMP_IRQCHECK $(NAT_DIAG) -Isrc -Itools/recomp -c -o $@ $<
# the BIOS's first picture's sprite blocks (src/kof_main.c KOF_BOOT_BLOCKS, src/spr_cache.c spr_cache_hold): from the
# ROM in the build (tools/boot_blocks.sh), out of git, with this md5
BOOT_BLOCKS_MD5 := 1b64878fac45ab6361e24f808ff3fa97
$(BUILD_DIR)/native/boot_blocks.h: tools/boot_blocks.sh tools/boot_blocks.c tools/recomp/nathost.c src/lspc.c $(BUILD_DIR)/native/kof98_native.c
	sh tools/boot_blocks.sh $@ $(BOOT_BLOCKS_MD5)
$(BUILD_DIR)/kof98/kof_main_native.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(BUILD_DIR)/native/boot_blocks.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -DKOF_BOOT_BLOCKS -I$(BUILD_DIR)/native -c -o $@ $<
$(BUILD_DIR)/kof98/nhw.o: src/native/nhw.c src/native/nhw.h src/neo/neo_hw.h src/neo/neo_sched.h src/neo/upd4990a.h src/audio/snd_proto.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H) -Isrc -c -o $@ $<
KOF98_NATIVE_ALL := $(BUILD_DIR)/src/neogeo_logo.o $(BUILD_DIR)/src/logo_credit.o $(BUILD_DIR)/src/kof_save.o $(BUILD_DIR)/src/kof_options.o $(BUILD_DIR)/kof98/kof_main_native.o $(BUILD_DIR)/kof98/nhw.o \
                    $(BUILD_DIR)/cpu/neo_sched.o $(BUILD_DIR)/cpu/upd4990a.o $(BUILD_DIR)/cpu/irqpoints.o $(filter-out $(BUILD_DIR)/src/main.o,$(OBJS)) \
                    $(BUILD_DIR)/src/audio/kof_audio.o $(BUILD_DIR)/src/audio/adpcma.o $(BUILD_DIR)/src/audio/snd_proto.o $(KOF_OPUS_RSP_O) \
                    $(KOF_OPUS_LIB_O) $(KOF98_NATIVE_OBJS)
# the sound's memory, all taken at boot (src/audio/kof_audio.c, "Memory"): its files, Opus decoder and VADPCM
# buffers, and the check that it allocates nothing while playing
KOF_AUDIO_WRAPS = --wrap=must_open --wrap=close --wrap=wav64_opus_init --wrap=wav64_opus_close --wrap=wav64_vadpcm_init \
  --wrap=wav64_vadpcm_close --wrap=_malloc_r --wrap=_calloc_r --wrap=_realloc_r --wrap=_memalign_r --wrap=samplebuffer_close
$(BUILD_DIR)/kof98-native.elf: LDFLAGS += --wrap=rspq_highpri_sync $(KOF_AUDIO_WRAPS) $(if $(KOF_SLOW_US),--wrap=nat_ovl_fetch)
# the order of .text: build/native/hot_layout.ld when it is there (tools/icache_layout.sh, for the I-cache from line
# traces of the bench and of a playtest's replay; before it tools/hot_layout.py, from a NAT_ZPROF profile of the
# bench; see docs/CPU.md), NAT_LAYOUT= to link without it
NAT_LAYOUT ?= $(wildcard $(BUILD_DIR)/native/hot_layout.ld)
$(BUILD_DIR)/kof98-native.elf: LDFLAGS += $(if $(NAT_LAYOUT),--section-ordering-file=$(NAT_LAYOUT))
$(BUILD_DIR)/kof98-native.elf: $(NAT_LAYOUT)
# (and the overlay-load log's, so that its run places the code as the bench does)
$(BUILD_DIR)/kof98-native-ovllog.elf: LDFLAGS += $(if $(NAT_LAYOUT),--section-ordering-file=$(NAT_LAYOUT))
$(BUILD_DIR)/kof98-native-ovllog.elf: $(NAT_LAYOUT)
$(BUILD_DIR)/kof98-native.elf: $(KOF98_NATIVE_ALL) $(if $(NAT_OVL_SRCS),$(NAT_OVL_DIR)/ovl.externs)
ifneq ($(NAT_OVL_SRCS),)
$(BUILD_DIR)/kof98-native.dfs: N64_MKDFS_ROOT := $(NAT_ROMFS)
$(BUILD_DIR)/kof98-native.dfs: $(wildcard $(BUILD_DIR)/kof98/romfs-prod/*) $(KOF98_ROMFS_TAG) $(NAT_ROMFS)/novl.bin
else
$(BUILD_DIR)/kof98-native.dfs: N64_MKDFS_ROOT := $(BUILD_DIR)/kof98/romfs-prod
$(BUILD_DIR)/kof98-native.dfs: $(wildcard $(BUILD_DIR)/kof98/romfs-prod/*) $(KOF98_ROMFS_TAG)
endif
kof98-native.z64: N64_ROM_TITLE = "KOF98 ARKRETRO"
kof98-native.z64: $(BUILD_DIR)/kof98-native.dfs
# The delivery ROM (docs/AUDIO.md 9.7, to fit 64 MiB with every song): no .sym in the rompak (1.09 MB; libdragon's
# backtrace then prints bare addresses, build/kof98-native.elf.sym and the ELF stay on disk). KOF_ROM_SYMBOLS=1 keeps
# it, as n64.mk's %.z64 does; the debug variants (kof98-native-check, -ovllog) keep their own rule and their symbols.
# The ELF stays at n64.mk's level 1: at level 2, n64elfcompress loads the compressed segment at 0x800c0a28, inside
# the output it decompresses to (0x80000400..0x802866b8), and ares halts at the PIF's 5 s boot timeout.
ifeq ($(KOF_ROM_SYMBOLS),)
kof98-native.z64: $(BUILD_DIR)/kof98-native.elf $(BUILD_DIR)/kof98-native.dfs
	@echo "    [Z64] $@ (without .sym)"
	@if [ -n "$(NAT_LAYOUT)" ] && grep -q icache_layout.py $(NAT_LAYOUT); then python3 tools/icache_layout.py check $(BUILD_DIR)/kof98-native.map $(NAT_LAYOUT); fi
	cp $< $<.stripped
	$(N64_STRIP) -s $<.stripped
	$(N64_ELFCOMPRESS) -o $(dir $<) -c $(N64_ROM_ELFCOMPRESS) $<.stripped
	@rm -f $@
	$(N64_TOOL) $(N64_TOOLFLAGS) --toc --output $@ --align 256 $<.stripped --align 16 $(BUILD_DIR)/kof98-native.dfs
	$(N64_ED64ROMCONFIG) --savetype flashram $@
	if [ ! -z "$(strip $(N64_ED64ROMCONFIGFLAGS))" ]; then $(N64_ED64ROMCONFIG) $(N64_ED64ROMCONFIGFLAGS) $@; fi
	@python3 tools/romfs_manifest.py rom $@
endif
# kof98-native-release: the delivery ROM in one make (docs/AUDIO.md 9.7). The production romfs with every song
# (tools/kof98_prod_romfs.py --music all: build/kof98/romfs from tools/build_kof98_romfs.py, filesystem/audio, and the
# 49 Opus songs of KOF_MUSIC_DIR from tools/pack_music.py), the native romfs filled again from it (novl.bin rebuilt:
# a bench build may have left songs out), then kof98-native.z64 without .sym and without bench or debug variables.
# The music: mono, 16 kHz in 384-sample frames, 16 kbit/s, without spreading (user's decision for real hardware,
# docs/AUDIO.md 9.9): tools/pack_music.py --output build/audio/opus16m --rate 16000 --opus-rate 16000 --opus-frame 384
# --bitrate 16000 --mono --spread-none (audioconv64 from tools/build_audioconv64.sh)
KOF_MUSIC_DIR ?= $(BUILD_DIR)/audio/opus16m
# The native code's profile and layout come from runs of the ROM, so never in git: the release stops unless they are
# the ones of the tree's generator (hot.txt and ovl_prof.txt from HOT=1 tools/gen_native.sh, which also makes
# build/native/ovl again, groups.txt with 32 windows; hot_layout.ld and the I-cache and D-cache traces it comes from
# (tools/icache_layout.sh); docs/CPU.md 10). An I-cache layout is the one of the exact code it was made from: the ROM's
# rule above stops (tools/icache_layout.py check) when a section it places has another size in the link map
NAT_PROFILE_MD5 := $(BUILD_DIR)/native/hot.txt:b66754af13df7f2f8ec00658e2fc92f3 \
  $(BUILD_DIR)/native/ovl_prof.txt:11d65d6858a926e64d50835a43f60edc \
  $(BUILD_DIR)/native/ovl/groups.txt:df52ecacc8d2d9aac308bc0a8cc7bb0c \
  $(BUILD_DIR)/native/hot_layout.ld:27bc913de781b3adeae1ef26a9ee2596 \
  $(BUILD_DIR)/native/icache/bench_11220.itr:9276a1b8e74d095f2d544a49b1965b2c \
  $(BUILD_DIR)/native/icache/replay_4260.itr:7a2f57b9d74c8c76231240f1f40c2a56 \
  $(BUILD_DIR)/native/icache/replay_5160.itr:16b3e9be11acbdc5671d2058594e8f7f \
  $(BUILD_DIR)/native/icache/dbench_11220.dtr:ae5d499cb80036eb15d1b94da1cfa6c1 \
  $(BUILD_DIR)/native/icache/dreplay_4260.dtr:7e52dbd2acd4bbabc7ef8a3928f7e24c \
  $(BUILD_DIR)/native/icache/dreplay_5160.dtr:1ad7f50038e1f448d47f60dcfcd8b1c1
.PHONY: nat-profile-check kof98-native-release
nat-profile-check:
	@for e in $(NAT_PROFILE_MD5); do f=$${e%%:*}; m=; [ -f $$f ] && m=$$(md5sum < $$f | cut -d' ' -f1); [ "$$m" = "$${e##*:}" ] || \
	  { echo "$$f: not the tree's (Makefile NAT_PROFILE_MD5): HOT=1 tools/gen_native.sh (hot_layout.ld and build/native/icache: tools/icache_layout.sh)"; exit 1; }; done
kof98-native-release: nat-profile-check
	@test -d $(BUILD_DIR)/kof98/romfs || { echo "missing $(BUILD_DIR)/kof98/romfs (tools/build_kof98_romfs.py)"; exit 1; }
	@test -d $(KOF_MUSIC_DIR) || { echo "missing $(KOF_MUSIC_DIR) (tools/pack_music.py)"; exit 1; }
	python3 tools/kof98_prod_romfs.py $(BUILD_DIR)/kof98/romfs filesystem/audio $(KOF98_ROMFS) --music all --music-dir $(KOF_MUSIC_DIR)
	rm -f $(BUILD_DIR)/kof98-native.dfs $(NAT_ROMFS)/novl.bin $(BUILD_DIR)/src/audio/kof_audio.o
	$(MAKE) kof98-native.z64 KOF_ROM_SYMBOLS= KOF_BENCH_AUTO= KOF_BENCH_FRAMES= KOF_AUDIO_PROF= KOF_PROF= KOF_FULL_RATE= KOF_MAX_SKIP=1
	@ls -l kof98-native.z64; md5sum kof98-native.z64; python3 tools/romfs_manifest.py rom kof98-native.z64
# kof98-native-check.z64 (KOF_NATIVE with KOF_CHECK, docs/INTEGRATION.md 1.6): kof98-native.z64 checked against the MAME
# capture build/cap/$(KOF_CHECK_CAP) (chain_live, chain_play, chain_kyo_iori, or any power-on capture with its pictures):
# the cycle count and the work RAM at every interrupt, the pictures, every outside-world read and sound command, with
# the capture's controls (src/kof_main.c ncheck_*). Its romfs: the production native one (romfs-prod without ovl.bin)
# plus tools/build_native_check_romfs.py's files and its own novl.bin. KOF_END_FRAME=N ends it earlier.
KOF_CHECK_CAP ?= chain_live
NCHECK_ROMFS := $(BUILD_DIR)/kof98/romfs-ncheck
NCHECK_STAMP := $(BUILD_DIR)/kof98/ncheck.cfg
# KOF_CHECK_PICTURES=FILE: a pictures.bin (tools/mame/capture_pictures.lua) of the same inputs, every picture of
# it checked too. The capture, the end frame, KOF_CHECK_PICTURES and KOF_OVLLOG=1 (each overlay load logged, src/native/nat_ovl_log.c, as
# kof98-native-ovllog.z64): a change rebuilds the romfs, kof_main and the cartridge
$(shell mkdir -p $(BUILD_DIR)/kof98; echo '$(KOF_CHECK_CAP) $(KOF_END_FRAME) $(KOF_OVLLOG) $(KOF_CHECK_PICTURES)' | cmp -s - $(NCHECK_STAMP) || echo '$(KOF_CHECK_CAP) $(KOF_END_FRAME) $(KOF_OVLLOG) $(KOF_CHECK_PICTURES)' > $(NCHECK_STAMP))
$(BUILD_DIR)/kof98/kof_main_ncheck.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(NCHECK_STAMP) $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -DKOF_CHECK -c -o $@ $<
-include $(BUILD_DIR)/kof98/kof_main_ncheck.d
$(BUILD_DIR)/kof98-native-check.elf: LDFLAGS += --wrap=rspq_highpri_sync $(KOF_AUDIO_WRAPS) $(if $(KOF_OVLLOG),--wrap=nat_ovl_fetch)
$(BUILD_DIR)/kof98-native-check.elf: $(filter-out $(BUILD_DIR)/kof98/kof_main_native.o,$(KOF98_NATIVE_ALL)) $(BUILD_DIR)/kof98/kof_main_ncheck.o $(if $(NAT_OVL_SRCS),$(NAT_OVL_DIR)/ovl.externs) $(if $(KOF_OVLLOG),$(BUILD_DIR)/native/nat_ovl_log.o)
$(NCHECK_ROMFS)/irq.bin: tools/build_native_check_romfs.py $(NCHECK_STAMP) $(wildcard $(BUILD_DIR)/kof98/romfs-prod/*) $(KOF98_ROMFS_TAG)
	@mkdir -p $(dir $@)
	cp -rlf $(sort $(filter-out %/ovl.bin %/calendar.bin,$(wildcard $(BUILD_DIR)/kof98/romfs-prod/*)) $(KOF98_ROMFS_TAG)) $(NCHECK_ROMFS)/
	python3 tools/build_native_check_romfs.py build/cap/$(KOF_CHECK_CAP) $(NCHECK_ROMFS) $(KOF_CHECK_PICTURES)
$(NCHECK_ROMFS)/novl.bin: $(BUILD_DIR)/kof98-native-check.elf $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(NCHECK_ROMFS)/irq.bin $(BUILD_DIR)/host/asset_blocks
	$(NAT_OVL_LINK) link $< $(NAT_OVL_DIR)/groups.txt $@ $(NAT_OVL_OBJS)
	$(NAT_OVL_PACK)
$(BUILD_DIR)/kof98-native-check.dfs: N64_MKDFS_ROOT := $(NCHECK_ROMFS)
$(BUILD_DIR)/kof98-native-check.dfs: $(NCHECK_ROMFS)/irq.bin $(if $(NAT_OVL_SRCS),$(NCHECK_ROMFS)/novl.bin)
kof98-native-check.z64: N64_ROM_TITLE = "KOF98NCHECK"
# The smoke test of the native code on the N64 (before every push of generated-code or runtime changes; the full
# checks are the four captures of docs/INTEGRATION.md 1.6.1): chain_playv to frame 2700 in ares on Xvfb display
# NAT_ARES_DISPLAY, failing on any difference from the capture (tools/ares_live_ok.py). It is what caught the
# GREGS regression of 3831ab3 (NAT_GREG_CFLAGS above), which the host checks cannot see: there g_* are globals.
NAT_ARES_DISPLAY ?= 91
.PHONY: test-native-ares
test-native-ares:
	$(MAKE) kof98-native-check.z64 KOF_CHECK_CAP=chain_playv KOF_END_FRAME=2700
	python3 tools/test_kof98_ares.py --rom kof98-native-check.z64 --display $(NAT_ARES_DISPLAY) --timeout 2900 --capture build/cap/chain_playv
	python3 tools/ares_live_ok.py build/ares-kof98/ares.log
kof98-native-check.z64: $(BUILD_DIR)/kof98-native-check.dfs
# kof98-native-ovllog.z64 (lane B, for lane A's overlay placement): kof98-native.z64 with a line per overlay load
# (src/native/nat_ovl_log.c through --wrap=nat_ovl_fetch: the interrupt, group, window, evicted groups and the 68000's
# PC, stack top and nat_ret) and every KOF PAD line; tools/ovllog_report.py sums them per interrupt and per group.
OVLLOG_ROMFS := $(BUILD_DIR)/kof98/romfs-novllog
$(BUILD_DIR)/kof98/kof_main_ovllog.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -DKOF_PAD_LOG_MAX=1000000 -c -o $@ $<
$(BUILD_DIR)/native/nat_ovl_log.o: src/native/nat_ovl_log.c src/neo/neo_hw.h tools/recomp/m68k_rt.h $(NAT_OVL_DIR)/nat_ovl_cfg.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DNAT_OVL -I$(NAT_OVL_DIR) -Isrc -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/kof98-native-ovllog.elf: LDFLAGS += --wrap=rspq_highpri_sync $(KOF_AUDIO_WRAPS) --wrap=nat_ovl_fetch
$(BUILD_DIR)/kof98-native-ovllog.elf: $(filter-out $(BUILD_DIR)/kof98/kof_main_native.o,$(KOF98_NATIVE_ALL)) $(BUILD_DIR)/kof98/kof_main_ovllog.o $(BUILD_DIR)/native/nat_ovl_log.o $(NAT_OVL_DIR)/ovl.externs
$(OVLLOG_ROMFS)/novl.bin: $(BUILD_DIR)/kof98-native-ovllog.elf $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(NAT_ROMFS_FILES) $(BUILD_DIR)/host/asset_blocks
	@mkdir -p $(dir $@)
	cp -rlf $(NAT_ROMFS_FILES) $(OVLLOG_ROMFS)/
	$(NAT_OVL_LINK) link $< $(NAT_OVL_DIR)/groups.txt $@ $(NAT_OVL_OBJS)
	$(NAT_OVL_PACK)
$(BUILD_DIR)/kof98-native-ovllog.dfs: N64_MKDFS_ROOT := $(OVLLOG_ROMFS)
$(BUILD_DIR)/kof98-native-ovllog.dfs: $(OVLLOG_ROMFS)/novl.bin
kof98-native-ovllog.z64: N64_ROM_TITLE = "KOF98OVLLOG"
kof98-native-ovllog.z64: $(BUILD_DIR)/kof98-native-ovllog.dfs
# kof98's overlays: each group compressed on its own with libdragon's level 2 ('KOVZ', tools/asset_blocks.c)
$(KOF98_ROMFS)/ovl.bin: $(BUILD_DIR)/kof98.elf $(CPU_OVL_OBJS) $(BUILD_DIR)/recomp_ovl/ovl/groups.txt tools/link_cpu_overlays.py $(BUILD_DIR)/host/asset_blocks
	python3 tools/link_cpu_overlays.py link $< $(BUILD_DIR)/recomp_ovl/ovl/groups.txt $@ $(CPU_OVL_OBJS)
	$(BUILD_DIR)/host/asset_blocks ovl $@ 2 $@
$(KOF98_CHECK_ROMFS)/ovl.bin: $(BUILD_DIR)/kof98-check.elf $(CPU_OVL_OBJS) $(BUILD_DIR)/recomp_ovl/ovl/groups.txt tools/link_cpu_overlays.py $(BUILD_DIR)/host/asset_blocks
	python3 tools/link_cpu_overlays.py link $< $(BUILD_DIR)/recomp_ovl/ovl/groups.txt $@ $(CPU_OVL_OBJS)
	$(BUILD_DIR)/host/asset_blocks ovl $@ 2 $@
$(BUILD_DIR)/kof98.dfs: N64_MKDFS_ROOT := $(KOF98_ROMFS)
$(BUILD_DIR)/kof98.dfs: $(wildcard $(KOF98_ROMFS)/*) $(KOF98_ROMFS)/ovl.bin $(KOF98_ROMFS_TAG)
$(BUILD_DIR)/kof98-check.dfs: N64_MKDFS_ROOT := $(KOF98_CHECK_ROMFS)
$(BUILD_DIR)/kof98-check.dfs: $(wildcard $(KOF98_CHECK_ROMFS)/*) $(KOF98_CHECK_ROMFS)/ovl.bin
# --wrap=rspq_highpri_sync: the music's decode inside the mixer's RSP wait (src/audio/kof_audio.c)
KOF98_LDFLAGS = --sort-section=name $(foreach s,$(CPU_OVL_EXTERNS),--undefined=$(s)) $(if $(KOF_SOUND_EXACT),,--wrap=rspq_highpri_sync $(KOF_AUDIO_WRAPS)) --wrap=ym2610_generate $(if $(KOF_FM_RSP),--wrap=ym2610_reset) $(if $(KOF_FM_RSP),--wrap=ym2610_write) $(if $(KOF_FM_CHECK),--wrap=ym2610_read --wrap=ym2610_timer_expired)
$(BUILD_DIR)/kof98.elf: LDFLAGS += $(KOF98_LDFLAGS)
$(BUILD_DIR)/kof98.elf: $(KOF98_OBJS)
$(BUILD_DIR)/kof98-check.elf: LDFLAGS += $(KOF98_LDFLAGS)
$(BUILD_DIR)/kof98-check.elf: $(BUILD_DIR)/kof98/kof_main_check.o $(filter-out $(BUILD_DIR)/kof98/kof_main.o,$(KOF98_OBJS))
kof98.z64: N64_ROM_TITLE = "KOF98 ARKRETRO"
kof98.z64: $(BUILD_DIR)/kof98.dfs
kof98-check.z64: N64_ROM_TITLE = "KOF98CHECK"
kof98-check.z64: $(BUILD_DIR)/kof98-check.dfs

# ---- The game's native cartridges (GAME != kof98; docs/PORTING_NEW_GAME.md) ----
# $(GAME)-native.z64 (phase 2): the same with the native code of GAME_TRACES (default every build/trace/*.jsonl:
# tools/check_native.sh NATIVE_TRACE=build/trace, the PCs of the host runs that are equal by frame to the MAME
# captures, docs/CPU.md "Trazas") in build/native/$(GAME)_native.c, the file tools/check_native.sh checks.
# $(GAME)-native-check.z64: $(GAME)-native.z64 with KOF_CHECK against build/cap/$(GAME_CHECK_CAP) (as
# kof98-native-check.z64: its romfs the game's plus tools/build_native_check_romfs.py's files). Phase 1's trace-free
# cartridge stays as $(GAME).z64 (build/native/$(GAME)_free.c).
# $(GAME).z64: src/kof_main.c (KOF_NATIVE) on src/native/nhw.c with the native code tools/native68k.py makes with no
# trace (build/native/$(GAME)_native.c: no function but the BIOS's hand-written one, so the whole program runs in the
# exact interpreter, tools/recomp/m68k_interp.h), the NEOGEO logo, Free Play (KOF_DSW), the soft DIP screen and the
# FlashRAM; no sound yet (no rom:/audio). Its romfs: tools/build_game_romfs.py (the ROM and the palette levels'
# capture, build/capture/lut: make capture-lut). Phase 2 (traces, overlays, I-cache layout) on top of it.
ifneq ($(GAME),kof98)
GAME_ROMFS := $(BUILD_DIR)/$(GAME)/romfs
GAME_NATIVE_C := $(BUILD_DIR)/native/$(GAME)_native.c
GAME_FREE_C := $(BUILD_DIR)/native/$(GAME)_free.c
GAME_TRACES ?= $(sort $(wildcard $(BUILD_DIR)/trace/*.jsonl))
GAME_TRACES_STAMP := $(BUILD_DIR)/native/$(GAME)_traces.txt
$(shell mkdir -p $(BUILD_DIR)/native; echo '$(GAME_TRACES)' | cmp -s - $(GAME_TRACES_STAMP) || echo '$(GAME_TRACES)' > $(GAME_TRACES_STAMP))
GAME_CHECK_CAP ?= chain_boot
GAME_NCHECK_ROMFS := $(BUILD_DIR)/$(GAME)/romfs-ncheck
GAME_NCHECK_STAMP := $(BUILD_DIR)/$(GAME)/ncheck.cfg
$(shell mkdir -p $(BUILD_DIR)/$(GAME); echo '$(GAME_CHECK_CAP) $(KOF_END_FRAME)' | cmp -s - $(GAME_NCHECK_STAMP) || echo '$(GAME_CHECK_CAP) $(KOF_END_FRAME)' > $(GAME_NCHECK_STAMP))
.PHONY: capture-lut game-romfs
capture-lut: $(ROM_STAMP)
	GAME=$(GAME) python3 tools/capture_video.py lut --lut --last 3
NATIVE68K_DEPS := tools/native68k.py tools/native_funcs.py tools/recomp68k.py tools/recomp/nat_hand.h $(wildcard tools/recomp/nat_hand_$(GAME).h) $(BUILD_DIR)/prog/p68k.bin $(BUILD_DIR)/recomp/m68k_irqpoints.py
$(GAME_FREE_C): $(NATIVE68K_DEPS)
	python3 tools/native68k.py --game $(GAME) --image $(BUILD_DIR)/prog/p68k.bin --out $@
$(GAME_NATIVE_C): $(NATIVE68K_DEPS) $(GAME_TRACES) $(GAME_TRACES_STAMP)
	python3 tools/native68k.py --game $(GAME) --image $(BUILD_DIR)/prog/p68k.bin $(if $(GAME_TRACES),--trace $(GAME_TRACES)) --out $@
$(GAME_ROMFS)/romfs.md5: tools/build_game_romfs.py tools/build_romfs.py tools/game.py $(BUILD_DIR)/prog/p68k.bin romfs/sprites.pak $(BUILD_DIR)/capture/lut/lut.bin $(wildcard $(BUILD_DIR)/$(GAME)/logo/*) $(BUILD_DIR)/host/asset_blocks
	python3 tools/build_game_romfs.py $(GAME) $(GAME_ROMFS)
game-romfs: $(GAME_ROMFS)/romfs.md5
$(BUILD_DIR)/$(GAME)/native_n64.o: $(GAME_NATIVE_C)
$(BUILD_DIR)/$(GAME)/native_free_n64.o: $(GAME_FREE_C)
$(BUILD_DIR)/$(GAME)/native_n64.o $(BUILD_DIR)/$(GAME)/native_free_n64.o: tools/recomp/m68k_rt.h tools/recomp/native_rt.h tools/recomp/nat_hand.h $(wildcard tools/recomp/nat_hand_$(GAME).h) tools/recomp/m68k_interp.h src/native/nhw.h $(NAT_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(NAT_OPT) $(NAT_GREG_CFLAGS) -w -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -Itools/recomp -Isrc -c -o $@ $(filter %.c,$^)
$(BUILD_DIR)/$(GAME)/nhw.o: src/native/nhw.c src/native/nhw.h src/neo/neo_hw.h src/neo/neo_sched.h src/neo/upd4990a.h src/audio/snd_proto.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -MMD -include $(KOF_CONFIG_H) -Isrc -c -o $@ $<
$(BUILD_DIR)/$(GAME)/kof_main_native.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -c -o $@ $<
-include $(BUILD_DIR)/$(GAME)/kof_main_native.d
$(BUILD_DIR)/$(GAME)/kof_main_ncheck.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(GAME_NCHECK_STAMP) $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -DKOF_CHECK -c -o $@ $<
-include $(BUILD_DIR)/$(GAME)/kof_main_ncheck.d
# The sound side (KOF_SOUND_EXACT, the default for these games): snd_cpu.c with the game's m1 recompiled
# ($(SND_GEN)/$(GAME)_z80.c: tools/recompz80.py on the m1 with the PC traces of MAME 0.264, idle loop skip included;
# ROM-derived, never in git) and the BIOS's sm1 through MAME's interpreter (it runs only until the driver takes
# over), the YM2610 model, tools/recomp/hwsnd.c in the scheduler; nhw.c still links snd_proto.c (its fallback).
# Without it, kof98's production side (no sound for another game).
# turfmast's playable cartridge (P1_PLAY): the sound by commands, src/audio/turf_sound.c with tools/turf_pack.py's pack
# in rom:/tf/ (docs/TURF_SONIDO.md); snd_none.c then gives only the kof_audio side (TF_SOUND)
TF_SOUND := $(if $(filter turfmast,$(GAME)),$(if $(P1_PLAY),1))
TF_PACK ?= build/audio/turf/pack
ifneq ($(KOF_NO_SOUND),)
GAME_SND_OBJS := $(BUILD_DIR)/src/audio/snd_proto.o $(BUILD_DIR)/kof98/hwproto.o $(if $(TF_SOUND),$(BUILD_DIR)/$(GAME)/snd_none_tf.o,$(BUILD_DIR)/src/audio/snd_none.o)
GAME_SND_LDFLAGS :=
else ifneq ($(KOF_SOUND_EXACT),)
GAME_SND_OBJS := $(BUILD_DIR)/$(GAME)/snd_cpu.o $(BUILD_DIR)/kof98/ym2610.o $(BUILD_DIR)/kof98/hwsnd.o $(BUILD_DIR)/src/audio/snd_proto.o \
                 $(if $(KOF_FM_RSP),$(BUILD_DIR)/src/audio/rsp/rsp_fmv.o $(BUILD_DIR)/src/audio/rsp/rsp_fmeng.o $(BUILD_DIR)/src/audio/rsp/rsp_mix.o)
GAME_SND_LDFLAGS := --wrap=ym2610_generate $(if $(KOF_FM_RSP),--wrap=ym2610_reset) $(if $(KOF_FM_RSP),--wrap=ym2610_write) $(if $(KOF_FM_CHECK),--wrap=ym2610_read --wrap=ym2610_timer_expired)
else
GAME_SND_OBJS := $(BUILD_DIR)/src/audio/kof_audio.o $(BUILD_DIR)/src/audio/adpcma.o $(BUILD_DIR)/src/audio/snd_proto.o \
                 $(KOF_OPUS_RSP_O) $(KOF_OPUS_LIB_O)
GAME_SND_LDFLAGS := --wrap=rspq_highpri_sync $(KOF_AUDIO_WRAPS)
endif
# With build/z80/$(GAME)_z80hot/ (tools/z80_hot.sh: entry counts per PC on the host), the same file with its fast runs
# reordered, those entered first (tools/z80_hot_order.py; every run ends in a goto, so only their place changes)
Z80_HOT := $(sort $(wildcard $(BUILD_DIR)/z80/$(GAME)_z80hot/*.txt))
GAME_Z80_C := $(if $(Z80_HOT),$(BUILD_DIR)/z80/hot/$(GAME)_z80.c,$(SND_GEN)/$(GAME)_z80.c)
$(BUILD_DIR)/z80/hot/$(GAME)_z80.c: $(SND_GEN)/$(GAME)_z80.c $(Z80_HOT) tools/z80_hot_order.py
	@mkdir -p $(dir $@)
	python3 tools/z80_hot_order.py $< $(firstword $(Z80_HOT)) $@ $(wordlist 2,99,$(Z80_HOT))
$(BUILD_DIR)/$(GAME)/snd_cpu.o: src/audio/snd_cpu.c src/audio/snd_cpu.h src/z80/z80_core.h src/z80/z80_rt.h $(GAME_Z80_C)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -O2 -ftrivial-auto-var-init=uninitialized -Wno-error -Wno-unused-function -Wno-unused-label \
	  -Isrc/audio -Isrc/z80 '-DZ80_SYS_H="z80_rt.h"' '-DZ80_GEN="$(abspath $(GAME_Z80_C))"' -c -o $@ $<
GAME_COMMON := $(BUILD_DIR)/src/neogeo_logo.o $(BUILD_DIR)/src/logo_credit.o $(BUILD_DIR)/src/kof_save.o $(BUILD_DIR)/src/kof_options.o \
  $(BUILD_DIR)/$(GAME)/nhw.o $(BUILD_DIR)/cpu/$(if $(KOF_NSCHED),nsched,neo_sched).o $(BUILD_DIR)/cpu/upd4990a.o \
  $(BUILD_DIR)/cpu/irqpoints.o $(filter-out $(BUILD_DIR)/src/main.o,$(OBJS)) $(GAME_SND_OBJS) $(BUILD_DIR)/src/diag/diag.o $(BUILD_DIR)/src/diag/bootstage.o $(BUILD_DIR)/src/audio/ai_clock.o
# the native code: every function resident (native_n64.o), or, with build/native/ovl made for this game
# (tools/gen_native.sh: main.c with the resident functions and a stub per cold one, the groups ovl_NNN.c), the
# overlay build as kof98-native.z64's (nat_nhw.c with NAT_OVL, main.o; each romfs gets its novl.bin, linked
# against its ELF)
GAME_NAT_OBJS := $(if $(NAT_OVL_SRCS),$(BUILD_DIR)/native/nat_nhw_ovl_n64.o $(NAT_OVL_DIR)/obj/main.o,$(BUILD_DIR)/native/nat_nhw_n64.o $(BUILD_DIR)/$(GAME)/native_n64.o)
$(BUILD_DIR)/$(GAME).elf $(BUILD_DIR)/$(GAME)-native.elf $(BUILD_DIR)/$(GAME)-native-check.elf: LDFLAGS += $(GAME_SND_LDFLAGS)
# KOF_WAITSTAT=1 (measurement): each RSP wait and each memset timed and counted by caller (src/waitstat.c)
$(BUILD_DIR)/$(GAME)-native.elf: LDFLAGS += $(if $(KOF_WAITSTAT),--wrap=rspq_wait --wrap=rspq_syncpoint_wait --wrap=memset --wrap=rspq_next_buffer)
# make KOF_SLOW_US=N (src/kof_main.c KOF SLOWX): the native overlay loads timed
$(BUILD_DIR)/$(GAME)-native.elf: LDFLAGS += $(if $(KOF_SLOW_US),--wrap=nat_ovl_fetch)
$(BUILD_DIR)/$(GAME).elf: $(GAME_COMMON) $(BUILD_DIR)/$(GAME)/kof_main_native.o $(BUILD_DIR)/native/nat_nhw_n64.o $(BUILD_DIR)/$(GAME)/native_free_n64.o
$(BUILD_DIR)/$(GAME)-native.elf: $(GAME_COMMON) $(BUILD_DIR)/$(GAME)/kof_main_native.o $(GAME_NAT_OBJS) $(if $(NAT_OVL_SRCS),$(NAT_OVL_DIR)/ovl.externs)
# the order of .text for the I-cache: build/native/$(GAME)_layout.ld when it is there (tools/icache_layout_game.sh, from
# line traces of the replay; docs/CPU.md 10), GAME_LAYOUT= to link without it
GAME_LAYOUT ?= $(wildcard $(BUILD_DIR)/native/$(GAME)_layout.ld)
$(BUILD_DIR)/$(GAME)-native.elf: LDFLAGS += $(if $(GAME_LAYOUT),--section-ordering-file=$(GAME_LAYOUT))
# GAME_SORT=1: the sections by name (src/lspc.c LSPC_DATA_AT, src/lspc.h LSPC_HOT), the sprite build's tables at their
# places in the 8 KB data cache as kof98.elf has them; it also moves .text (the 68000's functions' I-cache lines), so
# off until the I-cache layout (GAME_LAYOUT) is made with it (docs/RENDER_PULSTAR.md 6.7)
GAME_SORT ?=
$(BUILD_DIR)/$(GAME)-native.elf $(BUILD_DIR)/$(GAME)-native-check.elf: LDFLAGS += $(if $(GAME_SORT),--sort-section=name)
$(BUILD_DIR)/$(GAME)-native.elf: $(GAME_LAYOUT)
$(BUILD_DIR)/$(GAME)-native-check.elf: $(GAME_COMMON) $(BUILD_DIR)/$(GAME)/kof_main_ncheck.o $(GAME_NAT_OBJS) $(if $(NAT_OVL_SRCS),$(NAT_OVL_DIR)/ovl.externs)
$(BUILD_DIR)/$(GAME).dfs: N64_MKDFS_ROOT := $(GAME_ROMFS)
$(BUILD_DIR)/$(GAME).dfs: $(GAME_ROMFS)/romfs.md5 $(wildcard $(GAME_ROMFS)/*)
ifneq ($(NAT_OVL_SRCS),)
GAME_NROMFS := $(BUILD_DIR)/$(GAME)/romfs-native
$(GAME_NROMFS)/novl.bin: $(BUILD_DIR)/$(GAME)-native.elf $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(GAME_ROMFS)/romfs.md5 $(BUILD_DIR)/host/asset_blocks
	@mkdir -p $(dir $@)
	@# (a file no longer in the romfs goes from this copy too: a replay build's calendar.bin, else the release
	@# keeps that fixed date)
	for f in $$(ls $(GAME_NROMFS) 2>/dev/null); do [ -e $(GAME_ROMFS)/$$f ] || [ $$f = novl.bin ] || rm -f $(GAME_NROMFS)/$$f; done
	cp -rlf $$(ls -d $(GAME_ROMFS)/* | grep -v /romfs.md5$$) $(GAME_NROMFS)/
	$(NAT_OVL_LINK) link $< $(NAT_OVL_DIR)/groups.txt $@ $(NAT_OVL_OBJS)
	$(NAT_OVL_PACK)
$(BUILD_DIR)/$(GAME)-native.dfs: N64_MKDFS_ROOT := $(GAME_NROMFS)
$(BUILD_DIR)/$(GAME)-native.dfs: $(GAME_NROMFS)/novl.bin
else
$(BUILD_DIR)/$(GAME)-native.dfs: N64_MKDFS_ROOT := $(GAME_ROMFS)
$(BUILD_DIR)/$(GAME)-native.dfs: $(GAME_ROMFS)/romfs.md5 $(wildcard $(GAME_ROMFS)/*)
endif
$(GAME_NCHECK_ROMFS)/irq.bin: tools/build_native_check_romfs.py tools/capfiles.py $(GAME_NCHECK_STAMP) $(GAME_ROMFS)/romfs.md5
	@mkdir -p $(dir $@)
	cp -rlf $$(ls -d $(GAME_ROMFS)/* | grep -v /romfs.md5$$) $(GAME_NCHECK_ROMFS)/
	python3 tools/build_native_check_romfs.py build/cap/$(GAME_CHECK_CAP) $(GAME_NCHECK_ROMFS)
$(BUILD_DIR)/$(GAME)-native-check.dfs: N64_MKDFS_ROOT := $(GAME_NCHECK_ROMFS)
$(BUILD_DIR)/$(GAME)-native-check.dfs: $(GAME_NCHECK_ROMFS)/irq.bin $(if $(NAT_OVL_SRCS),$(GAME_NCHECK_ROMFS)/novl.bin)
$(GAME_NCHECK_ROMFS)/novl.bin: $(BUILD_DIR)/$(GAME)-native-check.elf $(NAT_OVL_OBJS) $(NAT_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(GAME_NCHECK_ROMFS)/irq.bin $(BUILD_DIR)/host/asset_blocks
	$(NAT_OVL_LINK) link $< $(NAT_OVL_DIR)/groups.txt $@ $(NAT_OVL_OBJS)
	$(NAT_OVL_PACK)
$(GAME).z64 $(GAME)-native.z64: N64_ROM_TITLE = "$(GAME_TITLE)"
$(GAME)-native-check.z64: N64_ROM_TITLE = "$(shell echo $(GAME) | tr a-z A-Z) NCHECK"
$(GAME)-native-check.z64: $(BUILD_DIR)/$(GAME)-native-check.dfs
# (as kof98-native.z64: no .sym in the rompak, the FlashRAM save type; the check keeps n64.mk's rule and its symbols)
$(GAME).z64 $(GAME)-native.z64: %.z64: $(BUILD_DIR)/%.elf $(BUILD_DIR)/%.dfs
	@echo "    [Z64] $@ (without .sym)"
	cp $< $<.stripped
	$(N64_STRIP) -s $<.stripped
	$(N64_ELFCOMPRESS) -o $(dir $<) -c $(N64_ROM_ELFCOMPRESS) $<.stripped
	@rm -f $@
	$(N64_TOOL) $(N64_TOOLFLAGS) --toc --output $@ --align 256 $<.stripped --align 16 $(BUILD_DIR)/$*.dfs
	$(N64_ED64ROMCONFIG) --savetype flashram $@
	@python3 tools/romfs_manifest.py rom $@
# $(GAME)-p1.z64 (P1, docs/P1_SIN_MAQUINA.md): the measurement cartridge of the logic without time. The native code
# made with NATIVE_NOTIME=1 (no cycles, no interrupt checks; its waits hand over to the VBlank): the overlay build's
# main file, build/p1/ovl/main.c (tools/gen_native.sh's arguments with --ovl-dir build/p1/ovl), its resident
# functions native and the cold ones run by the interpreter (NAT_OVL_INTERP; the whole code does not fit with the
# picture's memory), on src/native/p1hw.c (P1_NHW: the VRAM, the palette, the P ROM and the latch through nhw.c, with a time that
# only moves at each VBlank; no scheduler, no Z80, no YM2610) and src/native/p1_n64.c (the start: rom:/p1state.bin,
# an exact run's machine at an IRQ1 entry, nathost NATHOST_P1STATE; the controls of each read: rom:/p1in.bin, from
# tools/recomp/p1host.c P1_INTAB), with kof_main.c's picture and frame log (KOF_P1: no sound feed). P1_STATE and P1_IN:
# those two files (each build copies them over the romfs's earlier ones).
# P1_INTERP=1: the cold functions by the interpreter (NAT_OVL_INTERP), no overlays; else build/p1/ovl's groups as the
# product's overlays (novl.bin in the romfs, src/native/p1_ovl.c their loads), their code as the product's but without
# time
# turfmast (P1_ALL): every function resident and native, no overlays and no interpreter (NAT_NOINTERP: a PC without code
# stops on the error screen); build/p1/turfmast_native.c from tools/gen_turf.sh; the .text order of its own traces
# (tools/turf_layout.sh); without that file the cartridge is made without an order and make says so: slower, the same game
P1_ALL := $(if $(filter turfmast,$(GAME)),1)
P1_NATIVE_C := $(if $(P1_ALL),$(BUILD_DIR)/p1/$(GAME)_native.c,$(BUILD_DIR)/p1/ovl/main.c)
ifneq ($(P1_ALL),)
ifeq ($(wildcard $(or $(P1_LAY_IN),$(BUILD_DIR)/native/$(GAME)_p1_layout.ld)),)
P1_NOLAY := 1
$(if $(filter $(GAME)-p1.z64,$(MAKECMDGOALS)),$(warning no $(BUILD_DIR)/native/$(GAME)_p1_layout.ld: $(GAME)-p1.z64 without a .text order, slower (tools/turf_layout.sh makes it)))
endif
$(P1_NATIVE_C): tools/native68k.py tools/code_pointers.py tools/gen_turf.sh $(BUILD_DIR)/prog/p68k.bin
	sh tools/gen_turf.sh
endif
P1_ROMFS := $(BUILD_DIR)/$(GAME)/romfs-p1
P1_OVL_DIR := $(BUILD_DIR)/p1/ovl
P1_OVL_SRCS := $(if $(P1_INTERP)$(P1_ALL),,$(sort $(wildcard $(P1_OVL_DIR)/ovl_*.c)))
P1_OVL_OBJS := $(patsubst $(P1_OVL_DIR)/%.c,$(P1_OVL_DIR)/obj/%.o,$(P1_OVL_SRCS))
P1_OVL_CC = $(N64_CC) $(N64_CFLAGS) $(NAT_GREG_CFLAGS) -w -DNATIVE -DNAT_NOTIME -DP1_NHW -DGAME_$(GAME_UC) -Itools/recomp -Isrc
P1_OVL_LINK = python3 tools/link_cpu_overlays.py --prefix NAT_OVL --sym nat_ovl_windows --cfg $(P1_OVL_DIR)/nat_ovl_cfg.h \
  --window-bytes $(NAT_OVL_WINDOW_BYTES) --no-call 'nf_[0-9A-F]{6}|nat_call_pc|nat_continue'
$(P1_OVL_DIR)/obj/%.o: $(P1_OVL_DIR)/%.c tools/recomp/m68k_rt.h tools/recomp/native_rt.h src/native/nhw.h src/neo/neo_hw.h
	@mkdir -p $(dir $@)
	$(P1_OVL_CC) $(RECOMP_OPT) -G0 -c -o $@ $<
$(P1_OVL_DIR)/nat_ovl_cfg.h: $(P1_OVL_OBJS) $(P1_OVL_DIR)/groups.txt tools/link_cpu_overlays.py
	$(P1_OVL_LINK) cfg $@ $$(awk 'BEGIN{n=0} $$2+1>n{n=$$2+1} END{print n}' $(P1_OVL_DIR)/groups.txt) @$(P1_OVL_DIR)/ovl.externs $(P1_OVL_OBJS)
$(P1_OVL_DIR)/ovl.externs: $(P1_OVL_DIR)/nat_ovl_cfg.h
	@test -f $@
$(BUILD_DIR)/p1/p1_ovl.o: src/native/p1_ovl.c $(P1_OVL_DIR)/nat_ovl_cfg.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -I$(P1_OVL_DIR) -Isrc -c -o $@ $<
$(BUILD_DIR)/p1/native_n64.o: $(P1_NATIVE_C) $(NAT_FLAGS_STAMP) tools/recomp/m68k_rt.h tools/recomp/native_rt.h tools/recomp/nat_hand.h $(wildcard tools/recomp/nat_hand_$(GAME).h) src/native/nhw.h src/neo/neo_hw.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(NAT_OPT) $(NAT_GREG_CFLAGS) -w -DNATIVE -DNAT_NOTIME -DGAME_$(GAME_UC) $(if $(P1_INTERP),-DNAT_OVL_INTERP) $(if $(P1_ALL),-DNAT_NOINTERP) -DP1_NHW -Itools/recomp -Isrc -c -o $@ $<
$(BUILD_DIR)/p1/p1hw_n64.o: src/native/p1hw.c src/native/p1hw.h src/native/nhw.h src/neo/neo_hw.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(if $(P1_ALL),$(NAT_LIVE)) -DP1_NHW -DGAME_$(GAME_UC) -Isrc -Itools/recomp -c -o $@ $<   # (NAT_LIVE: the video writes as nhw.c's; pulstar's measured cartridges were built without it here)
$(BUILD_DIR)/src/rsp_rects.o: RSPASFLAGS += $(if $(filter 2,$(KOF_HWSTRESS)),-DRECTS_STRESS)   # (by hand: rm that .o when it changes)
# every stop of the P1 cartridge shows its text on the screen (src/kof_crash.c): libdragon's ends come there too
P1_CRASH_WRAP := --wrap=debug_assert_func_f --wrap=abort --wrap=__rsp_crash
# libdragon's mixer with its RSP wait apart (tools/patch_mixer.py), in place of its mixer.o
$(BUILD_DIR)/p1/mixer_split.o: $(LIBDRAGON_SRC)/src/audio/mixer.c tools/patch_mixer.py
	@mkdir -p $(dir $@)
	python3 tools/patch_mixer.py $< $(BUILD_DIR)/p1/mixer_split.c
	$(N64_CC) $(N64_CFLAGS) -I$(LIBDRAGON_SRC)/src/audio -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -Wno-all -c -o $@ $(BUILD_DIR)/p1/mixer_split.c
$(BUILD_DIR)/src/audio/p3_sound.o: CFLAGS += $(if $(P3_PCMHASH),-DP3_PCMHASH=$(P3_PCMHASH)) $(if $(P3_PCMSTAT),-DP3_PCMSTAT)   # (by hand: rm that .o when it changes)
$(BUILD_DIR)/p1/commit: FORCE_COMMIT   # (the commit's name on that screen: a new file only when it changes)
	@mkdir -p $(dir $@); echo '$(KOF_GIT)' | cmp -s - $@ || echo '$(KOF_GIT)' > $@
.PHONY: FORCE_COMMIT
$(BUILD_DIR)/p1/kof_crash.o: src/kof_crash.c src/kof_crash.h $(BUILD_DIR)/p1/commit
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) '-DKOF_GIT="$(KOF_GIT)"' $(if $(filter turfmast,$(GAME)),'-DKOF_CRASH_NAME="TURF X64"') -Isrc -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/p1/p1_n64.o: src/native/p1_n64.c src/native/p1hw.h src/native/nhw.h src/neo/neo_hw.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DP1_NHW -DGAME_$(GAME_UC) $(if $(P1_PLAY),-DP1_PLAY) $(if $(P1_SND),-DP1_SND=0x$(P1_SND)) $(if $(KOF_STACKTEST),-DKOF_STACKTEST) $(if $(KOF_CRASH_TEST),-DKOF_CRASH_TEST=$(KOF_CRASH_TEST)) $(if $(P1_ZPROF),-DP1_ZPROF=$(P1_ZPROF)) $(if $(P1_ZPROF_MIN),-DP1_ZPROF_MIN=$(P1_ZPROF_MIN)) $(if $(P1_ZPROF_CB),-DP1_ZPROF_CB=1) $(if $(P1_ZPROF_SH),-DP1_ZPROF_SH=$(P1_ZPROF_SH)) $(if $(P1_HASH),-DP1_HASH) $(if $(TF_WATCH),-DTF_WATCH) $(if $(TF_HOLD),-DTF_HOLD=$(subst :,$(KOF_COMMA),$(TF_HOLD))) $(if $(TF_LPROF),-DTF_LPROF=$(TF_LPROF)) $(if $(P1_DELAY),-DP1_DELAY_US=$(word 1,$(P1_DELAY)) -DP1_DELAY_FROM=$(word 2,$(P1_DELAY)) -DP1_DELAY_TO=$(word 3,$(P1_DELAY))) -Isrc -Itools/recomp -c -o $@ $<
$(BUILD_DIR)/$(GAME)/kof_main_p1.o: src/kof_main.c src/neo/neo_hw.h src/native/nhw.h tools/recomp/m68k_rt.h $(KOF_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) $(KOF_MAIN_FLAGS) -DKOF_NATIVE -DKOF_P1 $(if $(P1_PLAY),-DKOF_P1_PLAY) $(if $(P1_SND),-DKOF_P1_SND) $(if $(KOF_STACKTEST),-DKOF_STACKTEST) $(if $(KOF_CRASH_TEST),-DKOF_CRASH_TEST=$(KOF_CRASH_TEST)) $(if $(KOF_HWSTRESS),-DKOF_HWSTRESS=$(KOF_HWSTRESS)) -c -o $@ $<
# The .text order (docs/P1_SIN_MAQUINA.md, P7): P1_LAY_IN, made by one order, tools/p1_layout.sh, from line traces of
# this cartridge in every phase (ROM-derived, never in git), refitted by tools/icache_refit.py --fill to a link of this
# code without an order (P1_NOLAY=1, the first pass, made by the layout's rule); its holes take the sections the layout
# does not place. Without the file, or with another than P1_LAY_MD5's (the one the measured cartridges were linked
# with), the build stops: P1_NOLAY=1 makes a cartridge without the order on purpose, P1_LAY_MD5= takes another layout
P1_LAY_IN ?= $(BUILD_DIR)/native/$(GAME)_p1_layout.ld
P1_LAY_MD5 ?= $(if $(P1_ALL),,ac3dea3d601dfa1410f0d3c778f56e4a)
P1_LAYOUT_LD := $(BUILD_DIR)/p1/p1_layout.ld
# P3_AI_BPS=n (n != 25): libdragon's audio.c with buffers of 1/n s (tools/patch_audio.py) in place of its audio.o; P3_AI_BUFFERS of
# them (src/audio/p3_sound.c and turf_sound.c, default 4): the AI's queue, docs/P3_SONIDO.md 8. 25: libdragon's own (1/25 s).
# turfmast's (here the only user of both): 5 of 1/100 s, a 39 ms queue (docs/TURF_SONIDO.md, the delay: 0 dry in every scene)
P3_AI_BPS ?= 100
P3_AI_BUFFERS ?= 5
P3_AUDIO_Q := $(if $(filter-out 25,$(P3_AI_BPS)),$(BUILD_DIR)/p1/audio_q.o)
$(BUILD_DIR)/p1/audio_q.o: $(LIBDRAGON_SRC)/src/audio.c tools/patch_audio.py
	@mkdir -p $(dir $@)
	python3 tools/patch_audio.py $< $(BUILD_DIR)/p1/audio_q.c
	$(N64_CC) $(N64_CFLAGS) -DP3_AI_BPS=$(P3_AI_BPS) -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -Wno-all -c -o $@ $(BUILD_DIR)/p1/audio_q.c
P1_SND_OBJS := $(if $(P1_PLAY)$(P1_SND),$(if $(KOF_NO_SOUND),$(if $(TF_SOUND),$(BUILD_DIR)/src/audio/turf_sound.o $(BUILD_DIR)/p1/mixer_split.o $(P3_AUDIO_Q)),$(BUILD_DIR)/src/audio/p3_sound.o $(BUILD_DIR)/p1/mixer_split.o))
$(BUILD_DIR)/src/audio/turf_sound.o: CFLAGS += $(if $(TF_SNDLOG),-DTF_SNDLOG) $(if $(TF_AIDUMP),-DTF_AIDUMP -DTF_SNDLOG) $(if $(TF_LOOPTEST),-DTF_LOOPTEST) $(if $(P3_AI_BUFFERS),-DP3_AI_BUFFERS=$(P3_AI_BUFFERS))   # (by hand: rm that .o when it changes)
$(BUILD_DIR)/$(GAME)/snd_none_tf.o: src/audio/snd_none.c src/audio/p3_sound.h src/audio/kof_audio.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DTF_SOUND -c -o $@ $<
P1_LINK_OBJS = $(filter-out $(BUILD_DIR)/cpu/nsched.o $(BUILD_DIR)/cpu/neo_sched.o,$(GAME_COMMON)) $(BUILD_DIR)/p1/nsched.o $(P1_SND_OBJS) $(BUILD_DIR)/$(GAME)/kof_main_p1.o $(BUILD_DIR)/p1/native_n64.o $(BUILD_DIR)/p1/p1hw_n64.o $(BUILD_DIR)/p1/p1_n64.o $(BUILD_DIR)/p1/kof_crash.o $(if $(P1_OVL_SRCS),$(BUILD_DIR)/p1/p1_ovl.o)
ifeq ($(P1_NOLAY),)
$(BUILD_DIR)/$(GAME)-p1.elf: LDFLAGS += $(GAME_SND_LDFLAGS) $(P1_CRASH_WRAP) --section-ordering-file=$(P1_LAYOUT_LD) $(if $(KOF_SLOW_US),--wrap=nat_ovl_fetch)
$(BUILD_DIR)/$(GAME)-p1.elf: $(P1_LAYOUT_LD)
$(P1_LAYOUT_LD): $(P1_LINK_OBJS) $(P1_LAY_IN) tools/icache_refit.py
	@m=$$(md5sum < $(P1_LAY_IN) | cut -d' ' -f1); [ -z "$(P1_LAY_MD5)" ] || [ "$$m" = "$(P1_LAY_MD5)" ] || \
	  { echo "$(P1_LAY_IN): md5 $$m, not P1_LAY_MD5 $(P1_LAY_MD5) (P1_LAY_MD5= to take it)"; exit 1; }
	$(MAKE) --no-print-directory P1_NOLAY=1 $(GAME)-p1.z64   # (the .z64: n64.mk sets the link's tools for it)
	python3 tools/icache_refit.py $(P1_LAY_IN) $(BUILD_DIR)/$(GAME)-p1.map $@.tmp --fill > $(BUILD_DIR)/p1/refit.log
	sed -i -E 's#^( *)\*([A-Za-z0-9_]+\.o)\(#\1*/\2(#' $@.tmp
	mv $@.tmp $@
	@echo "P1 layout $@ from $(P1_LAY_IN): md5 $$(md5sum < $@ | cut -c1-8) (moves in $(BUILD_DIR)/p1/refit.log)"
$(P1_LAY_IN):
	@echo "no $@ (the order of the P1 cartridge's .text): tools/p1_layout.sh makes it from traces; P1_NOLAY=1 builds without it, slower"; exit 1
else
$(BUILD_DIR)/$(GAME)-p1.elf: LDFLAGS += $(GAME_SND_LDFLAGS) $(P1_CRASH_WRAP) $(if $(KOF_SLOW_US),--wrap=nat_ovl_fetch)
endif
# (the scheduler is linked for the functions of nhw.c that name it and never runs here: 64 events, not 448 KB of them;
# tools/gen_p1.sh's windows take that memory)
$(BUILD_DIR)/p1/nsched.o: src/neo/nsched.c src/neo/neo_sched.c src/neo/neo_hw.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -DNNE=64 -Isrc/neo -c -o $@ $<
$(BUILD_DIR)/$(GAME)-p1.elf: $(filter-out $(BUILD_DIR)/cpu/nsched.o $(BUILD_DIR)/cpu/neo_sched.o,$(GAME_COMMON)) $(BUILD_DIR)/p1/nsched.o $(P1_SND_OBJS) $(BUILD_DIR)/$(GAME)/kof_main_p1.o $(BUILD_DIR)/p1/native_n64.o $(BUILD_DIR)/p1/p1hw_n64.o $(BUILD_DIR)/p1/p1_n64.o $(BUILD_DIR)/p1/kof_crash.o $(if $(P1_OVL_SRCS),$(BUILD_DIR)/p1/p1_ovl.o $(P1_OVL_DIR)/ovl.externs)
# P1_SND=cmd (hex): the measurement cartridge with that player too, cmd the music on at the state
# P2's playable cartridge (P1_PLAY): the sound by commands (src/audio/p3_sound.c, docs/P3_SONIDO.md), tools/p3_pack.py's
# pack (or tools/p3_rate.py's) in rom:/p3/; no Z80 and no YM2610, so no rom:/vrom.bin
P3_PACK ?= build/audio/p3/pack
P1_PACK := $(if $(KOF_NO_SOUND),,$(if $(P1_PLAY)$(P1_SND),1))
$(P1_ROMFS)/p1in.bin: $(GAME_ROMFS)/romfs.md5 $(P1_STATE) $(P1_IN) $(if $(P1_PACK),$(P3_PACK)/wav64/index.bin) $(if $(TF_SOUND),$(TF_PACK)/wav64/index.bin)
	@mkdir -p $(P1_ROMFS)
	cp -lf $$(ls -d $(GAME_ROMFS)/* | grep -v /romfs.md5$$ $(if $(P1_PLAY)$(P1_SND),| grep -v /vrom.bin$$)) $(P1_ROMFS)/
	$(if $(KOF_NO_SOUND),rm -f $(addprefix $(P1_ROMFS)/,vrom.bin m1.bin m1far.bin sm1.bin))
	$(if $(P1_PACK),rm -f $(P1_ROMFS)/vrom.bin; rm -rf $(P1_ROMFS)/p3; mkdir -p $(P1_ROMFS)/p3; cp -f $(P3_PACK)/wav64/*.wav64 $(P3_PACK)/wav64/index.bin $(P1_ROMFS)/p3/)
	rm -rf $(P1_ROMFS)/tf$(if $(TF_SOUND),; mkdir -p $(P1_ROMFS)/tf; cp -f $(TF_PACK)/wav64/*.wav64 $(TF_PACK)/wav64/index.bin $(P1_ROMFS)/tf/)
	$(if $(P1_PLAY),touch $(P1_ROMFS)/p1in.bin,cp -f $(P1_STATE) $(P1_ROMFS)/p1state.bin; cp -f $(P1_IN) $(P1_ROMFS)/p1in.bin)
$(P1_ROMFS)/novl.bin: $(BUILD_DIR)/$(GAME)-p1.elf $(P1_OVL_OBJS) $(P1_OVL_DIR)/groups.txt tools/link_cpu_overlays.py $(P1_ROMFS)/p1in.bin $(BUILD_DIR)/host/asset_blocks
	$(P1_OVL_LINK) link $< $(P1_OVL_DIR)/groups.txt $@ $(P1_OVL_OBJS)
	$(NAT_OVL_PACK)
$(BUILD_DIR)/$(GAME)-p1.dfs: N64_MKDFS_ROOT := $(P1_ROMFS)
# what each phase needs of the overlays and the P ROM (src/native/p1_ovl.c p1_pre_idle), from tools/gen_p1.sh place
$(P1_ROMFS)/p1pre.bin: $(BUILD_DIR)/p1/pre.txt $(P1_OVL_DIR)/groups.txt tools/p1_preload.py $(P1_ROMFS)/p1in.bin
	python3 tools/p1_preload.py bin $(P1_OVL_DIR)/groups.txt $< $@
$(BUILD_DIR)/$(GAME)-p1.dfs: $(P1_ROMFS)/p1in.bin $(if $(P1_OVL_SRCS),$(P1_ROMFS)/novl.bin $(P1_ROMFS)/p1pre.bin)
$(GAME)-p1.z64: N64_ROM_TITLE = $(if $(P1_PLAY),$(if $(filter pulstar,$(GAME)),"PULSTAR P2","$(GAME_TITLE)"),"P1 BENCH")
$(GAME)-p1.z64: $(BUILD_DIR)/$(GAME)-p1.elf $(BUILD_DIR)/$(GAME)-p1.dfs
	cp $< $<.stripped
	$(N64_STRIP) -s $<.stripped
	$(N64_ELFCOMPRESS) -o $(dir $<) -c $(N64_ROM_ELFCOMPRESS) $<.stripped
	$(N64_TOOL) $(N64_TOOLFLAGS) --toc --output $@ --align 256 $<.stripped --align 16 $(BUILD_DIR)/$(GAME)-p1.dfs
	$(N64_ED64ROMCONFIG) --savetype flashram $@
endif

# libdragon's asset levels on the cartridge's data (src/asset_bench.c; build/asset_bench/romfs from
# tools/asset_blocks.c and mkasset, docs/INTEGRATION.md 3.3)
$(BUILD_DIR)/host/asset_blocks: tools/asset_blocks.c src/blk_pack.h src/lz4_block.h src/sprite_pack.h
	@mkdir -p $(dir $@)
	g++ -O2 -w -x c $< -x c $(LIBDRAGON_SRC)/tools/common/binout.c -x none $(LIBDRAGON_SRC)/tools/common/assetcomp.a -lm -lpthread -o $@
LIBDRAGON_SRC ?= /workspace/toolchains/libdragon
$(BUILD_DIR)/asset-bench.dfs: N64_MKDFS_ROOT := $(BUILD_DIR)/asset_bench/romfs
$(BUILD_DIR)/asset-bench.dfs: $(wildcard $(BUILD_DIR)/asset_bench/romfs/*)
$(BUILD_DIR)/asset-bench.elf: $(BUILD_DIR)/src/asset_bench.o $(BUILD_DIR)/src/blk_pack.o
asset-bench.z64: N64_ROM_TITLE = "ASSET BENCH"
asset-bench.z64: $(BUILD_DIR)/asset-bench.dfs

# a variable's value, for tools/build_bench.sh
print-%:
	@echo '$($*)'
.PHONY: all check clean test-ares
# The cartridge in ares against MAME's pictures (tools/test_video_ares.py, Xvfb :92).
test-ares: kof98-video.z64
	python3 tools/test_video_ares.py
all: kof98-video.z64

# Host check: the rectangles of src/lspc.c, drawn as the RDP samples them,
# against every captured MAME picture (tools/test_lspc.c).
$(BUILD_DIR)/host/test_lspc: tools/test_lspc.c src/lspc.c src/lspc.h src/lz4_block.h src/sprite_pack.h src/frame_file.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -DLSPC_CHECK_FOLLOWS tools/test_lspc.c src/lspc.c -o $@
check: $(BUILD_DIR)/host/test_lspc romfs/frames.txt
	$(BUILD_DIR)/host/test_lspc .
# The sprite block cache over the captured frames in order (tools/cache_sim.c): CACHE_SIM_ROOT=<dir with romfs/>.
$(BUILD_DIR)/host/cache_sim: tools/cache_sim.c src/lspc.c src/lspc.h src/sprite_pack.h src/frame_file.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) tools/cache_sim.c src/lspc.c -o $@
.PHONY: cache-sim
cache-sim: $(BUILD_DIR)/host/cache_sim romfs/frames.txt
	$(BUILD_DIR)/host/cache_sim $(or $(CACHE_SIM_ROOT),.)

clean:
	rm -rf $(BUILD_DIR)/src $(BUILD_DIR)/bench/main.* $(BUILD_DIR)/host $(BUILD_DIR)/*.elf $(BUILD_DIR)/*.dfs $(BUILD_DIR)/*.map kof98-video.z64 kof98-video-bench.z64
	# the kof_main variants and the N64 native objects (their generated sources in build/native stay: ROM-derived)
	rm -rf $(BUILD_DIR)/kof98/*.o $(BUILD_DIR)/kof98/*.d $(BUILD_DIR)/native/*_n64.o $(NAT_OVL_DIR)/obj

-include $(wildcard $(BUILD_DIR)/src/*.d)
# every object's dependencies as its compiler saw them (-MMD), the configuration header and replay_pads.h included
-include $(wildcard $(BUILD_DIR)/*/*.d $(BUILD_DIR)/src/*/*.d)

# make pulstar-diag: the native cartridge with the diagnostic panel and log (KOF_DIAG=1, docs/DIAG_N64.md), copied to
# build/$(GAME)-diag-<commit>.z64; the normal $(GAME)-native.z64 is built without it
.PHONY: $(GAME)-diag
$(GAME)-diag:
	$(MAKE) $(GAME)-native.z64 KOF_DIAG=1
	cp $(GAME)-native.z64 $(BUILD_DIR)/$(GAME)-diag-$(KOF_GIT).z64
	@echo "DIAG ROM: $(BUILD_DIR)/$(GAME)-diag-$(KOF_GIT).z64"

# ---- The start sequence alone (a test cartridge, never delivered): src/start_test.c, the logo, the soft DIP screen
# and the FlashRAM backup RAM up to where the game cartridge would start the 68000 (lane C's tests in ares) ----
START_ROMFS := $(BUILD_DIR)/$(GAME)/romfs-start
START_OBJS := $(BUILD_DIR)/start/start_test.o $(BUILD_DIR)/src/neogeo_logo.o $(BUILD_DIR)/src/logo_credit.o $(BUILD_DIR)/src/kof_options.o \
              $(BUILD_DIR)/src/kof_save.o $(BUILD_DIR)/src/kof_reset.o
$(BUILD_DIR)/start/start_test.o: src/start_test.c src/kof_options.h src/kof_save.h src/neogeo_logo.h src/kof_reset.h
	@mkdir -p $(dir $@)
	$(N64_CC) $(N64_CFLAGS) -c -o $@ $<
$(START_ROMFS)/.stamp: tools/build_start_romfs.py $(BUILD_DIR)/prog/p68k.bin $(wildcard $(BUILD_DIR)/$(GAME)/logo/*)
	python3 tools/build_start_romfs.py $(GAME) $(START_ROMFS) && touch $@
$(BUILD_DIR)/$(GAME)-start.dfs: N64_MKDFS_ROOT := $(START_ROMFS)
$(BUILD_DIR)/$(GAME)-start.dfs: $(START_ROMFS)/.stamp
$(BUILD_DIR)/$(GAME)-start.elf: $(START_OBJS)
$(GAME)-start.z64: N64_ROM_TITLE = "START TEST"
$(GAME)-start.z64: N64_ROM_SAVETYPE = flashram
$(GAME)-start.z64: $(BUILD_DIR)/$(GAME)-start.dfs
