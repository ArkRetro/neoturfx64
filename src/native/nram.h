/* Native KOF98 (docs/PLAN_NATIVO.md): the 68000's work RAM for native code.
 * Owner: lane A. Used by lanes B (nhw, video) and C (sound).
 *
 * The work RAM is neo_hw's NEO.ram: 64 KB at 0x100000-0x10ffff (mirrored to
 * 0x1fffff), in the 68000's byte order (big-endian), so MAME's RAM dumps,
 * the captures' CRCs and neo_hw's own accesses see the same bytes. Every
 * accessor takes a full 68000 address (0x10xxxx, the mirror bits are dropped)
 * and reads or writes the bytes the 68000 would: words at even addresses,
 * longs at even addresses (not always 4-aligned: two halves where needed).
 *
 * Names: docs/SYMBOLS.md (where each one comes from and how sure it is).
 * Only addresses whose meaning SYMBOLS.md gives are named here. */
#ifndef KOF_NATIVE_NRAM_H
#define KOF_NATIVE_NRAM_H
#include <stdint.h>
#include <string.h>
#include "neo/neo_hw.h"

#define NRAM (NEO.ram)
#define NRAM_P(a) (NRAM + ((uint32_t)(a) & 0xffffu))

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define NRAM_BE16(x) (x)
#define NRAM_BE32(x) (x)
#else
#define NRAM_BE16(x) __builtin_bswap16(x)
#define NRAM_BE32(x) __builtin_bswap32(x)
#endif

static inline uint8_t  RD8(uint32_t a)  { return *NRAM_P(a); }
static inline uint16_t RD16(uint32_t a) { uint16_t v; memcpy(&v, __builtin_assume_aligned(NRAM_P(a), 2), 2); return NRAM_BE16(v); }
/* a long at an even address: a 2-aligned type, so the compiler uses its unaligned load and store (lwl/lwr and
 * swl/swr on the VR4300) instead of a copy through the stack */
typedef uint32_t nram_u32h __attribute__((aligned(2), may_alias));
static inline uint32_t RD32(uint32_t a) { return NRAM_BE32(*(const nram_u32h *)NRAM_P(a)); }
static inline void WR8(uint32_t a, uint8_t v)   { *NRAM_P(a) = v; }
static inline void WR16(uint32_t a, uint16_t v) { v = NRAM_BE16(v); memcpy(__builtin_assume_aligned(NRAM_P(a), 2), &v, 2); }
static inline void WR32(uint32_t a, uint32_t v) { *(nram_u32h *)NRAM_P(a) = NRAM_BE32(v); }
/* signed reads (the 68000's .w/.b operands sign-extended into an address register) */
static inline int8_t  RD8S(uint32_t a)  { return (int8_t)RD8(a); }
static inline int16_t RD16S(uint32_t a) { return (int16_t)RD16(a); }

/* ---- named work RAM (docs/SYMBOLS.md) ---- */
#define NRAM_A5_BASE        0x108000u   /* a5 throughout the game */
#define NRAM_IRQ_COUNT      0x10008cu   /* long: +1 at every interrupt (0x00a428) */
#define NRAM_IRQ_COUNT_LO   0x10008eu   /* word: its low half, part of the random seed */
#define NRAM_RNG_CALLS      0x100090u   /* word: calls of the random routine (0x0033b8) */
#define NRAM_OBJ_LIST       0x100300u   /* object list of 0x0033d0: 0x200-byte objects to 0x107fff */
#define NRAM_OBJ_SIZE       0x200u
#define NRAM_PLAYER1        0x108100u   /* fighter structures, 0x200 bytes each */
#define NRAM_PLAYER2        0x108300u
#define NRAM_PLAYER_SIZE    0x200u
#define NRAM_STAGE          0x10a7eau   /* byte: stage (low nibble) */
#define NRAM_STAGE_VARIANT  0x10a7f1u
#define NRAM_ROUND_CLOCK    0x10a83au   /* byte: round clock, BCD (from 0x60) */
#define NRAM_ROUND_SUBCOUNT 0x10a83bu   /* byte: -1 per IRQ, the clock steps at 0 */
#define NRAM_ROUND_RELOAD   0x10a83cu   /* byte: the subcounter's reload (0x32) */
#define NRAM_ROUND_FLAGS    0x10a83du   /* byte: bit 7 time over or stopped, bit 2 one-IRQ count */
#define NRAM_TEAM1_CURRENT  0x10a84du   /* byte: current fighter of team 1P */
#define NRAM_TEAM1          0x10a84eu   /* 3 bytes: team 1P (sprite sets of the three) */
#define NRAM_TEAM1_ORDER    0x10a854u   /* 3 bytes */
#define NRAM_TEAM2_CURRENT  0x10a85eu
#define NRAM_TEAM2          0x10a85fu
#define NRAM_TEAM2_ORDER    0x10a865u
#define NRAM_ATTACKERS      0x10bf20u   /* words; count (byte) at NRAM_ATTACKERS_N */
#define NRAM_ATTACKERS_N    0x10c020u
#define NRAM_DEFENDERS      0x10bfa0u
#define NRAM_DEFENDERS_N    0x10c022u
#define NRAM_PAD1_REAL      0x10da40u   /* P1's pad copied by 0x00a4f4 */
#define NRAM_PAD2_REAL      0x10da41u   /* P2's, by 0x00a554 */
#define NRAM_HIT_STOP_VALS  0x10ebc2u   /* 3 bytes: hitstop attacker, defender, hitstun */

#endif
