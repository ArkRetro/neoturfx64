// license:BSD-3-Clause
// copyright-holders:Curt Coder, hap
/* NEC uPD4990A serial calendar: C translation of MAME 0.264
 * src/devices/machine/upd1990a.cpp (variant TYPE_4990A, clock 32768 Hz) and
 * of src/emu/dirtc.cpp (device_rtc_interface: set_time, advance_seconds,
 * advance_minutes, advance_days, convert_to_bcd, bcd_to_integer; y2k and
 * leap-year features off, their defaults). upd4990a.h says how it is wired
 * and timed. */
#include "upd4990a.h"
#include <string.h>

/* ---- MAME's attotime and timers, on the 68000's 12 MHz count ---- */
#define ATTO 1000000000000000000ULL
#define APC  (ATTO / 12000000u)               /* HZ_TO_ATTOSECONDS(12000000): attoseconds per 68000 cycle */
typedef struct { uint64_t s, a; } at_t;       /* seconds, attoseconds */
static at_t at_add(at_t x, at_t y) { x.s += y.s; x.a += y.a; if (x.a >= ATTO) { x.a -= ATTO; x.s++; } return x; }
static at_t at_sub(at_t x, at_t y) { if (x.a < y.a) { x.a += ATTO; x.s--; } x.s -= y.s; x.a -= y.a; return x; }
static int at_lt(at_t x, at_t y) { return x.s < y.s || (x.s == y.s && x.a < y.a); }
static at_t hz(uint64_t f) { at_t t = {f > 1 ? 0 : 1, f > 1 ? ATTO / f : 0}; return t; }   /* attotime::from_hz, f = 1 or ATTO / f exact */
static at_t at_cyc(uint64_t c) {              /* the 68000's local time at cycle c: c * APC */
    uint64_t q = c / 12000000u, r = c % 12000000u;     /* ATTO = 12000000 * APC + 4000000 */
    at_t t = {q, 0};
    uint64_t sub = q * 4000000u, add = r * APC;
    while (add < sub) { add += ATTO; t.s--; }
    t.a = add - sub;
    return t;
}
static uint64_t at_floor_cyc(at_t t) { return t.s * 12000000u + (t.s * 4000000u + t.a) / APC; }

enum { T_CLOCK, T_TP, T_DATA_OUT, T_TEST, NTIMERS };
static struct { int enabled; at_t expire, period; uint32_t seq; uint64_t fl; } tm[NTIMERS];   /* fl: at_floor_cyc(expire) */
static uint32_t seq;
static at_t now;                              /* device_scheduler::time() */
static uint64_t bits_until;                   /* upd4990a_bits: its last value holds before this cycle */
static uint32_t setno[NTIMERS];              /* adjusts and enable changes (upd4990a_timer) */
uint32_t upd4990a_adjusts;
static void t_adjust(int i, at_t delay, at_t period) { tm[i].enabled = 1; tm[i].expire = at_add(now, delay); tm[i].fl = at_floor_cyc(tm[i].expire); tm[i].period = period; tm[i].seq = ++seq; setno[i]++; upd4990a_adjusts++; }
static void t_enable(int i, int e) { if (tm[i].enabled != e) { tm[i].enabled = e; tm[i].seq = ++seq; setno[i]++; } }
static const at_t ZERO = {0, 0};

