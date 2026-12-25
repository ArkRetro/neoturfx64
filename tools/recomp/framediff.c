/* tools/recomp/framediff.c: tools/framediff.py's compare in C, with the same output byte for byte and the same
 * status (the Python one parses every access of the dump in Python: hours for a late window of Pulstar, whose host
 * run streams the accesses of every frame since power-on).
 *
 *   framediff compare CAPDIR DUMP [--from N] [--to N] [--stack LO-HI] [--all]
 *
 * As framediff.py: CAPDIR a chain capture (debug.log, or debug.log.xz when debug.log is missing or sparse; the work
 * RAM at each interrupt in e{n:04d}_ram.bin / e{n}_ram.bin or in e_chunks/e{k:05d}.tar.xz, blocks of 500, USTAR);
 * DUMP a run's NFD1 dump (a FIFO is fine: read in order). The RAM names come from src/native/nram.h (relative to the
 * current directory, or FRAMEDIFF_NRAM). debug.log.xz and the blocks are read through `xz -dc` (nothing unpacked on
 * disk). Only compare: `framediff.py irqs` stays in Python. */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef unsigned long long u64;

enum { K_LATCH, K_LSPC, K_PALETTE, K_INPUTS, K_RASTER, K_OTHER, NK };
static const char *KN[NK] = {"latch", "lspc", "palette", "inputs", "raster", "other"};

static int kind(char rw, u64 a)
{
    if (rw == 'W' && (a == 0x320000 || a == 0x320001)) return K_LATCH;
    if (rw == 'W' && a >= 0x3c0000 && a < 0x3c0010) return K_LSPC;
    if (rw == 'W' && a >= 0x400000 && a < 0x402000) return K_PALETTE;
    u64 e = a & ~1ull;
    if (rw == 'R' && (e == 0x300000 || e == 0x340000 || e == 0x380000 || e == 0x320000)) return K_INPUTS;
    if (rw == 'R' && e == 0x3c0006) return K_RASTER;
    return K_OTHER;
}

typedef struct { char rw; u64 a, d, pc; } acc_t;
typedef struct { acc_t *v; size_t n, cap; } vec_t;
static void push(vec_t *x, char rw, u64 a, u64 d, u64 pc)
{
    if (x->n == x->cap) { x->cap = x->cap ? 2 * x->cap : 64; x->v = realloc(x->v, x->cap * sizeof *x->v); if (!x->v) abort(); }
    x->v[x->n].rw = rw; x->v[x->n].a = a; x->v[x->n].d = d; x->v[x->n].pc = pc; x->n++;
}

/* ---- the RAM names (framediff.py names(), ram_name()) ---- */
static struct { u64 a; char n[64]; } NM[4096]; static int nnm;
static int nmcmp(const void *x, const void *y) { u64 a = *(const u64 *)x, b = *(const u64 *)y; return a < b ? -1 : a > b; }
static void names(void)
{
    const char *p = getenv("FRAMEDIFF_NRAM"); FILE *f = fopen(p ? p : "src/native/nram.h", "r");
    if (!f) return;
    char l[1024];
    while (fgets(l, sizeof l, f)) {
        /* re.match(r'#define (NRAM_\w+)\s+0x([0-9a-fA-F]+)u', l) */
        if (strncmp(l, "#define NRAM_", 13)) continue;
        char *s = l + 8, *e = s + 5;
        while (isalnum((unsigned char)*e) || *e == '_') e++;
        /* (\w+ is greedy and then \s+ must follow: a name ends at the first non-word character) */
        char *q = e; if (!isspace((unsigned char)*q)) continue;
        while (isspace((unsigned char)*q)) q++;
        if (q[0] != '0' || q[1] != 'x') continue;
        char *h = q + 2, *he = h; while (isxdigit((unsigned char)*he)) he++;
        if (he == h || *he != 'u') continue;
        u64 v = strtoull(h, NULL, 16);
        if (v < 0x100000) continue;
        int i; for (i = 0; i < nnm; i++) if (NM[i].a == v) break;   /* (a dict: the last name of an address) */
        if (i == nnm) { if (nnm == 4096) continue; nnm++; }
        NM[i].a = v; size_t ln = (size_t)(e - s); if (ln > 63) ln = 63; memcpy(NM[i].n, s, ln); NM[i].n[ln] = 0;
    }
    fclose(f);
    qsort(NM, nnm, sizeof NM[0], nmcmp);
}
static void ram_name(u64 a, char *out)
{
    int b = -1;
    for (int i = 0; i < nnm; i++) if (NM[i].a <= a && a - NM[i].a < 0x400) b = i;
    if (b < 0) out[0] = 0; else sprintf(out, " (%s+0x%llx)", NM[b].n, a - NM[b].a);
}

