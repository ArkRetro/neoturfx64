#!/usr/bin/env python3
"""The game the build is for (Makefile GAME, default turfmast; docs/PORTING_NEW_GAME.md).

What changes from one Neo Geo cartridge to another, and nothing else: the MAME 0.264 ROM table (`mame -listxml
GAME`, names, sizes, CRC-32, SHA-1, region and offset), the cartridge hardware of MAME's driver (neogeo.cpp: the
machine config's cart type, its protection and encryption), and the names of the files the port reads. The BIOS
files are the euro set's (sp-s2.sp1, MAME 0.264 `-bios euro`), the same for every game.

  python3 tools/game.py GAME KEY      prints one value (for the Makefile and the shell scripts)

Keys: zip (the set's file name), prom_size (the 68000 program image: MAME's maincpu region), sprites (the C ROMs in
order, space separated), sprite_region (bytes), sprite_tiles (MAME's address mask + 1, in 16x16 tiles), fix, m1,
vroms, cart, title."""
import sys

BIOS = """\
sp-s2.sp1 131072 9036d879 4f5ed7105b7128794654ce82b51723e16e389543 mainbios 0
sfix.sfix 131072 c2ea0cfd fd4a618cdcdbf849374f0a50dd8efe9dbab706c3 fixedbios 0
000-lo.lo 131072 5a86cff2 5992277debadeb64d1c1c64b0a92d9293eaf7e4a zoomy 0
sm1.sm1 131072 94416d67 42f9d7ddd6c0931fd64226a60dc73602b2819dcf audiobios 0
"""

# MAME 0.264 `-listxml` (region cslot1:*, offsets in hex as MAME gives them), and the driver's machine config
GAMES = {
    # neogeo.cpp: GAME( 1995, pulstar, neogeo, neobase, neogeo, mvs_led_state, empty_init, ...): neobase =
    # mv1_fixed + cartslot_fixed("rom"): the plain cartridge, no protection, no encryption. ROM_START( pulstar ):
    # maincpu region 0x300000, p1 at 0, sp2 at 0x100000 (ROM_LOAD16_WORD_SWAP); sprites region 0x1c00000.
    'pulstar': dict(cart='rom', title='PULSTAR ARKRETRO', roms="""\
089-p1.p1 1048576 5e5847a2 b864d0ec4184b785569ddbf67c2115b5ab86ee3e maincpu 0
089-p2.sp2 2097152 028b774c fc5da2821a5072f2b78245fc59b6e3eeef116d16 maincpu 100000
089-s1.s1 131072 c79fc2c8 914c224fb3c461a68d7425cae724cf22bd5f985d fixed 0
089-m1.m1 131072 ff3df7c7 59d2ef64f734f6026073b365300221909057a512 audiocpu 0
089-v1.v1 4194304 6f726ecb e8e2a46af690ce6c7ee64a58ab5010d22df9548c adpcma 0
089-v2.v2 4194304 9d2db551 83f7e5db7fb1502ceadcd334df90b11b1bba78e5 adpcma 400000
089-c1.c1 4194304 f4e97332 54693827a99836e7d61c45d495dd78bf3fcf1544 sprites 0
089-c2.c2 4194304 836d14da 99cc4f9b764503eff7849ff2977d90bb47c5564a sprites 1
089-c3.c3 4194304 913611c4 9664eb1fe1e6f8c3ddeeff872d38ea920ed38a82 sprites 800000
089-c4.c4 4194304 44cef0e3 34f6f348ba86a2a06cb9c43a16b97cf6ee6158ac sprites 800001
089-c5.c5 4194304 89baa1d7 976c745c44967de61e2a23227835be580b1d283a sprites 1000000
089-c6.c6 4194304 b2594d56 685c0bf8ff76c76e41c2ceaebb96349634cfdb2e sprites 1000001
089-c7.c7 2097152 6a5618ca 9a1d5f998b0dfabacf9dad45c94bef2bb43e5e0c sprites 1800000
089-c8.c8 2097152 a223572d 2791b1212f57937b2b2a95bc9e420c06d0c37669 sprites 1800001
"""),
    # neogeo.cpp: GAME( 1996, turfmast, neogeo, neobase, ...): the plain "rom" cartridge, no protection, no encryption.
    # Its single p1 is 2 MB with the halves the other way round (ROM_LOAD16_WORD_SWAP at 0x100000, ROM_CONTINUE at 0):
    # p1_halves, applied by tools/game_program.py and tools/neo_split.py; the offset here is the region's start.
    'turfmast': dict(cart='rom', title='TURFMAST ARKRETRO', p1_halves=True, roms="""\
200-p1.p1 2097152 28c83048 e7ef87e1de21d2bb17ef17bb08657e92363f0e9a maincpu 0
200-s1.s1 131072 9a5402b2 ae1a0b5450869d61b2bb23671c744d3dda8769c4 fixed 0
200-m1.m1 131072 9994ac00 7bded797f3b80fd00bcbe451ac0abe6646b19a14 audiocpu 0
200-v1.v1 2097152 00fd48d2 ddfee09328632e598fd51537b3ae8593219b2111 adpcma 0
200-v2.v2 2097152 082acb31 2f1c053040e9d50a6d45fd7bea1b96742bae694f adpcma 200000
200-v3.v3 2097152 7abca053 e229bc0ea82a371d6ee8fd9fe442b0fd141d0a71 adpcma 400000
200-v4.v4 2097152 6c7b4902 d55e0f542d928a9a851133ff26763c8236cbbd4d adpcma 600000
200-c1.c1 4194304 8e7bf41a 148eb747f2f4d8e921eb0411c88a636022ceab80 sprites 0
200-c2.c2 4194304 5a65a8ce d6c7afe035411f3eacdf6868d36f91572dd593e0 sprites 1
"""),
    # neogeo.cpp: kof98 = mv1_fixed + cartslot_fixed("rom_kof98"): NEOGEO_KOF98 (protection_r at 0x100-0x103,
    # protection_w at 0x20aaaa) and the encrypted p1 (tools/kof98_program.py). The port's first game (KOF98X64).
    'kof98': dict(cart='rom_kof98', title='KOF98 ARKRETRO', roms="""\
242-p1.p1 2097152 8893df89 0452828785110601c65f667209fc2d2926cd3751 maincpu 0
242-p2.sp2 4194304 980aba4c 5e735929ec6c3ca5b2efae3c7de47bcbb8ade2c5 maincpu 200000
242-s1.s1 131072 7f7b4805 80ee6e5d0ece9c34ebca54b043a7cb33f9ff6b92 fixed 0
242-m1.m1 262144 4ef7016b 4182235e963bd70d398a79abeb54ab4d62887c48 audiocpu 0
242-v1.v1 4194304 b9ea8051 49606f64eb249263b3341b4f50cc1763c390b2af adpcma 0
242-v2.v2 4194304 cc11106e d3108bc05c9bf041d4236b2fa0c66b013aa8db1b adpcma 400000
242-v3.v3 4194304 044ea4e1 062a2f2e52098d73bc31c9ad66f5db8080395ce8 adpcma 800000
242-v4.v4 4194304 7985ea30 54ed5f0324de6164ea81943ebccb3e8d298368ec adpcma c00000
242-c1.c1 8388608 e564ecd6 78f22787a204f26bae9b2b1c945ddbc27143352f sprites 0
242-c2.c2 8388608 bd959b60 2c97c59e77c9a3fe7d664e741d37944f3d56c10b sprites 1
242-c3.c3 8388608 22127b4f bd0d00f889d9da7c6ac48f287d9ed8c605ae22cf sprites 1000000
242-c4.c4 8388608 0b4fa044 fa13c3764fae6b035a626601bc43629f1ebaaffd sprites 1000001
242-c5.c5 8388608 9d10bed3 4d44addc7c808649bfb03ec45fb9529da413adff sprites 2000000
242-c6.c6 8388608 da07b6a2 9c3f0da7cde1ffa8feca89efc88f07096e502acf sprites 2000001
242-c7.c7 8388608 f6d7a38a dd295d974dd4a7e5cb26a3ef3febcd03f28d522b sprites 3000000
242-c8.c8 8388608 c823e045 886fbf64bcb58bc4eabb1fc9262f6ac9901a0f28 sprites 3000001
"""),
}


