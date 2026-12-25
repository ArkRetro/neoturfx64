/* nat_pics.c (nathost built with -DNAT_PICS; tools/check_native.sh NATIVE_PICS=FILE): every frame's picture as the
 * N64 builds it today, on the host (docs/ARQ_NATIVA.md 5, step 4). Owner: lane A.
 * At each frame end (NEO.frame_end) the picture is built as src/kof_main.c builds it: the frame's start from
 * nhw_frame_state with the VRAM in place (nhw_frame_vram_inplace), the auto-animation counter at the frame's end
 * (hw->aa_counter), a band of rows per fix source (kof_main.c band_rows: the latch's bit 5 by line), each through
 * src/lspc.c's lspc_build (the rectangles the RDP draws; tools/test_lspc.c) on a copy of the start, the log applied
 * to NEO.vram again at the end. The rectangles are drawn as the RDP samples them (s and t clamped to the tile:
 * src/rdp_lspc.c SET_TILE) into a 320x224 picture of pens (palette index, 0xfff where nothing is drawn). One line
 * per frame into FILE: the frame number and the CRC-32 of the pens (little-endian uint16, row by row).
 * NATHOST_PICS_MAME=FILE3 (tools/pics_mame.py): MAME's pictures by frame; those frames are also coloured as
 * test_lspc.c colours them (palette and latch entries of line L seen from row L - 16 on; the latch's bit 7 the
 * palette bank, bit 0 the shadow: neogeo.cpp's systemlatch) through palette_lut.bin and compared (CRC-32 of the
 * RGB888 rows), the frames that differ counted.
 * NATHOST_PICS_REF=FILE2: a previous run's FILE; the frames whose CRC differs are counted (first 20 printed).
 * Data (ROM-derived, make GAME=pulstar game-romfs): build/$GAME/blk/sprites.raw (CI4 tiles, 128 bytes),
 * build/$GAME/blk/fix.bin (the cartridge's 4096 fix tiles, then the BIOS's), build/$GAME/blk/zoomy.bin. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"
#include "lspc.h"

#define WMAX 65535
#define RMAX 200000
static lspc_write_t wbuf[WMAX];
static uint16_t v[0x8800];
static uint8_t *spr, *fix, *zoomy, blank[2][512];
static size_t nspr;
static lspc_rect_t rects[RMAX];
static uint16_t idx[LSPC_SCREEN_H][LSPC_SCREEN_W];
static FILE *out, *ref;
static int nrect;
static bool run_sink(void *ctx, const lspc_run_t *u, int n) {   /* tools/test_lspc.c ref_sink */
    (void)ctx;
    for (; n; n--, u++) {
        lspc_piece_t p[LSPC_MAX_PIECES]; int np = lspc_run_pieces(u, p);
        for (int i = 0; i < np; i++) { if (nrect == RMAX) return false; rects[nrect++] = lspc_piece_rect(u, p + i); }
    }
    return true;
}
static uint64_t frames, lost, bad, nolog, mame_n, mame_bad;
static uint8_t *lut;
static uint32_t *mame_crc; static uint8_t *mame_has; static uint64_t mame_max;
static uint16_t pal[0x2000];
static int flat;   /* NAT_PICS_FLAT (old mode) */
static uint8_t rgb[LSPC_SCREEN_H * LSPC_SCREEN_W * 3];

static uint8_t *load(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); size_t k = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(k ? k : 1); if (fread(b, 1, k, f) != k) exit(2); fclose(f);
    if (n) *n = k; return b;
}
static uint32_t crc_tab[256];
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = ~0u;
    while (n--) c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}
/* rows r0..r1-1 of the picture into idx: the VRAM sv (copied) with the log w (lines) through lspc, a build per band
 * of rows with one fix source (kof_main.c band_rows: the latch's bit 5 at line row + 16) */
