# P3 test cartridge (docs/P3_SONIDO.md 4): make -f tools/p3test.mk P3_PACK=build/audio/p3/pack P3_RUN=build/audio/p3/phase1
# rom:/p3/ holds tools/p3_pack.py's WAV64s and index.bin, rom:/p3test/seq.bin tools/p3_seq.py's writes of the run
# (ROM-derived: build/p3test/romfs is never in git).
BUILD_DIR = build/p3test
include $(N64_INST)/include/n64.mk
P3_PACK ?= build/audio/p3/pack
P3_RUN ?= build/audio/p3/phase1
N64_CFLAGS += -Isrc -O2 $(if $(P3_LOOPCHK),-DP3_LOOPCHK)
all: p3test.z64
$(BUILD_DIR)/romfs/p3test/seq.bin: $(P3_RUN)/debug.log tools/p3_seq.py
	@mkdir -p $(BUILD_DIR)/romfs/p3 $(dir $@)
	cp $(P3_PACK)/wav64/*.wav64 $(P3_PACK)/wav64/index.bin $(BUILD_DIR)/romfs/p3/
	python3 -I tools/p3_seq.py $(P3_RUN) $@
$(BUILD_DIR)/p3test.dfs: N64_MKDFS_ROOT := $(BUILD_DIR)/romfs
$(BUILD_DIR)/p3test.dfs: $(BUILD_DIR)/romfs/p3test/seq.bin
$(BUILD_DIR)/p3test.elf: $(BUILD_DIR)/src/p3test.o $(BUILD_DIR)/src/audio/p3_sound.o
p3test.z64: N64_ROM_TITLE = "P3 SOUND TEST"
p3test.z64: $(BUILD_DIR)/p3test.dfs
clean:
	rm -rf $(BUILD_DIR) p3test.z64
.PHONY: all clean
