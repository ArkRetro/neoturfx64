#!/bin/sh
# tools/ghidra_decomp.sh [ADDR...]: Ghidra's decompiled C of kof98's 68000 functions, as a help to read a routine
# before translating it by hand (lane A's tools/recomp/nat_hand.h). Not code to paste: Ghidra's C has no cycles, and
# the condition flags only where it saw them used.
#
# Ghidra headless (support/analyzeHeadless) with the 68000 processor module (language 68000:BE:32:MC68020: Ghidra
# has no plain 68000 variant; kof98 uses only 68000 instructions). The memory, as the 68000 sees it:
#   0x000000-0x0fffff  build/prog/p68k.bin's first 1 MB (P ROM, tools/kof98_program.py)
#   0x100000-0x10ffff  work RAM (uninitialised)
#   0x200000-0x2fffff  P ROM bank KOF_BANK (default 1: the one 0x5f24 maps for its objects) of p68k.bin
#   0x300000-0x3fffff  I/O (uninitialised)
#   0x400000-0x401fff  palette RAM (uninitialised)
#   0xc00000-0xc1ffff  BIOS, build/rom/sp-s2.sp1 (word-swapped there, as MAME's ROM_LOAD16_WORD_SWAP)
#   0xd00000-0xd0ffff  backup RAM (uninitialised)
# A5 = 0x108000 everywhere (kof98's global base, native_rt.h NAT_A5), so a5-relative globals come out as addresses.
# A function is made at each PC of build/native/hot.txt (tools/native_hot.sh) and at each ADDR, then Ghidra's
# auto-analysis runs (once: the project is kept), then the C of each ADDR (default: every PC of hot.txt) goes to
# OUT/XXXXXX.c, OUT/all.c has them all.
#
# Everything it writes is derived from the ROM: it stays in build/ (OUT defaults to build/ghidra/c), never in git.
# Environment: GHIDRA_HOME (default /workspace/ghidra/ghidra_11.4.2_PUBLIC; the official release zip from GitHub,
# NationalSecurityAgency/ghidra, sha256 795a02076af16257bd6f3f4736c4fc152ce9ff1f95df35cd47e2adc086e037a6), a JDK 21,
# OUT, HOT (default build/native/hot.txt), KOF_BANK, FRESH=1 (import and analyse again).
#   tools/ghidra_decomp.sh 006118 005F24
set -e
GH=${GHIDRA_HOME:-/workspace/ghidra/ghidra_11.4.2_PUBLIC}
HOT=${HOT:-build/native/hot.txt}; OUT=${OUT:-build/ghidra/c}; BANK=${KOF_BANK:-1}
W=build/ghidra; mkdir -p $W/in $W/proj $W/scripts "$OUT"
[ -x $GH/support/analyzeHeadless ] || { echo "no Ghidra in $GH (GHIDRA_HOME)"; exit 1; }
[ -f build/prog/p68k.bin ] && [ -f build/rom/sp-s2.sp1 ] || { echo "needs build/prog/p68k.bin and build/rom/sp-s2.sp1"; exit 1; }
[ -f "$HOT" ] || { echo "no $HOT (tools/native_hot.sh)"; exit 1; }
python3 - "$BANK" <<'EOF'
import sys
img = open('build/prog/p68k.bin', 'rb').read(); bank = int(sys.argv[1])
open('build/ghidra/in/p_fixed.bin', 'wb').write(img[:0x100000])
open('build/ghidra/in/p_bank.bin', 'wb').write(img[0x100000 + bank * 0x100000:0x200000 + bank * 0x100000])
b = open('build/rom/sp-s2.sp1', 'rb').read(); s = bytearray(len(b)); s[0::2] = b[1::2]; s[1::2] = b[0::2]
open('build/ghidra/in/bios.bin', 'wb').write(bytes(s))
EOF
cat > $W/scripts/KofDecomp.java <<'EOF'
// tools/ghidra_decomp.sh's script: memory blocks, A5, functions, analysis (setup), the C of a list of functions (decomp)
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import java.io.*;
import java.math.BigInteger;
import java.nio.file.*;
import java.util.*;