/* ---- xz through a pipe ---- */
static FILE *xzopen(const char *path)
{
    char *cmd = malloc(strlen(path) * 4 + 32), *c = cmd;
    c += sprintf(c, "xz -dc '");
    for (const char *s = path; *s; s++) { if (*s == '\'') c += sprintf(c, "'\\''"); else *c++ = *s; }
    strcpy(c, "'");
    FILE *f = popen(cmd, "r"); free(cmd);
    return f;
}

/* ---- MAME's frames from the capture's log (framediff.py mame_frames) ---- */
static FILE *logf; static int logpipe, logeof;
static char *line; static size_t linecap;
static struct { long long frame; u64 a7; vec_t acc[NK]; } mc;      /* the frame mame() holds */
static long long pend_n = -1; static u64 pend_a7;                   /* the IN line that starts the next frame */
static int started;

static void open_log(const char *cap)
{
    char p[4096]; struct stat st;
    snprintf(p, sizeof p, "%s/debug.log", cap);
    if (!stat(p, &st) && (long long)st.st_blocks * 512 >= (long long)st.st_size / 2) { logf = fopen(p, "r"); return; }
    char px[4096]; snprintf(px, sizeof px, "%s/debug.log.xz", cap);
    if (!stat(px, &st)) { logf = xzopen(px); logpipe = 1; return; }
    logf = fopen(p, "r");
    if (!logf) { fprintf(stderr, "%s: cannot open\n", p); exit(1); }
}

static int word(const char **s) { const char *b = *s; while (isalnum((unsigned char)**s) || **s == '_') (*s)++; return *s > b; }

/* the IN line's regs: only a7 is used (dict(re.findall(r'(\w+)=(\w+)', rest)), the last a7 wins) */
static void parse_in(const char *l)
{
    const char *s = l + 5; long long n = 0; const char *b = s;
    while (isdigit((unsigned char)*s)) n = n * 10 + (*s++ - '0');
    if (s == b || *s != ' ') { fprintf(stderr, "bad IN line: %s", l); exit(1); }
    pend_n = n; pend_a7 = 0;
    while (*s) {
        const char *k = s;
        if (!word(&s)) { s++; continue; }
        size_t kl = (size_t)(s - k);
        if (*s != '=') continue;
        s++; const char *v = s;
        if (!word(&s)) continue;
        if (kl == 2 && k[0] == 'a' && k[1] == '7') pend_a7 = strtoull(v, NULL, 16);
    }
}

