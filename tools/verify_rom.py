#!/usr/bin/env python3
"""Checks the user's MAME 0.264 files (GAME.zip, neogeo.zip) by content and
extracts the regions the port reads into build/rom/ (never in git).
The table is MAME 0.264's `-listxml GAME` (tools/game.py: names, sizes,
CRC-32, SHA-1), the BIOS files those of the euro set.

  verify_rom.py [--game GAME] GAME.zip neogeo.zip [OUT_DIR]   (GAME: $GAME, else pulstar)"""
import hashlib, os, sys, zipfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import game as G

def main():
    args = sys.argv[1:]
    name = os.environ.get('GAME', 'pulstar')
    if args[:1] == ['--game']: name = args[1]; args = args[2:]
    if len(args) < 2 or name not in G.GAMES:
        sys.exit("uso: verify_rom.py [--game GAME] GAME.zip neogeo.zip [OUT_DIR]")
    out = Path(args[2] if len(args) > 2 else "build/rom")
    want = {}
    for fname, size, crc, sha1, region, _ in G.roms(name):
        want[(size, crc)] = (fname, sha1, region)
    found = {}
    for zpath in args[:2]:
        with zipfile.ZipFile(zpath) as z:
            for info in z.infolist():
                key = (info.file_size, info.CRC)
                if key in want and want[key][0] not in found:
                    data = z.read(info)
                    fname, sha1, _ = want[key]
                    if hashlib.sha1(data).hexdigest() != sha1:
                        sys.exit(f"{fname}: SHA-1 distinto en {zpath}")
                    found[fname] = data
    missing = [v[0] for v in want.values() if v[0] not in found]
    if missing:
        sys.exit("faltan: " + " ".join(missing))
    out.mkdir(parents=True, exist_ok=True)
    for fname, data in found.items():
        (out / fname).write_bytes(data)
    (out / '.game').write_text(name + '\n')
    print(f"ok: {name}, {len(found)} ficheros de MAME 0.264 verificados en {out}")

if __name__ == "__main__":
    main()