/* ---- device_rtc_interface ---- */
enum { RTC_SECOND, RTC_MINUTE, RTC_HOUR, RTC_DAY, RTC_MONTH, RTC_DAY_OF_WEEK, RTC_YEAR };
static const int DAYS_PER_MONTH[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
static int reg[7];

/* ---- upd1990a_device ---- */
enum { MODE_REGISTER_HOLD, MODE_SHIFT, MODE_TIME_SET, MODE_TIME_READ, MODE_TP_64HZ, MODE_TP_256HZ, MODE_TP_2048HZ,
       MODE_TP_4096HZ, MODE_TP_1S_INT, MODE_TP_10S_INT, MODE_TP_30S_INT, MODE_TP_60S_INT, MODE_INT_RESET_OUTPUT,
       MODE_INT_RUN_CLOCK, MODE_INT_STOP_CLOCK, MODE_TEST };
static uint8_t time_counter[6], shift_reg[7];
static int oe, cs, stb, data_in, data_out, c, clk, tp, c_unlatched, testmode;

static uint8_t convert_to_bcd(int val) { return (uint8_t)(((val / 10) << 4) | (val % 10)); }
static int bcd_to_integer(uint8_t val) { return (((val & 0xf0) >> 4) * 10) + (val & 0x0f); }
static int is_serial_mode(void) { return c_unlatched == 7; }
static int get_data_out(void) { return (oe || testmode) ? data_out : 1; }

static void rtc_clock_updated(int year, int month, int day, int day_of_week, int hour, int minute, int second) {
    time_counter[0] = convert_to_bcd(second);
    time_counter[1] = convert_to_bcd(minute);
    time_counter[2] = convert_to_bcd(hour);
    time_counter[3] = convert_to_bcd(day);
    time_counter[4] = (uint8_t)((month << 4) | (day_of_week - 1));
    time_counter[5] = convert_to_bcd(year);
}
static void clock_updated(void) {
    rtc_clock_updated(reg[RTC_YEAR], reg[RTC_MONTH], reg[RTC_DAY], reg[RTC_DAY_OF_WEEK], reg[RTC_HOUR], reg[RTC_MINUTE], reg[RTC_SECOND]);
}
static void set_time(int update, int year, int month, int day, int day_of_week, int hour, int minute, int second) {
    year %= 100;                              /* rtc_feature_y2k() false */
    reg[RTC_YEAR] = year; reg[RTC_MONTH] = month; reg[RTC_DAY] = day; reg[RTC_DAY_OF_WEEK] = day_of_week;
    reg[RTC_HOUR] = hour; reg[RTC_MINUTE] = minute; reg[RTC_SECOND] = second;
    if (update) clock_updated();
}
static void advance_days(void) {
    reg[RTC_DAY]++;
    reg[RTC_DAY_OF_WEEK]++;
    if (reg[RTC_DAY_OF_WEEK] == 8) reg[RTC_DAY_OF_WEEK] = 1;
    if (reg[RTC_MONTH] > 0 && reg[RTC_DAY] > DAYS_PER_MONTH[reg[RTC_MONTH] - 1]) {
        /* rtc_feature_leap_year() false */
        reg[RTC_DAY] = 1;
        reg[RTC_MONTH]++;
    }
    if (reg[RTC_MONTH] == 13) {
        reg[RTC_MONTH] = 1;
        reg[RTC_YEAR]++;
        if (reg[RTC_YEAR] == 100) reg[RTC_YEAR] = 0;
    }
    clock_updated();
}
static void advance_minutes(void) {
    reg[RTC_MINUTE]++;
    if (reg[RTC_MINUTE] == 60) { reg[RTC_MINUTE] = 0; reg[RTC_HOUR]++; }
    if (reg[RTC_HOUR] == 24) { reg[RTC_HOUR] = 0; advance_days(); }
    else clock_updated();
}
static void advance_seconds(void) {
    reg[RTC_SECOND]++;
    if (reg[RTC_SECOND] == 60) { reg[RTC_SECOND] = 0; advance_minutes(); }
    else clock_updated();
}

/* timer handlers (m_write_data / m_write_tp are not connected on the MVS: the
 * 68000 reads the lines through port 0x320000) */
static void clock_tick(void) { advance_seconds(); }
static void tp_tick(void) { tp = !tp; }
static void data_out_tick(void) { data_out = !data_out; }
static void test_tick(void) {
    int max_shift = is_serial_mode() ? 6 : 5;
    if (oe) {
        data_out = (time_counter[max_shift - 1] == 0);
        for (int i = 0; i < max_shift; i++) { time_counter[i]++; if (time_counter[i] != 0) return; }
    } else {
        data_out = 0;
        for (int i = 0; i < max_shift; i++) { time_counter[i]++; data_out |= (time_counter[i] == 0); }
    }
}

/* the timers that have fired before the 68000 access at cycle CYC, in MAME's order. A timer has fired when
 * at_floor_cyc(expire) <= CYC, that is expire < (CYC + 1) * APC (at_floor_cyc is floor(expire / APC) and at_cyc
 * is c * APC, both exact): LIM below. In combat TP runs at 4096 Hz (it toggles 8192 times a second, about 140 a
 * frame) and the 68000 reads the port about once a frame: its run of firings is done in one step (tp_batch) */
static void tp_batch(at_t lim, uint64_t cyc);
static void sync(uint64_t cyc) {
    at_t lim = at_cyc(cyc + 1);
    for (;;) {
        int b = -1;
        for (int i = 0; i < NTIMERS; i++)
            if (tm[i].enabled && tm[i].fl <= cyc &&
                (b < 0 || at_lt(tm[i].expire, tm[b].expire) || (!at_lt(tm[b].expire, tm[i].expire) && tm[i].seq < tm[b].seq))) b = i;
        if (b < 0) break;
        if (b == T_TP && tm[b].period.s == 0 && tm[b].period.a != 0) { tp_batch(lim, cyc); continue; }
        now = tm[b].expire;
        if (tm[b].period.s == 0 && tm[b].period.a == 0) tm[b].enabled = 0;
        else { tm[b].expire = at_add(tm[b].expire, tm[b].period); tm[b].fl = at_floor_cyc(tm[b].expire); tm[b].seq = ++seq; }
        switch (b) { case T_CLOCK: clock_tick(); break; case T_TP: tp_tick(); break; case T_DATA_OUT: data_out_tick(); break; default: test_tick(); }
    }
    at_t apc = {0, APC};
    now = at_sub(lim, apc);                   /* at_cyc(cyc) */
}
/* TP chosen by sync (its expiry E0 has fired and comes first): the k firings E0, E0 + P, .. E0 + (k - 1) P that
 * sync's loop would do one after the other, at once. After its first firing TP's seq is the newest, so it loses a
 * tie with any other timer that has fired: firing j >= 1 comes next only while E0 + j P < B, B the earliest of LIM
 * and the expiries of the other timers that have fired (those do not change meanwhile: tp_tick only toggles tp).
 * So k = max(1, ceil((B - E0) / P)), less when B - E0 is 9 s or more (64 bits; sync's loop does the rest). The
 * state after it is the loop's: tp toggled k times, expire E0 + k P, seq k further on (`now`, which the loop
 * would leave at E0 + (k - 1) P, is set at the end of sync anyway) */
static void tp_batch(at_t lim, uint64_t cyc) {
    at_t B = lim, e0 = tm[T_TP].expire;
    uint64_t p = tm[T_TP].period.a, k = 1;
    for (int i = 0; i < NTIMERS; i++)
        if (i != T_TP && tm[i].enabled && tm[i].fl <= cyc && at_lt(tm[i].expire, B)) B = tm[i].expire;
    if (at_lt(e0, B)) {
        at_t d = at_sub(B, e0);
        uint64_t dt = d.s >= 9 ? 9 * ATTO : d.s * ATTO + d.a;   /* at most 9e18 */
        k = (dt - 1) / p + 1;
    }
    uint64_t add = k * p;                     /* < dt + p: fits */
    at_t step = {add / ATTO, add % ATTO};
    tm[T_TP].expire = at_add(e0, step);
    tm[T_TP].fl = at_floor_cyc(tm[T_TP].expire);
    seq += (uint32_t)k; tm[T_TP].seq = seq;
    tp ^= (int)(k & 1);
}

static void stb_w(int state) {
    if (!cs) return;
    if (!stb && state) {                      /* rising edge: read command */
        if (is_serial_mode()) c = shift_reg[6];
        else { c = c_unlatched; if (c == 7) c = MODE_TEST; }
        if (c == MODE_REGISTER_HOLD || (c >= MODE_TP_64HZ && c < MODE_TEST)) {
            t_enable(T_CLOCK, 1);             /* enable time counter */
            testmode = 0; t_enable(T_TEST, 0);
        }
        switch (c) {
        case MODE_REGISTER_HOLD:
            t_adjust(T_DATA_OUT, ZERO, hz(32768 / 32768 * 2));   /* 1Hz data out pulse */
            t_adjust(T_TP, ZERO, hz(32768 / 512 * 2));           /* 64Hz time pulse */
            break;
        case MODE_SHIFT:
            if (!testmode) t_enable(T_CLOCK, 1);
            t_enable(T_DATA_OUT, 0);
            data_out = shift_reg[0] & 1;
            if (testmode) t_adjust(T_TP, ZERO, hz(32768 / 1024 * 2));
            break;
        case MODE_TIME_SET: {
            t_enable(T_CLOCK, 0);
            t_enable(T_DATA_OUT, 0);
            data_out = shift_reg[0] & 1;
            int max_shift = is_serial_mode() ? 6 : 5;
            for (int i = 0; i < max_shift; i++) time_counter[i] = shift_reg[i];
            set_time(0, bcd_to_integer(time_counter[5]), time_counter[4] >> 4, bcd_to_integer(time_counter[3]),
                     (time_counter[4] & 0xf) + 1, bcd_to_integer(time_counter[2]), bcd_to_integer(time_counter[1]),
                     bcd_to_integer(time_counter[0]));
            /* reset stage 10-15 of clock divider: remaining().as_ticks(32768) % (32768 / 512), from_ticks(.., 32768) */
            at_t rem = at_lt(now, tm[T_CLOCK].expire) ? at_sub(tm[T_CLOCK].expire, now) : ZERO;
            uint64_t ticks = rem.s * 32768u + rem.a / (ATTO / 32768u);
            at_t d = {0, (ticks % 64u) * (ATTO / 32768u)};
            t_adjust(T_CLOCK, d, hz(1));
            if (testmode) { t_enable(T_TP, 0); tp = 0; }
            break;
        }
        case MODE_TIME_READ: {
            if (!testmode) t_enable(T_CLOCK, 1);
            int max_shift = is_serial_mode() ? 6 : 5;
            for (int i = 0; i < max_shift; i++) shift_reg[i] = time_counter[i];
            t_adjust(T_DATA_OUT, ZERO, hz(32768 / 32768 * 2));   /* uPD4990A: 1Hz */
            if (testmode) t_adjust(T_TP, ZERO, hz(32768 / 1024 * 2));
            break;
        }
        case MODE_TP_64HZ: case MODE_TP_256HZ: case MODE_TP_2048HZ: case MODE_TP_4096HZ: {
            static const uint32_t div[4] = { 512, 128, 16, 8 };
            t_adjust(T_TP, ZERO, hz(32768 / div[c - MODE_TP_64HZ] * 2));
            break;
        }
        case MODE_TP_1S_INT: case MODE_TP_10S_INT: case MODE_TP_30S_INT: case MODE_TP_60S_INT: {
            static const uint32_t mul[4] = { 1, 10, 30, 60 };   /* one_second * mul / 2.0 */
            uint64_t m = mul[c - MODE_TP_1S_INT];
            at_t p = {m / 2, (m % 2) * (ATTO / 2)};
            t_adjust(T_TP, ZERO, p);
            break;
        }
        case MODE_INT_RESET_OUTPUT: case MODE_INT_RUN_CLOCK: case MODE_INT_STOP_CLOCK:
            break;                            /* TODO in MAME */
        case MODE_TEST:
            t_enable(T_CLOCK, 0);
            t_enable(T_DATA_OUT, 0);
            testmode = 1; t_enable(T_TEST, 1);
            t_adjust(T_TEST, ZERO, hz(32768 / 4));               /* uPD4990A: 8192Hz */
            break;
        default:
            break;
        }
    }
    stb = state;
}
static void clk_w(int state) {
    if (!cs) return;
    if (!clk && state) {                      /* rising edge */
        int in = data_in;
        if (is_serial_mode()) {               /* always clock serial command register */
            in = shift_reg[6] & 1;
            shift_reg[6] >>= 1;
            shift_reg[6] |= (uint8_t)(data_in << 3);
        }
        if (c == MODE_SHIFT) {
            int max_shift = is_serial_mode() ? 6 : 5;
            for (int i = 0; i < max_shift; i++) {
                shift_reg[i] >>= 1;
                if (i == max_shift - 1) shift_reg[i] |= (uint8_t)(in << 7);
                else shift_reg[i] |= (uint8_t)(shift_reg[i + 1] << 7 & 0x80);
            }
            data_out = shift_reg[0] & 1;
        }
    }
    clk = state;
}

void upd4990a_init(int year, int month, int day, int day_of_week, int hour, int minute, int second) {
    /* device_start */
    memset(shift_reg, 0, sizeof shift_reg); memset(tm, 0, sizeof tm); seq = 0; memset(setno, 0, sizeof setno);
    oe = cs = stb = data_in = data_out = c = clk = tp = c_unlatched = testmode = 0;
    now = ZERO; bits_until = 0;
    t_adjust(T_CLOCK, hz(1), hz(1));          /* 1 second on XTAL(32'768) */
    /* device_rtc_interface: the clock at machine start */
    set_time(1, year, month, day, day_of_week, hour, minute, second);
    /* ngarcade_base_state::machine_start: enable rtc and serial mode */
    cs = 1; oe = 1; c_unlatched = 7;
}
void upd4990a_write(uint64_t cyc, uint8_t data) {
    bits_until = 0;
    sync(cyc);
    data_in = data & 1;                       /* data_in_w(BIT(data, 0)) */
    clk_w(data >> 1 & 1);
    stb_w(data >> 2 & 1);
}
uint32_t upd4990a_timer(int i, int *enabled, uint64_t *es, uint64_t *ea, uint64_t *ps, uint64_t *pa) {
    *enabled = tm[i].enabled; *es = tm[i].expire.s; *ea = tm[i].expire.a; *ps = tm[i].period.s; *pa = tm[i].period.a;
    return setno[i];
}
/* The bits read at a cycle before the next timer expiry (floor, as sync fires them) are those of the last read:
 * sync would fire nothing, and only a write (upd4990a_write, upd4990a_init: bits_until = 0) changes anything else.
 * The BIOS polls TP hundreds of thousands of times at boot; each sync costs several 64-bit divisions. (Skipping
 * sync also leaves `now` behind; only t_adjust and stb_w read it, after upd4990a_write's own sync.) */
static uint8_t bits_val;
uint8_t upd4990a_bits(uint64_t cyc) {
    if (cyc < bits_until) return bits_val;
    sync(cyc);
    bits_val = (uint8_t)(get_data_out() << 7 | tp << 6);
    uint64_t next = ~0ull;
    for (int i = 0; i < NTIMERS; i++)
        if (tm[i].enabled && tm[i].fl < next) next = tm[i].fl;
    bits_until = next;
    return bits_val;
}
uint64_t upd4990a_bits_until(void) { return bits_until; }