/* ^(IOR|IOW) pc=(\w+) a=(\w+) d=(\w+) c=(\d+) */
static int parse_io(const char *l, char *rw, u64 *a, u64 *d, u64 *pc)
{
    if (strncmp(l, "IOR pc=", 7) && strncmp(l, "IOW pc=", 7)) return 0;
    *rw = l[2]; const char *s = l + 7, *v;
    v = s; if (!word(&s)) return 0; *pc = strtoull(v, NULL, 16);
    if (strncmp(s, " a=", 3)) return 0; s += 3; v = s; if (!word(&s)) return 0; *a = strtoull(v, NULL, 16);
    if (strncmp(s, " d=", 3)) return 0; s += 3; v = s; if (!word(&s)) return 0; *d = strtoull(v, NULL, 16);
    if (strncmp(s, " c=", 3)) return 0; s += 3; if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static void mame_advance(void)
{
    for (int k = 0; k < NK; k++) mc.acc[k].n = 0;
    if (logeof) { mc.frame = 1ll << 40; mc.a7 = 0; return; }
    mc.frame = pend_n; mc.a7 = pend_a7;   /* (frame -1 first: the accesses before the first interrupt) */
    ssize_t r;
    while ((r = getline(&line, &linecap, logf)) > 0) {
        if (!strncmp(line, "IN n=", 5)) { parse_in(line); return; }
        char rw; u64 a, d, pc;
        if (parse_io(line, &rw, &a, &d, &pc)) push(&mc.acc[kind(rw, a)], rw, a, d, pc);
    }
    logeof = 1;
}
static int mame(long long n)    /* 1: mc is MAME's frame n; 0: it has none (no accesses, a7 0) */
{
    if (!started) { started = 1; mc.frame = -2; }
    while (mc.frame < n) mame_advance();
    return mc.frame == n;
}

/* ---- the RAM at each interrupt (capfiles.py Ram, count) ---- */
static const char *capdir;
static uint8_t *chunk[500]; static long long chunk_k = -1;
static uint8_t filebuf[0x10000];

static int readfile(const char *p, uint8_t *buf, size_t want)
{
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    size_t r = fread(buf, 1, want, f); fclose(f);
    if (r != want) { fprintf(stderr, "%s: %zu bytes, not %zu\n", p, r, want); exit(1); }
    return 1;
}
static long long octal(const uint8_t *s, int n) { long long v = 0; for (int i = 0; i < n && s[i] >= '0' && s[i] <= '7'; i++) v = v * 8 + (s[i] - '0'); return v; }
static int full_read(FILE *f, uint8_t *b, size_t n) { return fread(b, 1, n, f) == n; }

static const uint8_t *ram_get(long long n)
{
    char p[4096];
    snprintf(p, sizeof p, "%s/e%04lld_ram.bin", capdir, n); if (readfile(p, filebuf, 0x10000)) return filebuf;
    snprintf(p, sizeof p, "%s/e%lld_ram.bin", capdir, n); if (readfile(p, filebuf, 0x10000)) return filebuf;
    long long k = n / 500 * 500;
    if (chunk_k != k) {
        chunk_k = k;
        for (int i = 0; i < 500; i++) { free(chunk[i]); chunk[i] = NULL; }
        snprintf(p, sizeof p, "%s/e_chunks/e%05lld.tar.xz", capdir, k);
        struct stat st;
        if (!stat(p, &st)) {
            FILE *f = xzopen(p); uint8_t h[512];
            while (full_read(f, h, 512)) {
                if (!h[0]) break;
                long long sz = octal(h + 124, 12), pad = (sz + 511) / 512 * 512;
                char nm[101]; memcpy(nm, h, 100); nm[100] = 0;
                const uint8_t *prefix = h + 345;   /* (USTAR: a non-empty prefix makes the name "prefix/name") */
                long long m = -1;
                if (!prefix[0] && nm[0] == 'e' && (h[156] == '0' || h[156] == 0)) {
                    char *e = nm + 1; long long v = 0; int dg = 0;
                    while (isdigit((unsigned char)*e)) { v = v * 10 + (*e++ - '0'); dg = 1; }
                    if (dg && !strcmp(e, "_ram.bin")) m = v;
                }
                uint8_t *b = malloc(pad ? pad : 1);
                if (!full_read(f, b, pad)) { free(b); break; }
                if (m >= k && m < k + 500 && sz == 0x10000) { free(chunk[m - k]); chunk[m - k] = b; } else free(b);
            }
            pclose(f);
        }
    }
    return chunk[n - k];
}

static long long cap_count(void)
{
    /* the e{n}_ram.bin in the directory (any name e<digits>_ram.bin), else compact.log's blocks */
    char cmd[8192]; long long c = 0;
    snprintf(cmd, sizeof cmd, "ls -1 '%s'", capdir);   /* (the capture directories have no quotes in their names) */
    FILE *f = popen(cmd, "r"); char l[4096];
    while (f && fgets(l, sizeof l, f)) {
        size_t ln = strlen(l); if (ln && l[ln - 1] == '\n') l[--ln] = 0;
        if (ln > 9 && l[0] == 'e' && !strcmp(l + ln - 8, "_ram.bin")) {
            int ok = 1; for (size_t i = 1; i < ln - 8; i++) if (!isdigit((unsigned char)l[i])) ok = 0;
            c += ok;
        }
    }
    if (f) pclose(f);
    if (c) return c;
    char p[4096]; snprintf(p, sizeof p, "%s/compact.log", capdir);
    long long tot = 0; FILE *g = fopen(p, "r");
    while (g && fgets(l, sizeof l, g)) {
        char *s = strstr(l, "block ");
        while (s) {
            long long b, n; char *e;
            b = strtoll(s + 6, &e, 10);
            if (e > s + 6 && e[0] == ':' && e[1] == ' ' && isdigit((unsigned char)e[2])) {
                char *e2; n = strtoll(e + 2, &e2, 10);
                if (!strncmp(e2, " interrupts", 11)) { if (b + n > tot) tot = b + n; break; }
            }
            s = strstr(s + 1, "block ");
        }
    }
    if (g) fclose(g);
    return tot;
}

/* ---- the dump ---- */
static FILE *df; static const char *dpath; static long long dpos;
static uint8_t dram[0x10000];
typedef struct { int t; long long n; char rw; u64 a, d; } rec_t;   /* t: 'F', 'A', 0 at the end */
static void pyrepr(int c, char *o)
{
    if (c == '\'') strcpy(o, "b\"'\"");
    else if (c == '\\') strcpy(o, "b'\\\\'");
    else if (c == '\t') strcpy(o, "b'\\t'"); else if (c == '\n') strcpy(o, "b'\\n'"); else if (c == '\r') strcpy(o, "b'\\r'");
    else if (c >= 32 && c < 127) sprintf(o, "b'%c'", c);
    else sprintf(o, "b'\\x%02x'", c);
}
static void need(uint8_t *b, size_t n) { if (fread(b, 1, n, df) != n) { fprintf(stderr, "%s: truncated record at %lld\n", dpath, dpos); exit(1); } dpos += n; }
static int next_rec(rec_t *r)
{
    int t = fgetc(df);
    if (t == EOF) { r->t = 0; return 0; }
    dpos++;
    uint8_t b[7];
    if (t == 'F') {
        need(b, 7);
        if (b[4] != 'R') { fprintf(stderr, "%s: frame record without R at %lld\n", dpath, dpos - 7); exit(1); }
        unsigned k = b[5] << 8 | b[6];
        r->n = (long long)((u64)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]);
        uint8_t q[18];
        for (unsigned i = 0; i < k; i++) { need(q, 18); unsigned l = (q[0] << 8 | q[1]) * 16u; if (l <= 0x10000 - 16) memcpy(dram + l, q + 2, 16); }
        r->t = 'F'; return 1;
    }
    if (t == 'W' || t == 'I') {
        need(b, 7);
        r->t = 'A'; r->rw = t == 'W' ? 'W' : 'R';
        r->a = (u64)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; r->d = b[4] << 8 | b[5];
        return 1;
    }
    char o[16]; pyrepr(t, o);
    fprintf(stderr, "%s: bad record %s at %lld\n", dpath, o, dpos - 1); exit(1);
}

