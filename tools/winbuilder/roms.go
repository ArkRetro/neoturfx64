package main

const appTitle = "PULSTAR N64 - Port by ArkRetro"
const outName = "pulstar.z64"
const keyLabel = "pulstar n64 payload key v1"
const magic = "PULSTPK1"

// The two MAME sets the user gives, in the order they are asked for.
var zipNames = []struct{ file, what string }{
	{"pulstar.zip", "ROM de MAME"},
	{"neogeo.zip", "BIOS de Neo Geo de MAME"},
}

// MAME 0.264 dumps the cartridge is derived from (names, sizes, CRC-32 and
// SHA-1 of `mame -listxml pulstar`, docs/PULSTAR_ROM.md, the table of tools/verify_rom.py), in key
// order: the 14 files of pulstar.zip and the 4 of neogeo.zip the port reads.
var required = []romFile{
	{"pulstar", "089-p1.p1", 1048576, 0x5e5847a2, "b864d0ec4184b785569ddbf67c2115b5ab86ee3e"},
	{"pulstar", "089-p2.sp2", 2097152, 0x028b774c, "fc5da2821a5072f2b78245fc59b6e3eeef116d16"},
	{"pulstar", "089-s1.s1", 131072, 0xc79fc2c8, "914c224fb3c461a68d7425cae724cf22bd5f985d"},
	{"pulstar", "089-m1.m1", 131072, 0xff3df7c7, "59d2ef64f734f6026073b365300221909057a512"},
	{"pulstar", "089-v1.v1", 4194304, 0x6f726ecb, "e8e2a46af690ce6c7ee64a58ab5010d22df9548c"},
	{"pulstar", "089-v2.v2", 4194304, 0x9d2db551, "83f7e5db7fb1502ceadcd334df90b11b1bba78e5"},
	{"pulstar", "089-c1.c1", 4194304, 0xf4e97332, "54693827a99836e7d61c45d495dd78bf3fcf1544"},
	{"pulstar", "089-c2.c2", 4194304, 0x836d14da, "99cc4f9b764503eff7849ff2977d90bb47c5564a"},
	{"pulstar", "089-c3.c3", 4194304, 0x913611c4, "9664eb1fe1e6f8c3ddeeff872d38ea920ed38a82"},
	{"pulstar", "089-c4.c4", 4194304, 0x44cef0e3, "34f6f348ba86a2a06cb9c43a16b97cf6ee6158ac"},
	{"pulstar", "089-c5.c5", 4194304, 0x89baa1d7, "976c745c44967de61e2a23227835be580b1d283a"},
	{"pulstar", "089-c6.c6", 4194304, 0xb2594d56, "685c0bf8ff76c76e41c2ceaebb96349634cfdb2e"},
	{"pulstar", "089-c7.c7", 2097152, 0x6a5618ca, "9a1d5f998b0dfabacf9dad45c94bef2bb43e5e0c"},
	{"pulstar", "089-c8.c8", 2097152, 0xa223572d, "2791b1212f57937b2b2a95bc9e420c06d0c37669"},
	{"neogeo", "sp-s2.sp1", 131072, 0x9036d879, "4f5ed7105b7128794654ce82b51723e16e389543"},
	{"neogeo", "sfix.sfix", 131072, 0xc2ea0cfd, "fd4a618cdcdbf849374f0a50dd8efe9dbab706c3"},
	{"neogeo", "000-lo.lo", 131072, 0x5a86cff2, "5992277debadeb64d1c1c64b0a92d9293eaf7e4a"},
	{"neogeo", "sm1.sm1", 131072, 0x94416d67, "42f9d7ddd6c0931fd64226a60dc73602b2819dcf"},
}