static void build_rows(const uint16_t *sv, const lspc_state_t *s0, const lspc_write_t *w, int nw, int r0, int r1, uint64_t f) {
    uint8_t src[LSPC_SCREEN_H]; unsigned latch = NEO.snap_latch; int wi = 0;
    for (int y = 0; y < LSPC_SCREEN_H; y++) {
        for (; wi < nw && w[wi].line <= y + LSPC_FIRST_LINE; wi++)
            if (w[wi].kind == LSPC_W_LATCH && w[wi].addr == 5) latch = (latch & ~0x20u) | ((w[wi].data & 1) ? 0x20u : 0);
        src[y] = (latch >> 5) & 1;
    }
    for (int b0 = r0, b1; b0 < r1; b0 = b1) {
        for (b1 = b0 + 1; b1 < r1 && src[b1] == src[b0]; b1++) ;
        memcpy(v, sv, sizeof v);
        lspc_state_t st = *s0; st.vram = v; st.fix_source = src[b0]; st.follows = 0; st.fix_known = 0;
        /* NAT_PICS_PATH=N: lspc_build_path's path N (0 the line path, -1 as the N64 chooses) with the runs worked out
         * on the CPU, instead of lspc_build (the jobs) */
        const char *pp = getenv("NAT_PICS_PATH"); int nr;
        if (pp && *pp) { nrect = 0; nr = lspc_build_path(&st, w, nw, zoomy, (uint32_t)(nspr / 128) - 1, blank[st.fix_source ? 0 : 1], run_sink, NULL, NULL, atoi(pp)); if (nr >= 0) nr = nrect; }
        else nr = lspc_build(&st, w, nw, zoomy, (uint32_t)(nspr / 128) - 1, blank[st.fix_source ? 0 : 1], rects, RMAX);
        if (nr < 0) { fprintf(stderr, "nat_pics: frame %llu: too many rectangles\n", (unsigned long long)f); exit(2); }
        for (int k = 0; k < nr; k++) {
            const lspc_rect_t *r = &rects[k];
            const uint8_t *t = r->fix ? fix + ((st.fix_source ? 0 : 4096) + r->code) * 32 : spr + (size_t)r->code * 128;
            int pitch = r->fix ? 4 : 8;
            for (int y = r->y0; y < r->y1; y++) for (int x = r->x0; x < r->x1; x++) {
                if (x < 0 || x >= LSPC_SCREEN_W || y < b0 || y >= b1) continue;
                /* the RDP's tile descriptors clamp s and t to the tile (src/rdp_lspc.c SET_TILE: cs, ct) */
                int s = r->s0 + r->dsdx * (x - r->x0), tt = r->t0 + r->dtdy * (y - r->y0), lim = r->fix ? 7 : 15;
                s = s < 0 ? 0 : s > lim ? lim : s; tt = tt < 0 ? 0 : tt > lim ? lim : tt;
                int c = t[tt * pitch + s / 2]; c = (s & 1) ? c & 15 : c >> 4;
                if (c) idx[y][x] = (uint16_t)(r->pal * 16 + c);
            }
        }
    }
}
static uint64_t bands_live;
#ifdef NHW_LIVE
/* live VRAM (nhw.c NHW_LIVE, docs/ARQ_NATIVA.md 3.2): the rows from nhw_live_rows to rows - 1 from the VRAM as it is
 * now, on a copy with the logged SCB3 writes undone, through lspc with the whole log (palette, latch, mode and those
 * SCB3 writes, lines already: nhw.h NHW_LOG_STAMP), as nhw_frame_state and kof_main.c's bands take it. The
 * auto-animation counter is the one of the frame's end (kof_main.c), worked out ahead as nhw.c aa_until does. */