/* ---- compare ---- */
static long long nbad[NK + 1], first[NK + 1]; static int hasfirst[NK + 1]; static int every;
static void report(int k, long long n, const char *msg)   /* k: 0 ram, 1 + kind */
{
    nbad[k]++;
    if (!hasfirst[k] || every) printf("frame %lld: %s: %s\n", n, k ? KN[k - 1] : "ram", msg);
    if (!hasfirst[k]) { hasfirst[k] = 1; first[k] = n; }
}
static vec_t run[NK];
static long long lo = 0, hi = 1ll << 30;

static void fmt(const acc_t *x, char *o) { if (!x) strcpy(o, "none"); else sprintf(o, "%c %06llx=%llx", x->rw, x->a, x->d); }
static void close_frame(long long n)
{
    if (n < lo || n > hi) return;
    mame(n);
    int have = mc.frame == n;
    for (int k = 0; k < NK; k++) {
        vec_t *m = have ? &mc.acc[k] : NULL; size_t mn = m ? m->n : 0; vec_t *r = &run[k];
        size_t mx = mn < r->n ? mn : r->n, j = 0;
        for (j = 0; j < mx; j++) if (m->v[j].rw != r->v[j].rw || m->v[j].a != r->v[j].a || m->v[j].d != r->v[j].d) break;
        if (j == mx && mn == r->n) continue;
        char a[64], b[64], pc[48], msg[256];
        fmt(j < mn ? &m->v[j] : NULL, a); fmt(j < r->n ? &r->v[j] : NULL, b);
        if (j < mn) sprintf(pc, " (MAME pc %06llx)", m->v[j].pc); else pc[0] = 0;
        snprintf(msg, sizeof msg, "access %zu of %zu (run %zu): MAME %s, run %s%s", j, mn, r->n, a, b, pc);
        report(1 + k, n, msg);
    }
}

