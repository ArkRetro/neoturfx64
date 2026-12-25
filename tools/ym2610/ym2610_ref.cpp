// Reference YM2610 output from MAME 0.264's own ymfm code (3rdparty/ymfm,
// BSD-3-Clause, Aaron Giles), compiled unmodified next to this file by
// tools/ym2610_replay.py. Same configuration as MAME's ym2610_device:
// OPN_FIDELITY_MED (ymfm_mame.h SSG_FIDELITY), so one output sample per
// clock/144 (55555 Hz at 8 MHz) with the SSG resampled 2:9; ADPCM-A and
// ADPCM-B both read the V-ROM (kof98 has no separate ADPCM-B region,
// ymopn.cpp device_start).
//   ym2610_ref VROM SCHEDULE TOTAL_SAMPLES > out.bin
// SCHEDULE: records of u32 sample index, u8 port (0-3), u8 data (little
// endian, 6 bytes): before generating sample `index`, write(port, data).
// Output: per sample, three int32 (FM+ADPCM left, right, SSG).
#include "ymfm_opn.h"
#include <cstdio>
#include <vector>
struct vrom : ymfm::ymfm_interface {
    std::vector<uint8_t> data;
    uint8_t ymfm_external_read(ymfm::access_class, uint32_t a) override { return a < data.size() ? data[a] : 0; }
};
static std::vector<uint8_t> load(const char *p) {
    FILE *f = fopen(p, "rb"); std::vector<uint8_t> v; if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    if (fread(v.data(), 1, v.size(), f) != v.size()) v.clear(); fclose(f); return v;
}
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    vrom intf; intf.data = load(argv[1]);
    std::vector<uint8_t> sch = load(argv[2]);
    uint32_t total = strtoul(argv[3], nullptr, 0);
    ymfm::ym2610 chip(intf);
    chip.set_fidelity(ymfm::OPN_FIDELITY_MED);
    chip.reset();
    size_t w = 0;
    std::vector<int32_t> out; out.reserve(3 * 65536);
    for (uint32_t s = 0; s < total; s++) {
        while (w + 6 <= sch.size()) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at > s) break;
            chip.write(sch[w + 4], sch[w + 5]); w += 6;
        }
        ymfm::ym2610::output_data o; chip.generate(&o, 1);
        out.push_back(o.data[0]); out.push_back(o.data[1]); out.push_back(o.data[2]);
        if (out.size() >= 3 * 65536) { fwrite(out.data(), 4, out.size(), stdout); out.clear(); }
    }
    fwrite(out.data(), 4, out.size(), stdout);
    return 0;
}