static uint16_t sv[0x8800]; static int live_flat;
static void live_rows(int rows) {
    if (rows > LSPC_SCREEN_H) rows = LSPC_SCREEN_H;
    if (rows <= nhw_live_rows) return;
    if (!nhw_live_rows) lspc_pre_reset();   /* (the frame's first build: kof_main.c) */
    int nw = nhw_h.nw;   /* (NEO.nw is set at the frame's end) */
    memcpy(sv, NEO.vram, sizeof sv);
    for (int i = nw - 1; i >= 0; i--) if (wbuf[i].kind == LSPC_W_VRAM) sv[wbuf[i].addr] = wbuf[i].old;
    lspc_state_t s0 = { sv, NEO.aa_counter, NEO.snap_aa_disabled, NEO.snap_fix, 0, 0, 0, 0, 0, {0}, 0 };
    uint8_t fr = NEO.aa_frame;   /* nhw.c aa_until(frame_at) */
    for (uint64_t t = NEO.next_aa; t <= nhw_h.frame_at; t += NEO_FRAME_CYCLES) { if (fr == 0) { fr = NEO.aa_speed; s0.aa_counter++; } else fr--; }
    { const char *d = getenv("NAT_PICS_SV"); char *e;   /* NAT_PICS_SV=FRAME:ROWS:FILE (diagnostic): that band's VRAM and log */
      if (d && *d && strtoull(d, &e, 10) == NEO.frame_no && *e == ':' && strtol(e + 1, &e, 10) == rows && *e == ':') {
          FILE *df = fopen(e + 1, "wb"); if (df) { fwrite(sv, 2, 0x8800, df); fwrite(wbuf, sizeof *wbuf, (size_t)nw, df); fclose(df); } } }
    if (live_flat) {
        /* NAT_PICS_FLAT=1 with live VRAM (docs/ARQ_NATIVA.md 8.6): the one-pass renderer's bands. The logged SCB3
         * writes split the band: rows before a write's line L take the word before it, rows after it the word after
         * it, and the row of L both (the parse before it, the draw after it: lspc.c build_lines), here lspc with
         * only that line's entries. Each other piece is one pass from one VRAM, with no VRAM entry */
        static lspc_write_t wf[65536];
        int cur = nhw_live_rows;
        for (int i = 0; ; ) {
            while (i < nw && (wbuf[i].kind != LSPC_W_VRAM || wbuf[i].line - LSPC_FIRST_LINE < cur)) i++;
            int L = i < nw ? wbuf[i].line : LSPC_FIRST_LINE + rows + 1, R = L - LSPC_FIRST_LINE;
            if (R > rows) R = rows;
            memcpy(sv, NEO.vram, sizeof sv);   /* the words before line L: the entries from L on undone */
            for (int j = nw - 1; j >= 0; j--) if (wbuf[j].kind == LSPC_W_VRAM && wbuf[j].line >= L) sv[wbuf[j].addr] = wbuf[j].old;
            int k = 0;
            for (int j = 0; j < nw; j++) if (wbuf[j].kind != LSPC_W_VRAM) wf[k++] = wbuf[j];
            if (R > cur) build_rows(sv, &s0, wf, k, cur, R, NEO.frame_no);
            if (R >= rows) break;
            k = 0;   /* the row of L: its parse with the words before, its draw with that line's writes */
            for (int j = 0; j < nw; j++) if (wbuf[j].kind != LSPC_W_VRAM || wbuf[j].line == L) wf[k++] = wbuf[j];
            build_rows(sv, &s0, wf, k, R, R + 1, NEO.frame_no);
            cur = R + 1;
            while (i < nw && (wbuf[i].kind != LSPC_W_VRAM || wbuf[i].line <= L)) i++;
        }
    } else
    build_rows(sv, &s0, wbuf, nw, nhw_live_rows, rows, NEO.frame_no);
    nhw_live_rows = rows;
}
static void band_hook(int rows) {
    bands_live++;
    if (getenv("NAT_PICS_BANDS") && NEO.frame_no == strtoull(getenv("NAT_PICS_BANDS"), NULL, 10)) fprintf(stderr, "band frame %llu rows %d-%d log %d\n", (unsigned long long)NEO.frame_no, nhw_live_rows, rows, nhw_h.nw);
    live_rows(rows);
}
#endif
/* MAME's colours of rows col_y..y1-1 (test_lspc.c): the palette and latch entries of line L seen from row L - 16 on,
 * from the frame's start palette; kept from one call to the next in the frame (a split colours its rows early, as
 * kof_main.c band_split does, and nhw then drops the palette entries before its line) */