def roms(game, bios=True):
    """[(name, size, crc, sha1, region, offset)] of the game, then the BIOS's"""
    out = []
    for line in (GAMES[game]['roms'] + (BIOS if bios else '')).splitlines():
        n, s, c, h, r, o = line.split()
        out.append((n, int(s), int(c, 16), h, r, int(o, 16)))
    return out


def region(game, name):
    return [r for r in roms(game, False) if r[4] == name]


def region_size(game, name):
    return max(o + (2 * s if name == 'sprites' else s) - (o & 1) for _, s, _, _, _, o in region(game, name))


def prom_size(game):
    """the maincpu region (kof98: MAME's 6 MB, whose last MB the CPU never sees; the port pages 5 MB of it)"""
    return 0x500000 if game == 'kof98' else region_size(game, 'maincpu')


def sprite_tiles(game):
    """MAME 0.264 neosprite_base_device::get_region_mask: the region's length rounded up to a power of two (in the
    optimized buffer, two pixels a byte of the region): the tiles past the region's end read the zeros MAME's
    resize gives them"""
    n = region_size(game, 'sprites')
    m = 1
    while m < n: m <<= 1
    return m // 0x80


def value(game, key):
    g = GAMES[game]
    if key == 'zip': return game + '.zip'
    if key == 'prom_size': return hex(prom_size(game))
    if key == 'sprites': return ' '.join(r[0] for r in region(game, 'sprites'))
    if key == 'sprite_region': return hex(region_size(game, 'sprites'))
    if key == 'sprite_tiles': return hex(sprite_tiles(game))
    if key == 'fix': return region(game, 'fixed')[0][0]
    if key == 'm1': return region(game, 'audiocpu')[0][0]
    if key == 'vroms': return ' '.join(r[0] for r in region(game, 'adpcma'))
    if key in g: return g[key]
    raise KeyError(key)


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in GAMES: sys.exit('usage: game.py {%s} KEY' % '|'.join(GAMES))
    print(value(sys.argv[1], sys.argv[2]))
