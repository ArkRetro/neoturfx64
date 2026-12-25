/* kof-ym-test.z64 (tools/test_ym_ares.py): cost of the whole YM2610 (FM,
 * SSG, ADPCM-A, ADPCM-B) on the N64 CPU at its native output rate, with MAME
 * 0.264's unmodified ymfm (OPN_FIDELITY_MED as MAME's ym2610_device), driven
 * by the register log of a kof98 song (tools/ym2610_replay.py:
 * rom:/ym/schedule.bin) and reading the V-ROM (rom:/ym/vrom.bin) through a
 * 64 x 256-byte direct-mapped cache filled by PI DMA.
 * Prints, per second of output (55555 samples): CPU time of generate(),
 * DMA misses and two checksums of the int32 outputs (FM L, FM R, SSG) that the
 * host computes from build/ym/<song>/ref.bin. */
#include <libdragon.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ymfm_opn.h"
#include "ymfm_opn.cpp"  /* same TU: its templates (fm_engine_base, opn_registers_base) are used directly below */

static uint32_t vrom_pi;
static uint32_t misses;
static uint8_t cache[64][256] __attribute__((aligned(16)));
static int32_t tags[64];

struct vrom_intf : ymfm::ymfm_interface {
    uint8_t ymfm_external_read(ymfm::access_class, uint32_t a) override {
        uint32_t blk = a >> 8, line = blk & 63;
        if (tags[line] != (int32_t)blk) {
            data_cache_hit_writeback_invalidate(cache[line], 256);
            dma_read(cache[line], vrom_pi + (blk << 8), 256);
            tags[line] = (int32_t)blk; misses++;
        }
        return cache[line][a & 255];
    }
};

/* The same work as ym2610::generate() / clock_fm_and_adpcm() (ymfm_opn.cpp,
 * MAME 0.264), call by call, with the CPU time of each engine measured. */
enum { T_FMCLK, T_FMOUT, T_ADPCMA, T_ADPCMB, T_SSG, T_N };
static uint32_t tsum[T_N];
struct ym2610_prof : ymfm::ym2610 {
    using ymfm::ym2610::ym2610;
    void generate_prof(output_data *output) {
        uint32_t t0, t1;
        if ((m_ssg_resampler.sampindex() + 0) % m_fm_samples_per_output == 0) {
            t0 = TICKS_READ();
            uint32_t env_counter = m_fm.clock(m_fm_mask);
            t1 = TICKS_READ(); tsum[T_FMCLK] += t1 - t0; t0 = t1;
            if (ymfm::bitfield(env_counter, 0, 2) == 0)
                m_eos_status |= m_adpcm_a.clock(0x3f);
            t1 = TICKS_READ(); tsum[T_ADPCMA] += t1 - t0; t0 = t1;
            m_adpcm_b.clock();
            uint8_t live_eos = ((m_adpcm_b.status() & ymfm::adpcm_b_channel::STATUS_EOS) != 0) ? 0x40 : 0x00;
            if (((live_eos ^ m_eos_status) & 0x40) != 0)
                m_eos_status = (m_eos_status & ~0xc0) | live_eos | (live_eos << 1);
            t1 = TICKS_READ(); tsum[T_ADPCMB] += t1 - t0; t0 = t1;
            m_fm.output(m_last_fm.clear(), 1, 32767, m_fm_mask);
            t1 = TICKS_READ(); tsum[T_FMOUT] += t1 - t0; t0 = t1;
            m_adpcm_a.output(m_last_fm, 0x3f);
            t1 = TICKS_READ(); tsum[T_ADPCMA] += t1 - t0; t0 = t1;
            m_adpcm_b.output(m_last_fm, 1);
            m_last_fm.clamp16();
            t1 = TICKS_READ(); tsum[T_ADPCMB] += t1 - t0;
        }
        output->data[0] = m_last_fm.data[0];
        output->data[1] = m_last_fm.data[1];
        t0 = TICKS_READ();
        m_ssg_resampler.resample(output, 1);
        tsum[T_SSG] += TICKS_READ() - t0;
    }
};

static uint8_t *load(const char *path, int *size) {
    FILE *f = fopen(path, "rb"); assertf(f, "%s", path);
    fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc(*size); assertf(b, "malloc %d", *size);
    fread(b, 1, *size, f); fclose(f); return b;
}

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    vrom_pi = dfs_rom_addr("ym/vrom.bin");
    for (int i = 0; i < 64; i++) tags[i] = -1;
    int n; uint8_t *sch = load("rom:/ym/schedule.bin", &n);
    static vrom_intf intf;
    static ym2610_prof chip(intf);
    chip.set_fidelity(ymfm::OPN_FIDELITY_MED);
    chip.reset();
    const uint32_t RATE = 55555;
    uint32_t last = sch[n - 6] | sch[n - 5] << 8 | sch[n - 4] << 16 | (uint32_t)sch[n - 3] << 24;
    uint32_t total = (last / RATE + 1) * RATE;
    debugf("KOF YM TEST writes=%d samples=%lu\n", n / 6, (unsigned long)total);
    int w = 0;
    for (uint32_t sec = 0; sec * RATE < total; sec++) {
        uint32_t ticks = 0; misses = 0; memset(tsum, 0, sizeof tsum);
        int64_t s1 = 0, s2 = 0; int64_t j = 0;
        for (uint32_t s = sec * RATE; s < (sec + 1) * RATE; s++) {
            while (w + 6 <= n) {
                uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
                if (at > s) break;
                chip.write(sch[w + 4], sch[w + 5]); w += 6;
            }
            ymfm::ym2610::output_data o;
            uint32_t t0 = TICKS_READ();
            chip.generate_prof(&o);
            ticks += TICKS_READ() - t0;
            for (int c = 0; c < 3; c++) { j++; s1 += o.data[c]; s2 += (int64_t)o.data[c] * j; }
        }
        debugf("YMSEC %lu us=%lu misses=%lu s1=%lld s2=%lld fmclk=%lu fmout=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ticks), (unsigned long)misses, (long long)s1, (long long)s2,
               (unsigned long)TICKS_TO_US(tsum[T_FMCLK]), (unsigned long)TICKS_TO_US(tsum[T_FMOUT]), (unsigned long)TICKS_TO_US(tsum[T_ADPCMA]),
               (unsigned long)TICKS_TO_US(tsum[T_ADPCMB]), (unsigned long)TICKS_TO_US(tsum[T_SSG]));
    }
    debugf("KOF YM TEST DONE\n");
    for (;;) {}
}