static int col_y, col_wi; static unsigned col_latch;
static void colour_rows(int y1, int nw) {
    if (col_y == 0) { memcpy(pal, NEO.snap_pal, sizeof pal); col_latch = NEO.snap_latch; col_wi = 0; }
    unsigned latch = col_latch; int wi = col_wi;
    for (int y = col_y; y < y1; y++) {
        for (; wi < nw && wbuf[wi].line <= y + LSPC_FIRST_LINE; wi++) {
            const lspc_write_t *w = &wbuf[wi];
            if (w->kind == LSPC_W_PALETTE) pal[((latch & 0x80) ? 0x1000 : 0) + (w->addr & 0xfff)] = w->data;
            else if (w->kind == LSPC_W_LATCH) latch = (latch & ~(1u << w->addr)) | ((w->data & 1u) << w->addr);
        }
        const uint16_t *pb = pal + ((latch & 0x80) ? 0x1000 : 0); int sh = (latch & 1) ? 2 : 0;
        for (int x = 0; x < LSPC_SCREEN_W; x++) {
            uint16_t pw = pb[idx[y][x]]; int col = (pw >> 15) + sh;
            int rr = ((pw >> 14) & 1) | ((pw >> 7) & 0x1e), gg = ((pw >> 13) & 1) | ((pw >> 3) & 0x1e), bb = ((pw >> 12) & 1) | ((pw << 1) & 0x1e);
            uint8_t *g = rgb + (y * LSPC_SCREEN_W + x) * 3;
            g[0] = lut[col * 32 + rr]; g[1] = lut[col * 32 + gg]; g[2] = lut[col * 32 + bb];
        }
    }
    col_latch = latch; col_wi = wi; if (y1 > col_y) col_y = y1;
}
#ifdef NHW_LIVE
/* nhw.c split_log (live): the log is full at a write of line `line`; rows before it built and coloured now */
static void split_hook(int line, int nw) {
    int row1 = line - LSPC_FIRST_LINE; if (row1 > LSPC_SCREEN_H) row1 = LSPC_SCREEN_H;
    live_rows(row1);
    if (lut && NEO.frame_no < mame_max && mame_has[NEO.frame_no]) {
        colour_rows(row1, nw);
        int k = 0; for (int i = 0; i < col_wi; i++) if (wbuf[i].kind != LSPC_W_VRAM && wbuf[i].kind != LSPC_W_PALETTE) k++;
        col_wi = k;   /* (nhw keeps those entries before the line, already taken) */
    }
}
#endif
#ifndef NHW_LIVE
/* NAT_PICS_FLAT=1 (docs/ARQ_NATIVA.md 8.3): the picture of one pass, from the VRAM, palette and latch as they are at
 * the display's start (the log's entries before line 16, those that the first visible write would follow), against
 * the exact one (the whole log, MAME's line rule), both coloured; the frames where they differ, by what the
 * frame wrote from line 16 on (VRAM, palette, latch) */
