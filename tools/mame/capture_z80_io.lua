-- Every I/O access of the Z80 (242-m1 driver) from power-on, with its time
-- (MAME 0.264, euro BIOS): z80io_boot.log, one line per access,
-- "R|W port data seconds attoseconds" (the time is the Z80's local time at
-- the access). Used to check the YM2610 timers / IRQ model against the IRQs
-- of the trace windows (tools/mame/trace_z80.lua) and to drive the Z80+YM
-- loop with only the 68000's latch. Stops at the end of frame
-- KOF_IO_FRAMES.
if kof_io_started then return end
kof_io_started = true
local out = assert(os.getenv('KOF_CAPTURE_DIR'))
local frames = tonumber(os.getenv('KOF_IO_FRAMES') or '4290')
local screen = manager.machine.screens[':screen']
local cpu = manager.machine.devices[':audiocpu']
local iosp = cpu.spaces['io']
local log = io.open(out .. '/z80io_boot.log', 'w')
local function tm() local t = manager.machine.time; return t.seconds, t.attoseconds end
local rtap = iosp:install_read_tap(0x0000, 0xffff, 'kof_io_r', function(offset, data, mask)
  local s, a = tm()
  log:write(string.format('R %04X %02X %d %d\n', offset, data & 0xff, s, a))
end)
local wtap = iosp:install_write_tap(0x0000, 0xffff, 'kof_io_w', function(offset, data, mask)
  local s, a = tm()
  log:write(string.format('W %04X %02X %d %d\n', offset, data & 0xff, s, a))
end)
emu.register_frame_done(function()
  if screen:frame_number() == frames then
    rtap:remove(); wtap:remove(); log:close()
    manager.machine:exit()
  end
end, 'frame')