int main(int argc, char **argv)
{
    static const char *usage = "usage: framediff compare CAPDIR DUMP [--from N] [--to N] [--stack LO-HI] [--all]\n";
    if (argc < 4 || strcmp(argv[1], "compare")) { fputs(usage, stderr); return 1; }
    u64 st0 = 1, st1 = 0;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--from") && i + 1 < argc) lo = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--to") && i + 1 < argc) hi = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--stack") && i + 1 < argc) { char *e; st0 = strtoull(argv[++i], &e, 16); st1 = strtoull(e + 1, NULL, 16); }
        else if (!strcmp(argv[i], "--all")) every = 1;
        else { fputs(usage, stderr); return 1; }
    }
    static char outbuf[8192]; setvbuf(stdout, outbuf, _IOFBF, sizeof outbuf);
    capdir = argv[2]; dpath = argv[3];
    /* Path(cap).name */
    char capname[4096]; snprintf(capname, sizeof capname, "%s", capdir);
    size_t cl = strlen(capname); while (cl > 1 && capname[cl - 1] == '/') capname[--cl] = 0;
    const char *cn = strrchr(capname, '/'); cn = cn ? cn + 1 : capname;
    names();
    open_log(capdir);
    df = fopen(dpath, "rb");
    if (!df) { fprintf(stderr, "%s: cannot open\n", dpath); return 1; }
    static char dbuf[1 << 20]; setvbuf(df, dbuf, _IOFBF, sizeof dbuf);
    char hd[4];
    if (fread(hd, 1, 4, df) != 4 || memcmp(hd, "NFD1", 4)) { fprintf(stderr, "%s: not a framedump file\n", dpath); return 1; }
    dpos = 4;
    long long cur = -1, frames = 0, ndump = 0, stack_diff = 0;
    FILE *cadf = getenv("FRAMEDIFF_CAD") ? fopen(getenv("FRAMEDIFF_CAD"), "w") : NULL; long cadprev = -1;
    rec_t r;
    while (next_rec(&r)) {
        if (r.t == 'A') {
            if (lo <= cur && cur <= hi) push(&run[kind(r.rw, r.a)], r.rw, r.a, r.d, 0);
            continue;
        }
        long long n = r.n;
        close_frame(cur);
        for (int k = 0; k < NK; k++) run[k].n = 0;
        cur = n;
        if (n < lo || n > hi) continue;
        ndump++;
        const uint8_t *want = ram_get(n);
        if (!want) { while (next_rec(&r)) ; break; }
        frames++;
        if (cadf) {   /* FRAMEDIFF_CAD: tools/pul_cadence.py's table from the run's RAM (n counter delta word count) */
            unsigned c = dram[0x1008] << 8 | dram[0x1009];
            fprintf(cadf, "%lld %u %u %u %u\n", n, c, cadprev < 0 ? 1u : (c - (unsigned)cadprev) & 0xffffu,
                    dram[0x1320] << 8 | dram[0x1321], dram[0x1adc] << 8 | dram[0x1add]);
            cadprev = (long)c;
        }
        if (memcmp(want, dram, 0x10000)) {
            long long nb = 0; int fi = -1, anystack = 0;
            for (int i = 0; i < 0x10000; i++) if (want[i] != dram[i]) {
                u64 a = 0x100000 + (u64)i;
                if (st0 <= a && a <= st1) { anystack = 1; continue; }
                if (fi < 0) fi = i;
                nb++;
            }
            if (anystack) stack_diff++;
            if (nb) {
                u64 a = 0x100000 + (u64)fi; char nmb[96], msg[256];
                ram_name(a, nmb);
                u64 a7 = mame(n) ? mc.a7 : 0;
                snprintf(msg, sizeof msg, "%lld bytes differ, first at %06llx%s: MAME %02x, run %02x (MAME a7=%06llx)", nb, a, nmb, want[fi], dram[fi], a7);
                report(0, n, msg);
            }
        }
    }
    long long upto = hi < cur ? hi : cur;
    printf("%s: %lld frames compared (%lld..%lld; the accesses after interrupt %lld not)\n", cn, frames, lo, upto, cur);
    for (int k = 0; k <= NK; k++) {
        const char *nm = k ? KN[k - 1] : "ram";
        if (nbad[k]) printf("  %-8s %lld frames differ, the first at %lld\n", nm, nbad[k], first[k]);
        else printf("  %-8s equal\n", nm);
    }
    if (st0 <= st1) printf("  stack    %lld frames with differences in %06llx-%06llx (not compared)\n", stack_diff, st0, st1);
    long long total = cap_count(), top = total - 1 < hi ? total - 1 : hi, ncap = top - lo + 1;
    if (ncap < 0) ncap = 0;
    int fmis = ndump != ncap || frames != ncap;
    if (fmis) {
        printf("  frames   the capture has %lld from %lld", ncap, lo);
        if (hi < (1ll << 30)) printf(" to %lld", hi);
        printf(", the dump %lld\n", ndump);
    }
    long long bad = fmis;
    for (int k = 0; k <= NK; k++) bad += nbad[k];
    printf("%s: %s\n", cn, bad ? "DIFFERENT" : "EQUAL BY FRAME");
    if (logpipe) pclose(logf); else fclose(logf);
    return bad ? 1 : 0;
}
