-- capture_chain_video.lua plus the video state at every IRQ1 (lane B, for
-- kof98-native-check's per-interrupt video check, docs/INTEGRATION.md 1.6.1).
-- A read tap on the IRQ1 vector (0x000064, read once by the 68000 when it
-- takes the interrupt, before the handler's first instruction) appends to
-- KOF_CAPTURE_DIR/vidirq.bin, per vector read:
--   u32 sequence number (1 = first), u64 the 68000's cycle (machine time x
--   12 MHz), u8 the system latch's outputs (hc259 Q, bit 7 = palette bank),
--   the LSPC video RAM (0x8800 words, the spritegen's m_videoram) and the
--   palette RAM the 68000 sees (0x1000 words at 0x400000, the current bank),
--   all little-endian words.
-- The palette is read through the 68000's address space with the debugger's
-- watchpoints disabled, so that the reads stay out of the I/O log.
-- tools/build_native_check_romfs.py pairs each record with the IN line whose
-- cycle it precedes and writes vid.bin (the CRC-32s).
if KOF_CHAIN_VIDIRQ_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG() end
  return
end
KOF_CHAIN_VIDIRQ_LOADED=true
local dir=debug.getinfo(1,'S').source:match('^@(.*/)') or './'
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
dofile(dir..'capture_chain_video.lua')
local dbg=assert(manager.machine.debugger)
local cpu=manager.machine.devices[':maincpu'].spaces.program
local vram=emu.item(manager.machine.devices[':spritegen'].items['0/m_videoram'])
local q=emu.item(manager.machine.devices[':systemlatch'].items['0/m_q'])
assert(vram.count==0x8800 and vram.size==2)
local f=assert(io.open(out..'/vidirq.bin','wb'))
local seq,last=0,nil
-- KOF_VIDIRQ_WINDOW=1: in a window capture (KOF_FIRST > 1) the records start where capture_chain.lua's IN lines do
-- (its breakpoints are set at the frame_done of frame KOF_FIRST-1), not at power-on
local wfirst=os.getenv('KOF_VIDIRQ_WINDOW') and tonumber(os.getenv('KOF_FIRST') or '1') or 1
local wframe=0
if wfirst>1 then emu.register_frame_done(function() wframe=wframe+1 end) end
-- the debugger's own reads of 0x64 (capture_chain's IN breakpoint saves the
-- vector table, e<n>_vec.bin, a few cycles after the vector fetch) are
-- skipped: two interrupts are always far more than 1000 cycles apart
KOF_VIDIRQ_TAP=cpu:install_read_tap(0x64,0x65,'kof_vidirq',function(a,d,m)
  local t=manager.machine.time
  local cyc=t.seconds*12000000+t.attoseconds//83333333333
  if wframe<wfirst-1 then return end
  if last and cyc-last<1000 then return end
  last=cyc;seq=seq+1
  dbg:command('wpdisable')
  -- (MAME 0.264's read_range: LAST is the last byte, STEP the address step)
  local pal=cpu:read_range(0x400000,0x401fff,16,2)
  local v=vram:read_block(0,0x11000)
  if seq==200 then   -- the byte order of both, once, against word reads
    local bad=0
    for i=0,0x87ff do if v:byte(2*i+1)+256*v:byte(2*i+2)~=vram:read(i) then bad=bad+1 end end
    for i=0,0xfff do if pal:byte(2*i+1)+256*pal:byte(2*i+2)~=cpu:read_u16(0x400000+2*i) then bad=bad+1 end end
    print(string.format('kof vidirq: record 200, %d bytes of palette, %d words different from word reads',#pal,bad))
  end
  dbg:command('wpenable')
  f:write(string.pack('<I4I8B',seq,cyc,q:read(0)),v,pal)
  f:flush()
end)
