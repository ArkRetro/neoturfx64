# Self-contained build of the audio player test ROM (lane C). The game's own
# Makefile (lane B) only needs src/audio/kof_audio.c and rom:/audio/.
#   make -C src/audio            -> src/audio/kof-audio-test.z64
ROOT := $(abspath $(CURDIR)/../..)
BUILD_DIR = $(ROOT)/build/audio-n64
include $(N64_INST)/include/n64.mk
# kof_audio.o needs it (tools/patch_opus_rsp.py, below)
OPUS_RSP_O = $(BUILD_DIR)/opus/libopus_rsp.o
# ... with the two-tap de-emphasis of the modes below 40 kHz on the RSP (rsp/rsp_deemph.S, rule below)
OPUS_DEEMPH_O = $(BUILD_DIR)/rsp/rsp_deemph.o
# ... and libopus (tools/patch_libopus.py, below)
OPUS_LIB_O = $(BUILD_DIR)/opuslib/libopus.o
# kof_audio.o decodes the music inside the mixer's RSP wait (--wrap=rspq_highpri_sync)
# and takes all its memory at boot (--wrap of the file opens, the Opus and VADPCM set-up and newlib's allocator: the
# check that nothing is allocated while playing)
KOF_AUDIO_LDFLAGS = --wrap=rspq_highpri_sync --wrap=must_open --wrap=close --wrap=wav64_opus_init --wrap=wav64_opus_close \
  --wrap=wav64_vadpcm_init --wrap=wav64_vadpcm_close --wrap=_malloc_r --wrap=_calloc_r --wrap=_realloc_r --wrap=_memalign_r --wrap=samplebuffer_close

TEST_FILES = index.bin vrom.bin a1D12.wav64 f65.wav64 m24.wav64

all: kof-audio-test.z64

$(BUILD_DIR)/fs/audio/%: $(ROOT)/filesystem/audio/%
	@mkdir -p $(dir $@)
	cp $< $@

$(BUILD_DIR)/kof-audio-test.dfs: $(addprefix $(BUILD_DIR)/fs/audio/,$(TEST_FILES))
$(BUILD_DIR)/kof-audio-test.dfs: N64_MKDFS_ROOT = $(BUILD_DIR)/fs
$(BUILD_DIR)/kof-audio-test.elf: LDFLAGS += $(KOF_AUDIO_LDFLAGS)
$(BUILD_DIR)/kof-audio-test.elf: $(BUILD_DIR)/test/main.o $(BUILD_DIR)/kof_audio.o $(BUILD_DIR)/adpcma.o $(OPUS_RSP_O) $(OPUS_DEEMPH_O) $(OPUS_LIB_O)
kof-audio-test.z64: N64_ROM_TITLE = "KOF98 AUDIO TEST"
kof-audio-test.z64: $(BUILD_DIR)/kof-audio-test.dfs

# Diagnosis only: the same test with libdragon's own C reference VADPCM
# decoder (wav64_vadpcm.c with VADPCM_REFERENCE_DECODER=1) instead of the RSP
# one, to tell the RSP decode in ares apart from the data.
#   make -C src/audio kof-audio-test-cref.z64 LIBDRAGON_SRC=/path/to/libdragon
LIBDRAGON_SRC ?= /workspace/toolchains/libdragon
$(BUILD_DIR)/cref/wav64_vadpcm.c: $(LIBDRAGON_SRC)/src/audio/wav64_vadpcm.c
	@mkdir -p $(dir $@)
	sed 's/#define VADPCM_REFERENCE_DECODER     0/#define VADPCM_REFERENCE_DECODER     1/' $< > $@
$(BUILD_DIR)/cref/wav64_vadpcm.o: CFLAGS += -include limits.h -I$(LIBDRAGON_SRC)/src/audio -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include
$(BUILD_DIR)/cref/wav64_vadpcm.o: $(BUILD_DIR)/cref/wav64_vadpcm.c
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -o $@ $<
$(BUILD_DIR)/kof-audio-test-cref.elf: LDFLAGS += $(KOF_AUDIO_LDFLAGS)
$(BUILD_DIR)/kof-audio-test-cref.elf: $(BUILD_DIR)/test/main.o $(BUILD_DIR)/kof_audio.o $(BUILD_DIR)/adpcma.o $(BUILD_DIR)/cref/wav64_vadpcm.o $(OPUS_RSP_O) $(OPUS_DEEMPH_O) $(OPUS_LIB_O)
kof-audio-test-cref.z64: N64_ROM_TITLE = "KOF98 AUDIO CREF"
kof-audio-test-cref.z64: $(BUILD_DIR)/kof-audio-test.dfs

