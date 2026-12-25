#!/usr/bin/env python3
"""Runs MAME 0.264 (the game of $GAME, default turfmast, BIOS euro) headless with tools/mame/capture_video.lua
(docs/VIDEO.md). Captures land in build/capture/<name>/ (ROM-derived: never in git).

  capture_video.py NAME --frames 300,900 [--inputs first:last:port:field;...]
                   [--survey N] [--last F] [--lut]
"""
import argparse, os, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
MAME = os.environ.get('KOF_MAME', '/usr/games/mame')
GAME = os.environ.get('GAME','turfmast')

def main():
    p = argparse.ArgumentParser()
    p.add_argument('name'); p.add_argument('--frames', default='')
    p.add_argument('--inputs', default=''); p.add_argument('--survey', type=int, default=0)
    p.add_argument('--last', type=int, default=0); p.add_argument('--lut', action='store_true')
    p.add_argument('--roms', default='/home/user/roms')
    a = p.parse_args()
    out = ROOT / 'build' / 'capture' / a.name
    out.mkdir(parents=True, exist_ok=True)
    home = ROOT / 'build' / 'mamehome'; home.mkdir(parents=True, exist_ok=True)
    last = a.last or (max([int(x) for x in a.frames.split(',') if x] or [0]) + 2)
    env = dict(os.environ, KOF_CAPTURE_DIR=str(out), KOF_CAPTURE_FRAMES=a.frames,
               KOF_CAPTURE_INPUTS=a.inputs, KOF_CAPTURE_SURVEY=str(a.survey),
               KOF_CAPTURE_LAST=str(last), KOF_CAPTURE_LUT='1' if a.lut else '0',
               XDG_RUNTIME_DIR=str(home), SDL_AUDIODRIVER='dummy')
    cmd = [MAME, GAME, '-bios', 'euro', '-rompath', a.roms, '-video', 'none', '-sound', 'none',
           '-nothrottle', '-skip_gameinfo', '-noreadconfig', '-homepath', str(home),
           '-cfg_directory', str(home / 'cfg'), '-nvram_directory', str(home / 'nvram'),
           '-autoboot_script', str(ROOT / 'tools/mame/capture_video.lua')]
    r = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    errs = [l for l in r.stdout.splitlines() if 'error' in l.lower() and 'XDG' not in l]
    if errs: print('\n'.join(errs)); sys.exit(1)
    print(out)

if __name__ == '__main__':
    main()