static uint64_t flat_n, flat_bad, flat_why[8], flat_reg[10];
static uint16_t flat_idx[LSPC_SCREEN_H][LSPC_SCREEN_W]; static uint8_t flat_rgb[sizeof rgb];
static void flat_frame(const uint16_t *start, const lspc_state_t *s0, uint64_t f) {
    colour_rows(LSPC_SCREEN_H, NEO.nw); col_y = 0;
    memcpy(flat_idx, idx, sizeof idx); memcpy(flat_rgb, rgb, sizeof rgb);
    int k = 0; while (k < NEO.nw && wbuf[k].line < LSPC_FIRST_LINE) k++;
    for (int y = 0; y < LSPC_SCREEN_H; y++) for (int x = 0; x < LSPC_SCREEN_W; x++) idx[y][x] = 0xfff;
    lspc_state_t s1 = *s0;
    build_rows(start, &s1, wbuf, k, 0, LSPC_SCREEN_H, f);
    colour_rows(LSPC_SCREEN_H, k); col_y = 0;
    flat_n++;
    if (memcmp(rgb, flat_rgb, sizeof rgb)) {
        unsigned why = 0;
        for (int i = k; i < NEO.nw; i++) why |= wbuf[i].kind == LSPC_W_VRAM ? 1 : wbuf[i].kind == LSPC_W_PALETTE ? 2 : 4;
        flat_why[why]++;
        for (int i = k; i < NEO.nw; i++) {   /* the entries from line 16 on, by region (diagnostic) */
            const lspc_write_t *w = &wbuf[i]; int r;
            if (w->kind == LSPC_W_VRAM) { unsigned a = w->addr; r = a < 0x7000 ? 0 : a < 0x7500 ? 1 : a < 0x8000 ? 2 : a < 0x8200 ? 3 : a < 0x8400 ? 4 : a < 0x8600 ? 5 : 6; }
            else r = w->kind == LSPC_W_PALETTE ? 7 : w->kind == LSPC_W_LATCH ? 8 : 9;
            flat_reg[r]++;
        }
        if (flat_bad++ < 10) fprintf(stderr, "nat_pics flat: frame %llu differs (after line 16: %s%s%s; pens %s)\n", (unsigned long long)f,
            why & 1 ? "VRAM " : "", why & 2 ? "palette " : "", why & 4 ? "latch/mode" : "", memcmp(idx, flat_idx, sizeof idx) ? "differ" : "equal");
    }
    memcpy(idx, flat_idx, sizeof idx); memcpy(rgb, flat_rgb, sizeof rgb);
}
#endif
#ifdef LSPC_PRE_CHECK
/* (check_native.sh NATIVE_XCF=-DLSPC_PRE_CHECK: src/lspc.c's kept SCB3 parse and sprite counts, each checked) */
static void pre_print(void) { extern uint32_t lspc_pre_hits, lspc_pre_checked, lspc_actpos_checked; fprintf(stderr, "nat_pics: kept SCB3 parse %u builds, sprite counts %u, act_pos %u, all checked\n", lspc_pre_checked, lspc_pre_hits, lspc_actpos_checked); }
#endif
static void frame_cb(struct neo_hw *hw) {
    (void)hw;
    uint64_t f = NEO.frame_no; frames++;
    if (NEO.wlost) { lost++; col_y = 0; fprintf(out, "%llu lost\n", (unsigned long long)f); return; }
#ifdef NHW_LIVE
    live_rows(LSPC_SCREEN_H);
    nhw_live_rows = 0;
#else
    lspc_pre_reset();   /* (one build a frame: kof_main.c) */
    /* the frame's start as the N64 takes it (kof_main.c: nhw_frame_vram_inplace, nhw_frame_state: the log's lines
     * worked out, its writes undone on NEO.vram); the bands are built on copies, and the log is applied to NEO.vram
     * again at the end (kof_main.c: the build applies it) */
    static uint16_t start[0x8800];
    lspc_state_t s0; nhw_frame_state(&s0);
    s0.aa_counter = NEO.aa_counter;   /* (kof_main.c: the counter at the frame end, aa_until(frame_at)) */
    memcpy(start, s0.vram, sizeof start);
    build_rows(start, &s0, wbuf, NEO.nw, 0, LSPC_SCREEN_H, f);
    if (flat) flat_frame(start, &s0, f);
    for (int i = 0; i < NEO.nw; i++) if (wbuf[i].kind == LSPC_W_VRAM && wbuf[i].addr < 0x8800) NEO.vram[wbuf[i].addr] = wbuf[i].data;
#endif
    /* NAT_PICS_DUMP=FRAME:FILE: that frame's pens, raw (diagnostic) */
    { const char *d = getenv("NAT_PICS_DUMP"); char *e;
      if (d && *d && strtoull(d, &e, 10) == f && *e == ':') { FILE *df = fopen(e + 1, "wb"); if (df) { fwrite(idx, 1, sizeof idx, df); fclose(df); } } }
    uint32_t crc = crc32((const uint8_t *)idx, sizeof idx);
    fprintf(out, "%llu %08x\n", (unsigned long long)f, crc);
    if (f < mame_max && mame_has[f]) {
        if (!flat) colour_rows(LSPC_SCREEN_H, NEO.nw);
        uint32_t c = crc32(rgb, sizeof rgb); mame_n++;
        if (c != mame_crc[f] && mame_bad++ < 20) fprintf(stderr, "nat_pics: frame %llu: RGB %08x, MAME %08x\n", (unsigned long long)f, c, mame_crc[f]);
    }
    col_y = 0;
    for (int y = 0; y < LSPC_SCREEN_H; y++) for (int x = 0; x < LSPC_SCREEN_W; x++) idx[y][x] = 0xfff;
    if (ref) {
        char line[64]; unsigned long long rf; unsigned rc;
        if (!fgets(line, sizeof line, ref) || sscanf(line, "%llu %x", &rf, &rc) != 2) { nolog++; return; }
        if (rf != f || rc != crc) { if (bad++ < 20) fprintf(stderr, "nat_pics: frame %llu: %08x, reference %s", (unsigned long long)f, crc, line); }
    }
}
void nat_pics_setup(const char *path) {
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; crc_tab[i] = c; }
    const char *g = getenv("NATHOST_PICS_DIR"); if (!g || !*g) g = "build/pulstar/blk";
    char p[512]; size_t n;
    snprintf(p, sizeof p, "%s/sprites.raw", g); spr = load(p, &nspr);
    snprintf(p, sizeof p, "%s/fix.bin", g); fix = load(p, &n);
    snprintf(p, sizeof p, "%s/zoomy.bin", g); zoomy = load(p, &n);
    for (int s = 0; s < 2; s++) for (int c = 0; c < 4096; c++) {
        int z = 1; for (int i = 0; i < 32; i++) if (fix[(s * 4096 + c) * 32 + i]) z = 0;
        if (z) blank[s][c >> 3] |= (uint8_t)(1 << (c & 7));
    }
    lspc_init(zoomy);
    const char *m = getenv("NATHOST_PICS_MAME");
    if (m && *m) {
        snprintf(p, sizeof p, "%s/../romfs/palette_lut.bin", g); lut = load(p, &n);
        FILE *mf = fopen(m, "r"); if (!mf) { perror(m); exit(2); }
        mame_max = 1 << 20; mame_crc = calloc(mame_max, 4); mame_has = calloc(mame_max, 1);
        unsigned long long k; unsigned c;
        while (fscanf(mf, "%llu %x", &k, &c) == 2) if (k < mame_max) { mame_crc[k] = c; mame_has[k] = 1; }
        fclose(mf);
    }
    if (!(out = fopen(path, "w"))) { perror(path); exit(2); }
    const char *r = getenv("NATHOST_PICS_REF");
    if (r && *r && !(ref = fopen(r, "r"))) { perror(r); exit(2); }
    { const char *m = getenv("NATHOST_PICS_WMAX"); int wm = m && *m ? atoi(m) : WMAX;   /* (the N64's: kof_main.c MAX_WRITES 8192) */
      nhw_frame_log(wbuf, wm > 0 && wm <= WMAX ? wm : WMAX); }
    NEO.frame_end = frame_cb;
