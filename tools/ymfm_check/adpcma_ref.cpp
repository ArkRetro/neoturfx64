// Reference ADPCM-A output from MAME 0.264's own ymfm code (3rdparty/ymfm,
// BSD-3-Clause, Aaron Giles), compiled unmodified next to this file by
// tools/check_adpcma.py. Reads the concatenated V-ROM and, on stdin, lines
// "start end levelpan" (start/end in 256-byte units as written to the
// registers); for each one, key on channel 0 with total level 0x3F and
// writes to stdout the int16 output of ymfm's adpcm_a_engine::output (left, or right when panned right only)
// after every adpcm_a_engine::clock, until the end-of-sample flag.
#include "ymfm_adpcm.h"
#include <cstdio>
#include <vector>
struct vrom : ymfm::ymfm_interface {
    std::vector<uint8_t> data;
    uint8_t ymfm_external_read(ymfm::access_class, uint32_t a) override { return a < data.size() ? data[a] : 0; }
};
int main(int argc, char **argv) {
    vrom intf;
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); intf.data.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    if (fread(intf.data.data(), 1, intf.data.size(), f) != intf.data.size()) return 1; fclose(f);
    unsigned s, e, lp;
    while (scanf("%x %x %x", &s, &e, &lp) == 3) {
        ymfm::adpcm_a_engine eng(intf, 8);
        eng.reset();
        eng.write(0x01, 0x3f); eng.write(0x08, lp);
        eng.write(0x10, s & 0xff); eng.write(0x18, s >> 8); eng.write(0x20, e & 0xff); eng.write(0x28, e >> 8);
        eng.write(0x00, 0x01);
        std::vector<int16_t> out;
        for (;;) {
            uint32_t eos = eng.clock(1);
            ymfm::ymfm_output<2> o; o.clear(); eng.output(o, 1);
            if (eos) break;
            out.push_back((int16_t)o.data[(lp & 0x80) ? 0 : 1]);   // the panned side
        }
        uint32_t n = out.size(); fwrite(&n, 4, 1, stdout); fwrite(out.data(), 2, n, stdout);
    }
    return 0;
}
