package main

const appTitle = "NEO TURF MASTERS N64 - Port by ArkRetro"
const outName = "neoturfmasters.z64"
const keyLabel = "turfmast n64 payload key v1"
const magic = "TURFMPK1"

// The two MAME sets the user gives, in the order they are asked for.
var zipNames = []struct{ file, what string }{
	{"turfmast.zip", "ROM de MAME"},
	{"neogeo.zip", "BIOS de Neo Geo de MAME"},
}

// MAME 0.264 dumps the cartridge is derived from (names, sizes, CRC-32 and
// SHA-1 of `mame -listxml turfmast`, docs/TURFMAST_ROM.md, the table of tools/verify_rom.py), in key
// order: the 9 files of turfmast.zip and the 4 of neogeo.zip the port reads.
var required = []romFile{
	{"turfmast", "200-p1.p1", 2097152, 0x28c83048, "e7ef87e1de21d2bb17ef17bb08657e92363f0e9a"},
	{"turfmast", "200-s1.s1", 131072, 0x9a5402b2, "ae1a0b5450869d61b2bb23671c744d3dda8769c4"},
	{"turfmast", "200-m1.m1", 131072, 0x9994ac00, "7bded797f3b80fd00bcbe451ac0abe6646b19a14"},
	{"turfmast", "200-v1.v1", 2097152, 0x00fd48d2, "ddfee09328632e598fd51537b3ae8593219b2111"},
	{"turfmast", "200-v2.v2", 2097152, 0x082acb31, "2f1c053040e9d50a6d45fd7bea1b96742bae694f"},
	{"turfmast", "200-v3.v3", 2097152, 0x7abca053, "e229bc0ea82a371d6ee8fd9fe442b0fd141d0a71"},
	{"turfmast", "200-v4.v4", 2097152, 0x6c7b4902, "d55e0f542d928a9a851133ff26763c8236cbbd4d"},
	{"turfmast", "200-c1.c1", 4194304, 0x8e7bf41a, "148eb747f2f4d8e921eb0411c88a636022ceab80"},
	{"turfmast", "200-c2.c2", 4194304, 0x5a65a8ce, "d6c7afe035411f3eacdf6868d36f91572dd593e0"},
	{"neogeo", "sp-s2.sp1", 131072, 0x9036d879, "4f5ed7105b7128794654ce82b51723e16e389543"},
	{"neogeo", "sfix.sfix", 131072, 0xc2ea0cfd, "fd4a618cdcdbf849374f0a50dd8efe9dbab706c3"},
	{"neogeo", "000-lo.lo", 131072, 0x5a86cff2, "5992277debadeb64d1c1c64b0a92d9293eaf7e4a"},
	{"neogeo", "sm1.sm1", 131072, 0x94416d67, "42f9d7ddd6c0931fd64226a60dc73602b2819dcf"},
}