#ifdef LSPC_PRE_CHECK
    atexit(pre_print);
#endif
#ifndef NHW_LIVE
    { const char *fl = getenv("NAT_PICS_FLAT"); flat = fl && *fl == '1';
      if (flat && !lut) { snprintf(p, sizeof p, "%s/../romfs/palette_lut.bin", g); lut = load(p, &n); } }
#endif
    for (int y = 0; y < LSPC_SCREEN_H; y++) for (int x = 0; x < LSPC_SCREEN_W; x++) idx[y][x] = 0xfff;
#ifdef NHW_LIVE
    nhw_band = band_hook; nhw_frame_split = split_hook;
    { const char *fl = getenv("NAT_PICS_FLAT"); live_flat = fl && *fl == '1'; }
#else
    nhw_frame_vram_inplace(true);
#endif
}
int nat_pics_report(const char *cap) {
    if (out) fclose(out);
    printf("%s: pictures: %llu frames, %llu with the log lost, %llu bands", cap, (unsigned long long)frames, (unsigned long long)lost, (unsigned long long)bands_live);
    if (lut) printf(", %llu compared with MAME's pictures, %llu different", (unsigned long long)mame_n, (unsigned long long)mame_bad);
#ifndef NHW_LIVE
    if (flat) printf(", entries from line 16 in those frames: SCB1 %llu fix %llu 7500-7fff %llu SCB2 %llu SCB3 %llu SCB4 %llu other %llu palette %llu latch %llu mode %llu",
        (unsigned long long)flat_reg[0], (unsigned long long)flat_reg[1], (unsigned long long)flat_reg[2], (unsigned long long)flat_reg[3], (unsigned long long)flat_reg[4],
        (unsigned long long)flat_reg[5], (unsigned long long)flat_reg[6], (unsigned long long)flat_reg[7], (unsigned long long)flat_reg[8], (unsigned long long)flat_reg[9]);
    if (flat) printf(", one pass: %llu of %llu different (by what was written from line 16, VRAM/palette/latch-mode bits 1/2/4: 0 %llu, 1 %llu, 2 %llu, 3 %llu, 4 %llu, 5 %llu, 6 %llu, 7 %llu)", (unsigned long long)flat_bad, (unsigned long long)flat_n,
                     (unsigned long long)flat_why[0], (unsigned long long)flat_why[1], (unsigned long long)flat_why[2], (unsigned long long)flat_why[3], (unsigned long long)flat_why[4], (unsigned long long)flat_why[5], (unsigned long long)flat_why[6], (unsigned long long)flat_why[7]);
#endif
    if (ref) printf(", %llu different from the reference, %llu past its end", (unsigned long long)bad, (unsigned long long)nolog);
    printf("\n");
    return lost || bad || nolog || mame_bad;
}