# libdragon's Opus RSP glue with an FFT plan for any CELT mode (tools/patch_opus_rsp.py, docs/AUDIO.md §9.5):
# the music is Opus at 24 kHz in 512-sample frames, whose IMDCT libdragon's two fixed plans (48 kHz / 960) do not cover.
# Linked before libdragon.a, it takes the place of the archive's libopus_rsp.o.
$(BUILD_DIR)/opus/libopus_rsp.c: $(LIBDRAGON_SRC)/src/audio/libopus_rsp.c $(ROOT)/tools/patch_opus_rsp.py
	@mkdir -p $(dir $@)
	python3 $(ROOT)/tools/patch_opus_rsp.py $< $@
# libdragon's libopus (the CELT decoder in C) with tools/patch_libopus.py's changes, linked before libdragon.a in
# place of its libopus.o: the same code without the pattern fill of every local (libdragon's
# -ftrivial-auto-var-init=pattern; libopus reads no variable before writing it) and hand-optimized hot routines with
# the same output bit for bit (test/opus_bench.c: the PCM hash of whole songs)
$(BUILD_DIR)/opuslib/libopus.c: $(LIBDRAGON_SRC)/src/audio/libopus.c $(wildcard $(LIBDRAGON_SRC)/src/audio/opus/*) $(ROOT)/tools/patch_libopus.py
	@mkdir -p $(dir $@)
	python3 $(ROOT)/tools/patch_libopus.py $(LIBDRAGON_SRC)/src/audio $(dir $@)
$(OPUS_LIB_O): CFLAGS += -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -ftrivial-auto-var-init=uninitialized -include malloc.h $(OPUS_LIB_CFLAGS)
$(OPUS_LIB_O): $(BUILD_DIR)/opuslib/libopus.c $(ROOT)/tools/patch_libopus.py $(ROOT)/tools/opus_text_order.py
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -o $@ $<
	python3 $(ROOT)/tools/opus_text_order.py $(N64_OBJCOPY) $(N64_OBJDUMP) 0 $@
$(OPUS_RSP_O): CFLAGS += -I$(LIBDRAGON_SRC)/src/audio -I$(LIBDRAGON_SRC)/src -I$(LIBDRAGON_SRC)/include -Wno-error -Wno-all
$(OPUS_RSP_O): $(BUILD_DIR)/opus/libopus_rsp.c $(ROOT)/tools/opus_text_order.py
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -o $@ $<
	python3 $(ROOT)/tools/opus_text_order.py $(N64_OBJCOPY) $(N64_OBJDUMP) 5000 $@

# Cost of the whole YM2610 on the N64 CPU: MAME 0.264's ymfm, unmodified,
# driven by a song's register log (tools/ym2610_replay.py).
#   make -C src/audio kof-ym-test.z64 YM_SONG=m32 YMFM_SRC=<mame0264>/3rdparty/ymfm/src
YMFM_SRC ?= /home/user/ws-anim-tools/mame0264/3rdparty/ymfm/src
YM_SONG ?= m32
$(BUILD_DIR)/ymfm/%.o: $(YMFM_SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) -c $(CXXFLAGS) -Wno-error -o $@ $<
$(BUILD_DIR)/test/ym_cost.o: CXXFLAGS += -I$(YMFM_SRC) -Wno-error
$(BUILD_DIR)/ymfs/ym/vrom.bin: $(ROOT)/build/ym/vrom_full.bin
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/ymfs/ym/schedule.bin: $(ROOT)/build/ym/$(YM_SONG)/schedule.bin
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/kof-ym-test.dfs: $(BUILD_DIR)/ymfs/ym/vrom.bin $(BUILD_DIR)/ymfs/ym/schedule.bin
$(BUILD_DIR)/kof-ym-test.dfs: N64_MKDFS_ROOT = $(BUILD_DIR)/ymfs
$(BUILD_DIR)/kof-ym-test.elf: $(BUILD_DIR)/test/ym_cost.o $(addprefix $(BUILD_DIR)/ymfm/,ymfm_adpcm.o ymfm_ssg.o)
kof-ym-test.z64: N64_ROM_TITLE = "KOF98 YM TEST"
kof-ym-test.z64: $(BUILD_DIR)/kof-ym-test.dfs

# The same measurement with src/audio/ym2610.c (C translation, exact
# shortcuts), checked against the same host replay.
#   make -C src/audio kof-ymc-test.z64 YM_SONG=m32
$(BUILD_DIR)/ym2610.o: CFLAGS += -ftrivial-auto-var-init=uninitialized
$(BUILD_DIR)/kof-ymc-test.elf: $(BUILD_DIR)/test/ym_c_cost.o $(BUILD_DIR)/ym2610.o
kof-ymc-test.z64: N64_ROM_TITLE = "KOF98 YM C TEST"
kof-ymc-test.z64: $(BUILD_DIR)/kof-ym-test.dfs
# The FM split by events (ym2610_generate_ev + engine model), same check.
$(BUILD_DIR)/kof-ymev-test.elf: $(BUILD_DIR)/test/ym_ev_cost.o $(BUILD_DIR)/ym2610.o
kof-ymev-test.z64: N64_ROM_TITLE = "KOF98 YM EV TEST"
kof-ymev-test.z64: $(BUILD_DIR)/kof-ym-test.dfs
# The engine on the RSP too (rsp_fmeng.S + rsp_fmv.S).
$(BUILD_DIR)/kof-ymrspe-test.elf: $(BUILD_DIR)/test/ym_rspe_cost.o $(BUILD_DIR)/ym2610.o $(BUILD_DIR)/rsp/rsp_fmv.o $(BUILD_DIR)/rsp/rsp_fmeng.o
kof-ymrspe-test.z64: N64_ROM_TITLE = "KOF98 YM RSPE TEST"
kof-ymrspe-test.z64: $(BUILD_DIR)/kof-ym-test.dfs
# per-part timing: make clean, then make kof-ymc-test.z64 YM_PROFILE=1
ifeq ($(YM_PROFILE),1)
CFLAGS += -DYM2610_PROFILE
endif

# The same with the FM output stage on the RSP (src/audio/rsp/rsp_fm.S).
#   make -C src/audio kof-ymrsp-test.z64 YM_SONG=m32
# n64.mk's RSP rule derives the symbol names from the object path, which
# has '-' here (objcopy turns them into '_'): same steps, run in the object
# directory with relative names.
$(BUILD_DIR)/rsp/%.o: $(CURDIR)/rsp/%.S
	@mkdir -p $(dir $@)
	@echo "    [RSP] $<"
	$(N64_CC) $(RSPASFLAGS) -L$(N64_LIBDIR) -nostartfiles -Wl,-Trsp.ld -Wl,--gc-sections -o $(dir $@)$*.elf $<
	cd $(dir $@) && $(N64_OBJCOPY) -O binary -j .text $*.elf $*.text.bin && \
	  $(N64_OBJCOPY) -O binary -j .data $*.elf $*.data.bin && \
	  $(N64_OBJCOPY) -I binary -O elf32-bigmips -B mips4300 \
	    --redefine-sym _binary_$*_text_bin_start=$*_text_start \
	    --redefine-sym _binary_$*_text_bin_end=$*_text_end \
	    --redefine-sym _binary_$*_text_bin_size=$*_text_size \
	    --set-section-alignment .data=8 --rename-section .text=.data $*.text.bin $*.text.o && \
	  $(N64_OBJCOPY) -I binary -O elf32-bigmips -B mips4300 \
	    --redefine-sym _binary_$*_data_bin_start=$*_data_start \
	    --redefine-sym _binary_$*_data_bin_end=$*_data_end \
	    --redefine-sym _binary_$*_data_bin_size=$*_data_size \
	    --set-section-alignment .data=8 --rename-section .text=.data $*.data.bin $*.data.o && \
	  $(N64_SIZE) -G $*.elf && $(N64_LD) -relocatable $*.text.o $*.data.o -o $*.o
$(BUILD_DIR)/kof-ymrsp-test.elf: $(BUILD_DIR)/test/ym_rsp_cost.o $(BUILD_DIR)/ym2610.o $(BUILD_DIR)/rsp/rsp_fm.o
kof-ymrsp-test.z64: N64_ROM_TITLE = "KOF98 YM RSP TEST"
kof-ymrsp-test.z64: $(BUILD_DIR)/kof-ym-test.dfs
# vector version (rsp_fmv.S)
$(BUILD_DIR)/test/ym_rspv_cost.o: $(CURDIR)/test/ym_rsp_cost.c
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -DFM_VEC -o $@ $<
$(BUILD_DIR)/kof-ymrspv-test.elf: $(BUILD_DIR)/test/ym_rspv_cost.o $(BUILD_DIR)/ym2610.o $(BUILD_DIR)/rsp/rsp_fmv.o
kof-ymrspv-test.z64: N64_ROM_TITLE = "KOF98 YM RSPV TEST"
kof-ymrspv-test.z64: $(BUILD_DIR)/kof-ym-test.dfs

# The recompiled Z80 driver (tools/recompz80.py) replaying a MAME trace
# window (tools/z80_replay_pack.py) on the N64 CPU: checked against MAME's
# end state, cost per emulated second.
#   make -C src/audio kof-z80-test.z64 Z80_FS=<dir with z80/m1.bin, z80/replay.bin>
Z80_GEN ?= $(ROOT)/build/z80/gen/kof98_z80.c
Z80_FS ?= $(ROOT)/build/z80/n64fs
# Z80_OPT: extra flags. Default: fetches from the generated constant copy of
# the fixed ROM (fold to constants in fast runs, where the PC is known) and
# every MAME body and helper inlined, so they see that PC; the banked windows
# through a 32-line (8 KB) cache of m1 read from the cartridge
# (Z80_M1_CACHE) instead of 256 KB in RDRAM.
Z80_OPT ?= -DZ80_CODE_CONST '-DZ80_OP_ATTR=inline __attribute__((always_inline))' \
	--param large-function-growth=10000 --param inline-unit-growth=10000 -DZ80_M1_CACHE=32
$(BUILD_DIR)/z80/z80_cost.o: $(ROOT)/src/z80/test/z80_cost.c $(Z80_GEN) $(ROOT)/src/z80/z80_core.h $(ROOT)/src/z80/z80_rt.h
	@mkdir -p $(dir $@)
	$(CC) -c $(CFLAGS) -ftrivial-auto-var-init=uninitialized -Wno-error -Wno-unused-function -Wno-unused-label \
	  $(Z80_OPT) -I$(ROOT)/src/z80 '-DZ80_SYS_H="z80_rt.h"' '-DZ80_GEN="$(Z80_GEN)"' -o $@ $<
$(BUILD_DIR)/kof-z80-test.dfs: $(Z80_FS)/z80/m1.bin $(Z80_FS)/z80/replay.bin
$(BUILD_DIR)/kof-z80-test.dfs: N64_MKDFS_ROOT = $(Z80_FS)
$(BUILD_DIR)/kof-z80-test.elf: $(BUILD_DIR)/z80/z80_cost.o
kof-z80-test.z64: N64_ROM_TITLE = "KOF98 Z80 TEST"
kof-z80-test.z64: $(BUILD_DIR)/kof-z80-test.dfs

# The music loop and its CPU (test/music_loop.c), with a song packed by tools/pack_music.py.
#   make -C src/audio kof-music-test.z64 MUSIC=22 MUSIC_DIR=build/audio/opus32
MUSIC ?= 22
MUSIC_DIR ?= $(ROOT)/filesystem/audio
$(BUILD_DIR)/musicfs/audio/m$(MUSIC).%: $(MUSIC_DIR)/m$(MUSIC).%
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/musicfs/audio/%: $(ROOT)/filesystem/audio/%
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/kof-music-test.dfs: $(addprefix $(BUILD_DIR)/musicfs/audio/,index.bin vrom.bin m$(MUSIC).wav64 $(if $(wildcard $(MUSIC_DIR)/m$(MUSIC).loop),m$(MUSIC).loop) $(if $(wildcard $(MUSIC_DIR)/m$(MUSIC).ref),m$(MUSIC).ref))
$(BUILD_DIR)/kof-music-test.dfs: N64_MKDFS_ROOT = $(BUILD_DIR)/musicfs
$(BUILD_DIR)/test/music_loop.o: CFLAGS += -DMUSIC=0x$(MUSIC) $(if $(MUSIC_PROFILE),-DMUSIC_PROFILE) $(if $(MUSIC_NATIVE),-DMUSIC_NATIVE) $(if $(MUSIC_DUMP),-DMUSIC_DUMP) $(if $(MUSIC_MIXER_CHECK),-DMUSIC_MIXER_CHECK) $(if $(wildcard $(MUSIC_DIR)/m$(MUSIC).ref),-DMUSIC_DECODE_CHECK)
$(BUILD_DIR)/kof-music-test.elf: LDFLAGS += $(KOF_AUDIO_LDFLAGS)
$(BUILD_DIR)/kof-music-test.elf: $(BUILD_DIR)/test/music_loop.o $(BUILD_DIR)/kof_audio.o $(BUILD_DIR)/adpcma.o $(OPUS_RSP_O) $(OPUS_DEEMPH_O) $(OPUS_LIB_O)
# the decoder's waits for the RSP (rspq_wait from libopus_rsp.c), counted by music_loop.c
kof-music-test.z64: LDFLAGS += --wrap rspq_wait
kof-music-test.z64: N64_ROM_TITLE = "KOF98 MUSIC TEST"
kof-music-test.z64: $(BUILD_DIR)/kof-music-test.dfs
# with libdragon's C reference VADPCM decoder (ares' RSP VADPCM decode is wrong, §6)
$(BUILD_DIR)/kof-music-test-cref.elf: LDFLAGS += $(KOF_AUDIO_LDFLAGS)
$(BUILD_DIR)/kof-music-test-cref.elf: $(BUILD_DIR)/test/music_loop.o $(BUILD_DIR)/kof_audio.o $(BUILD_DIR)/adpcma.o $(BUILD_DIR)/cref/wav64_vadpcm.o $(OPUS_RSP_O) $(OPUS_DEEMPH_O) $(OPUS_LIB_O)
kof-music-test-cref.z64: N64_ROM_TITLE = "KOF98 MUSIC CREF"
kof-music-test-cref.z64: $(BUILD_DIR)/kof-music-test.dfs

# Opus decode only, bit-exact hash and CPU per song (test/opus_bench.c): m21, m22 and m2E from OPUS_BENCH_DIR
# (tools/pack_music.py output). OPUS_LIB=1 links the libopus of tools/patch_libopus.py instead of libdragon's.
OPUS_BENCH_DIR ?= $(ROOT)/build/audio/opus24
OPUS_BENCH_SONGS = m21 m22 m2E
$(BUILD_DIR)/benchfs/audio/%.wav64: $(OPUS_BENCH_DIR)/%.wav64
	@mkdir -p $(dir $@)
	cp $< $@
$(BUILD_DIR)/kof-opus-bench.dfs: $(addprefix $(BUILD_DIR)/benchfs/audio/,$(addsuffix .wav64,$(OPUS_BENCH_SONGS)))
$(BUILD_DIR)/kof-opus-bench.dfs: N64_MKDFS_ROOT = $(BUILD_DIR)/benchfs
$(BUILD_DIR)/test/opus_bench.o: CFLAGS += $(if $(OPUS_BENCH_CPU_DEEMPH),-DOPUS_BENCH_CPU_DEEMPH) $(if $(OPUS_BENCH_PROFILE),-DOPUS_BENCH_PROFILE) $(if $(OPUS_BENCH_IMDCT),-DOPUS_BENCH_IMDCT) $(if $(OPUS_BENCH_ONLY),'-DOPUS_BENCH_SONGS="$(OPUS_BENCH_ONLY)"')
$(BUILD_DIR)/kof-opus-bench.elf: LDFLAGS += --sort-section=name
$(BUILD_DIR)/kof-opus-bench.elf: $(BUILD_DIR)/test/opus_bench.o $(OPUS_RSP_O) $(OPUS_DEEMPH_O) $(if $(OPUS_LIB),$(OPUS_LIB_O))
kof-opus-bench.z64: N64_ROM_TITLE = "KOF98 OPUS BENCH"
kof-opus-bench.z64: $(BUILD_DIR)/kof-opus-bench.dfs

clean:
	rm -rf $(BUILD_DIR) kof-audio-test.z64 kof-audio-test-cref.z64 kof-ym-test.z64 kof-ymc-test.z64 kof-z80-test.z64 kof-ymrsp-test.z64 kof-ymrspv-test.z64 kof-ymev-test.z64 kof-ymrspe-test.z64
.PHONY: all clean
