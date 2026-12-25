/* tools/icache/ic.c (tools/icache_layout.py, host): from ares-cprof's line trace (int-tools/ares-cprof, ARES_CPROF_ITRACE)
 * (u32 LE, physical address / 32, one per entry into a 32-byte line; the VR4300's I-cache: 16 KB direct-mapped,
 * 512 lines of 32 bytes, as ares models it)
 *   ic sim TRACE [MAP]        direct-mapped 16 KB / 32 B simulation; MAP (binary u32 pairs old,new line) relocates
 *                             lines; prints fills, and with IC_PER=file the fills per (old) line as text
 *   ic trg TRACE HOT DEPTH    the temporal relationship graph of the lines in HOT (text, one line number each):
 *                             w(a,b) += 1 for each distinct hot line b referenced between two references to a, among the
 *                             DEPTH most recent distinct hot lines; prints "a b w" (a < b, summed both ways)
 * and from its data trace (ARES_CPROF_DTRACE: first the D-cache at the window's start, 512 u32, line i's address / 16
 * in bits 0-26, bit 30 valid, bit 31 dirty; then a u32 LE per CPU::read/write after translation, bits 0-26 the
 * physical address / 16, bit 31 a store, bit 27 not cached (skipped); bit 30 a CACHE instruction on the D-cache, its
 * op >> 2 & 7 in bits 27-29), the VR4300's D-cache as ares models it (cpu/dcache.cpp, interpreter-ipu.cpp CACHE): 8 KB
 * direct-mapped, 512 lines of 16 bytes, a miss writes the line back if it is dirty and fills it (stores too):
 *   ic dsim TRACE [S,E,D...]   fills and write-backs; each S,E,D (hex, in 16-byte lines) moves the lines S..E-1 by D
 *   ic dscan TRACE K S,E,D...  the same for D_K + j, j = 0..511 (every address mod 8 KB of region K): "j fills wb" */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static uint32_t *rd(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); long s = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *b = malloc(s); if (fread(b, 1, s, f) != (size_t)s) exit(1); fclose(f); *n = s / 4; return b;
}
#define NL (1u << 23)   /* lines of 8 MB of RDRAM */
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    size_t n; uint32_t *t = rd(argv[2], &n);
    if (!strcmp(argv[1], "sim")) {
        uint32_t *rel = 0;
        if (argc > 3) {
            size_t m; uint32_t *mp = rd(argv[3], &m);
            rel = malloc(NL * 4); for (uint32_t i = 0; i < NL; i++) rel[i] = i;
            for (size_t i = 0; i + 1 < m; i += 2) if (mp[i] < NL) rel[mp[i]] = mp[i + 1];
        }
        uint32_t tag[512]; for (int i = 0; i < 512; i++) tag[i] = 0xffffffffu;
        uint32_t *per = getenv("IC_PER") ? calloc(NL, 4) : 0;
        uint64_t fills = 0;
        for (size_t i = 0; i < n; i++) {
            uint32_t o = t[i] & (NL - 1), l = rel ? rel[o] : o, s = l & 511;
            if (tag[s] != l) { tag[s] = l; fills++; if (per) per[o]++; }
        }
        printf("entries %zu fills %llu\n", n, (unsigned long long)fills);
        if (per) { FILE *f = fopen(getenv("IC_PER"), "w"); for (uint32_t i = 0; i < NL; i++) if (per[i]) fprintf(f, "%x %u\n", i, per[i]); fclose(f); }
        return 0;
    }
    if (!strcmp(argv[1], "dsim") || !strcmp(argv[1], "dscan")) {
        int scan = !strcmp(argv[1], "dscan"), k = scan ? atoi(argv[3]) : -1, a0 = scan ? 4 : 3, nr = argc - a0;
        uint32_t rs[16], re[16]; int32_t rd[16]; long cops[8] = {0};
        if (nr > 16 || (scan && (k < 0 || k >= nr))) return 2;
        for (int r = 0; r < nr; r++) if (sscanf(argv[a0 + r], "%x,%x,%x", &rs[r], &re[r], (uint32_t *)&rd[r]) != 3) return 2;
        /* consecutive accesses to one line are hits that change nothing but the dirty bit (a store among them): one
           entry each, wherever the line goes; the uncached ones go */
        if (n < 512) return 2;
        uint32_t hd[512]; memcpy(hd, t, sizeof hd);   /* the state at the start; moved with its lines, the last kept */
        size_t m = 0; uint32_t prev = 0xffffffffu;
        for (size_t i = 512; i < n; i++) {
            uint32_t e = t[i];
            if (!(e >> 30 & 1) && (e >> 27 & 1)) continue;
            if (!(e >> 30 & 1) && m && !(prev >> 30 & 1) && (prev & 0x7ffffff) == (e & 0x7ffffff)) {
                if (e >> 31) t[m - 1] |= 1u << 31, prev |= 1u << 31;
                continue;
            }
            if (e >> 30 & 1) cops[e >> 27 & 7]++;
            t[m++] = prev = e;
        }
        int j0 = 0, j1 = scan ? 512 : 1; int32_t dk = scan ? rd[k] : 0;
        for (int j = j0; j < j1; j++) {
            if (scan) rd[k] = dk + j;
            uint32_t tag[512] = {0}, val[512] = {0}, dir[512] = {0}; uint64_t fills = 0, wbs = 0;
            for (int i = 0; i < 512; i++) {
                uint32_t l = hd[i] & 0x7ffffff;
                for (int r = 0; r < nr; r++) if (l >= rs[r] && l < re[r]) { l += rd[r]; break; }
                if (!(hd[i] >> 30 & 1) && !(hd[i] >> 31)) continue;
                tag[l & 511] = l >> 8; val[l & 511] = hd[i] >> 30 & 1; dir[l & 511] = hd[i] >> 31;
            }
            for (size_t i = 0; i < m; i++) {
                uint32_t e = t[i], l = e & 0x7ffffff;
                for (int r = 0; r < nr; r++) if (l >= rs[r] && l < re[r]) { l += rd[r]; break; }
                uint32_t s = l & 511, tg = l >> 8; int hit = val[s] && tag[s] == tg;
                if (e >> 30 & 1) switch (e >> 27 & 7) {
                    case 0: if (val[s] && dir[s]) wbs++, dir[s] = 0; val[s] = 0; break;       /* index write back invalidate */
                    case 1: break;                                                            /* index load tag */
                    case 2: val[s] = 0; dir[s] = 0; break;               /* index store tag: TagLo is not in the trace, taken as 0 */
                    case 3: if (!hit && dir[s]) wbs++; tag[s] = tg; val[s] = 1; dir[s] = 1; break;   /* create dirty excl. */
                    case 4: if (hit) val[s] = 0, dir[s] = 0; break;                           /* hit invalidate */
                    case 5: if (hit) { if (dir[s]) wbs++; dir[s] = 0; val[s] = 0; } break;    /* hit write back invalidate */
                    case 6: if (hit && dir[s]) wbs++, dir[s] = 0; break;                      /* hit write back */
                    default: break;
                } else {
                    if (!hit) { if (val[s] && dir[s]) wbs++; tag[s] = tg; val[s] = 1; dir[s] = 0; fills++; }
                    if (e >> 31) dir[s] = 1;
                }
            }
            if (scan) printf("%d %llu %llu\n", j, (unsigned long long)fills, (unsigned long long)wbs);
            else printf("entries %zu (%zu after joining) fills %llu wb %llu cache ops %ld %ld %ld %ld %ld %ld %ld\n", n, m,
                        (unsigned long long)fills, (unsigned long long)wbs, cops[0], cops[1], cops[2], cops[3], cops[4],
                        cops[5], cops[6]);
        }
        return 0;
    }
    if (!strcmp(argv[1], "trg")) {
        int32_t *idx = malloc(NL * 4); memset(idx, 0xff, NL * 4);
        FILE *f = fopen(argv[3], "r"); uint32_t x, nh = 0, *hl = malloc(NL * 4);
        while (fscanf(f, "%x", &x) == 1) if (x < NL && idx[x] < 0) { idx[x] = nh; hl[nh++] = x; }
        fclose(f);
        int depth = atoi(argv[4]);
        uint32_t *w = calloc((size_t)nh * nh, 4);
        /* recency list of hot lines: a move-to-front array */
        uint32_t *st = malloc(nh * 4); int sn = 0; int32_t *pos = malloc(nh * 4); memset(pos, 0xff, nh * 4);
        for (size_t i = 0; i < n; i++) {
            int32_t h = idx[t[i] & (NL - 1)]; if (h < 0) continue;
            int p = pos[h];
            if (p == 0) continue;
            int lim = p < 0 ? 0 : (p < depth ? p : depth);
            if (lim > 0) for (int k = 0; k < lim; k++) w[(size_t)h * nh + st[k]]++;
            /* move to front */
            int from = p < 0 ? sn++ : p;
            for (int k = from; k > 0; k--) { st[k] = st[k - 1]; pos[st[k]] = k; }
            st[0] = h; pos[h] = 0;
        }
        for (uint32_t a = 0; a < nh; a++) for (uint32_t b = a + 1; b < nh; b++) {
            uint32_t v = w[(size_t)a * nh + b] + w[(size_t)b * nh + a];
            if (v) printf("%x %x %u\n", hl[a], hl[b], v);
        }
        return 0;
    }
    return 2;
}