public class KofDecomp extends GhidraScript {
    Address a(long x) { return currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(x); }
    void block(String name, long at, String file) throws Exception {
        if (currentProgram.getMemory().getBlock(name) != null) return;
        File f = new File(file);
        try (InputStream in = new FileInputStream(f)) {
            MemoryBlock b = currentProgram.getMemory().createInitializedBlock(name, a(at), in, f.length(), monitor, false);
            b.setRead(true); b.setWrite(false); b.setExecute(true);
        }
    }
    void ram(String name, long at, long len) throws Exception {
        if (currentProgram.getMemory().getBlock(name) != null) return;
        MemoryBlock b = currentProgram.getMemory().createUninitializedBlock(name, a(at), len, false);
        b.setRead(true); b.setWrite(true); b.setVolatile(name.startsWith("io"));
    }
    List<Long> pcs(String hot) throws Exception {
        List<Long> r = new ArrayList<>();
        for (String l : Files.readAllLines(Paths.get(hot))) {
            l = l.trim(); if (l.isEmpty() || l.startsWith("#")) continue;
            r.add(Long.parseLong(l.split("\\s+")[0], 16));
        }
        return r;
    }
    void func(long pc) throws Exception {
        Address x = a(pc);
        if (currentProgram.getMemory().getBlock(x) == null) return;
        if (getInstructionAt(x) == null) disassemble(x);
        if (getFunctionAt(x) == null) createFunction(x, String.format("f_%06X", pc));
    }
    @Override public void run() throws Exception {
        String[] args = getScriptArgs();   // setup IN HOT ADDRS | decomp HOT OUT ADDRS
        if (args[0].equals("setup")) {
            String in = args[1];
            // 0x000000-0x0fffff: the import itself (p_fixed.bin, BinaryLoader at 0)
            ram("work_ram", 0x100000L, 0x10000L);
            block("p_bank", 0x200000L, in + "/p_bank.bin");
            // volatile: the bank changes (a write to 0x2ffffe, then 0x200000 read until it answers): without it
            // Ghidra folds those reads to the bank in the file and drops the wait loops (0x5f24 came out endless)
            currentProgram.getMemory().getBlock("p_bank").setVolatile(true);
            ram("io", 0x300000L, 0x100000L);
            ram("palette", 0x400000L, 0x2000L);
            block("bios", 0xc00000L, in + "/bios.bin");
            ram("backup_ram", 0xd00000L, 0x10000L);
            Register a5 = currentProgram.getRegister("A5");
            ProgramContext ctx = currentProgram.getProgramContext();
            for (MemoryBlock b : currentProgram.getMemory().getBlocks())
                if (b.isInitialized()) ctx.setValue(a5, b.getStart(), b.getEnd(), BigInteger.valueOf(0x108000L));
            List<Long> l = pcs(args[2]);
            for (String s : args[3].split(",")) if (!s.isEmpty()) l.add(Long.parseLong(s, 16));
            for (long pc : l) func(pc);
            analyzeAll(currentProgram);
            for (long pc : l) func(pc);   // (again: analysis may have cleared a bad start)
            println("KOFDECOMP setup: " + l.size() + " functions asked, " + currentProgram.getFunctionManager().getFunctionCount() + " in the program");
            return;
        }
        List<Long> l = new ArrayList<>();
        for (String s : args[3].split(",")) if (!s.isEmpty()) l.add(Long.parseLong(s, 16));
        if (l.isEmpty()) l = pcs(args[1]);
        DecompInterface d = new DecompInterface();
        DecompileOptions o = new DecompileOptions(); d.setOptions(o);
        d.toggleCCode(true); d.toggleSyntaxTree(true); d.setSimplificationStyle("decompile");
        d.openProgram(currentProgram);
        File out = new File(args[2]); out.mkdirs();
        int ok = 0;
        try (PrintWriter all = new PrintWriter(new File(out, "all.c"))) {
            for (long pc : l) {
                func(pc);
                Function f = getFunctionAt(a(pc));
                String c;
                if (f == null) c = String.format("/* 0x%06X: no function */\n", pc);
                else {
                    DecompileResults r = d.decompileFunction(f, 180, monitor);
                    c = r.decompileCompleted() ? r.getDecompiledFunction().getC() : String.format("/* 0x%06X: %s */\n", pc, r.getErrorMessage());
                    if (r.decompileCompleted()) ok++;
                }
                String head = String.format("/* ---- 0x%06X (Ghidra %s, A5 = 0x108000): to read, not to paste ---- */\n", pc, getGhidraVersion());
                try (PrintWriter w = new PrintWriter(new File(out, String.format("%06X.c", pc)))) { w.print(head + c); }
                all.print(head + c + "\n");
            }
        }
        d.dispose();
        println("KOFDECOMP decomp: " + ok + "/" + l.size() + " functions to " + out);
    }
}
EOF
ADDRS=$(echo "$*" | tr ' ' ',')
P=$W/proj; NAME=kof98
if [ -n "$FRESH" ] || [ ! -d $P/$NAME.rep ]; then
  rm -rf $P/$NAME.rep $P/$NAME.gpr
  $GH/support/analyzeHeadless $P $NAME -import $W/in/p_fixed.bin -overwrite -noanalysis \
    -processor 68000:BE:32:MC68020 -loader BinaryLoader -loader-baseAddr 0 -loader-blockName p_fixed_import \
    -scriptPath $W/scripts -postScript KofDecomp.java setup $W/in "$HOT" "$ADDRS" -log $W/setup.log > $W/setup.out 2>&1 \
    || { tail -30 $W/setup.out; exit 1; }
  grep KOFDECOMP $W/setup.out || true
fi
$GH/support/analyzeHeadless $P $NAME -process p_fixed.bin -noanalysis -readOnly \
  -scriptPath $W/scripts -postScript KofDecomp.java decomp "$HOT" "$OUT" "$ADDRS" -log $W/decomp.log > $W/decomp.out 2>&1 \
  || { tail -30 $W/decomp.out; exit 1; }
grep KOFDECOMP $W/decomp.out || { tail -30 $W/decomp.out; exit 1; }
