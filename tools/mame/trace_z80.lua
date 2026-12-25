-- Z80 (242-m1 driver) trace for the recompiler bench (MAME 0.264, euro BIOS).
-- At the end of video frame KOF_TRACE_FRAME it dumps the Z80 state and its
-- whole 64 KB view (z80snap.txt, z80mem.bin), starts the debugger trace of
-- :audiocpu with every register and totalcycles before each instruction
-- (z80trace.log), and logs every I/O access of the Z80 in order
-- (z80io.log: "R port data" / "W port data sec atto"). It stops after
-- KOF_TRACE_FRAMES frames and dumps the state again (z80snap_end.txt,
-- z80mem_end.bin). Launch with -debug -debugger none.
-- KOF_TRACE_FRAME=-1 starts at power-on: the script runs at time 0, before
-- the first instruction, and the window ends at frame KOF_TRACE_FRAMES.
-- z80sys.log records, in the same order as z80io.log, the 68000's writes to
-- the audio ROM select (system latch bit 5, 0x3A000B / 0x3A001B: "S 0|1")
-- and machine resets ("RESET"), each with the number of z80io.log lines
-- written before it, the time and the Z80's PC at that point.
if kof_trace_started then return end
kof_trace_started = true
local out = assert(os.getenv('KOF_CAPTURE_DIR'))
local start = tonumber(os.getenv('KOF_TRACE_FRAME') or '545')
local frames = tonumber(os.getenv('KOF_TRACE_FRAMES') or '60')
local dbg = assert(manager.machine.debugger, 'Launch MAME with -debug -debugger none')
local screen = manager.machine.screens[':screen']
local cpu = manager.machine.devices[':audiocpu']
local iosp = cpu.spaces['io']
local log, rtap, wtap, slog, stap, nio = nil, nil, nil, nil, nil, 0

local function snapshot(sfx)
  local f = io.open(out .. '/z80snap' .. sfx .. '.txt', 'w')
  for _, r in ipairs({'PC','SP','AF','BC','DE','HL','IX','IY','AF2','BC2','DE2','HL2',
                       'WZ','R','I','IM','IFF1','IFF2','HALT'}) do
    f:write(string.format('%s %X\n', r, cpu.state[r].value))
  end
  f:close()
  local m = io.open(out .. '/z80mem' .. sfx .. '.bin', 'wb')
  local sp = cpu.spaces['program']
  for a = 0, 0xffff do m:write(string.char(sp:read_u8(a))) end
  m:close()
end

local function begin()
    snapshot('')
    slog = io.open(out .. '/z80sys.log', 'w')
    local mp = manager.machine.devices[':maincpu'].spaces['program']
    stap = mp:install_write_tap(0x3a0000, 0x3bffff, 'kof_sys_w', function(offset, data, mask)
      -- hc259 write_a3, umask 0x00ff: word offset bits 0-2 = latch bit, bit 3 = value
      local w = (offset & 0x1f) >> 1
      if (w & 7) == 5 and (mask & 0xff) ~= 0 then
        local t = manager.machine.time
        slog:write(string.format('S %d %d %d %d %04X\n', (w >> 3) & 1, nio, t.seconds, t.attoseconds, cpu.state['PC'].value))
      end
    end)
    pcall(function()
      kof_reset_sub = emu.add_machine_reset_notifier(function()
        local t = manager.machine.time
        slog:write(string.format('RESET %d %d %d\n', nio, t.seconds, t.attoseconds))
      end)
    end)
    log = io.open(out .. '/z80io.log', 'w')
    rtap = iosp:install_read_tap(0x0000, 0xffff, 'kof_z80_r', function(offset, data, mask)
      log:write(string.format('R %04X %02X\n', offset, data & 0xff)); nio = nio + 1
    end)
    wtap = iosp:install_write_tap(0x0000, 0xffff, 'kof_z80_w', function(offset, data, mask)
      local t = manager.machine.time
      log:write(string.format('W %04X %02X %d %d\n', offset, data & 0xff, t.seconds, t.attoseconds)); nio = nio + 1
    end)
    dbg.visible_cpu = cpu
    dbg:command('trace ' .. out .. '/z80trace.log,:audiocpu,noloop,{tracelog "%X %X %X %X %X %X %X %X %X %X ",pc,sp,af,bc,de,hl,ix,iy,af2,bc2;tracelog "%X %X %X %X %X %X %X %X %X %d\\n",de2,hl2,wz,r,i,im,iff1,iff2,halt,totalcycles}')
end
if start < 0 then
  begin()
  -- tracelog writes through the debugger's visible CPU, the 68000 after the
  -- initial stop: a one-shot breakpoint at the Z80's first instruction makes
  -- it the Z80 for the rest of the run (that instruction is traced before
  -- the stop, without its register line: run_trace_z80.sh adds it)
  cpu.debug:bpset(0, '1', 'bpclear')
end

emu.register_frame_done(function()
  local n = screen:frame_number()
  if n == start then
    begin()
  elseif log and n == (start < 0 and 0 or start) + frames then
    dbg:command('trace off,:audiocpu')
    rtap:remove(); wtap:remove(); stap:remove()
    log:close(); log = nil; slog:close()
    snapshot('_end')
    manager.machine:exit()
  end
end, 'frame')
