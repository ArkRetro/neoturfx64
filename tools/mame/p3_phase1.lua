-- P3 (docs/P3_SONIDO.md): a capture's inputs replayed (KOF_INPUTS, the format of tools/mame/cov_sum.lua) with
-- -wavwrite, logging in KOF_CAPTURE_DIR/cmds.tsv every byte the Z80 driver takes from the sound latch (its read of
-- port 0x00, with the emulated time and the Z80's PC) and in frames.tsv the emulated time of every frame. Inputs
-- only: no RAM or register is written. Stops at KOF_END_FRAME.
if p3_started then return end
p3_started = true
local out = assert(os.getenv('KOF_CAPTURE_DIR'))
local last = tonumber(os.getenv('KOF_END_FRAME') or '9100')
local events = {}
for l in io.lines(assert(os.getenv('KOF_INPUTS'))) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); events[f] = events[f] or {}; table.insert(events[f], {port, field, tonumber(val)}) end
end
local cmds = assert(io.open(out .. '/cmds.tsv', 'w'))
local frames = assert(io.open(out .. '/frames.tsv', 'w'))
local z = manager.machine.devices[':audiocpu']
p3_tap = z.spaces['io']:install_read_tap(0x0000, 0xffff, 'p3latch', function(offset, data, mask)
  if offset & 0xff ~= 0 then return data end
  cmds:write(string.format('%s\t%d\t%04X\n', tostring(manager.machine.time), data & 0xff, z.state['PC'].value))
  return data
end)
-- the 68000's writes of the latch (a debugger watchpoint: Lua write taps on 0x320000 are dropped by the Neo Geo map
-- in 0.264) go to debug.log (-debuglog) as "P3W value totalcycles"; every frame logs "P3F frame totalcycles" there
-- and its emulated time in frames.tsv, so that a write's time is its frame's time plus the cycles since, at 12 MHz
local dbg = assert(manager.machine.debugger, 'needs -debug -debugger none -debuglog')
dbg:command('wpset 320000,1,w,1,{printf "P3W %X %d\\n",wpdata,totalcycles; g}')
-- every Z80 write to the YM2610 (ports 4-7) with its emulated time: ym.log as tools/mame/render_sound_commands.lua's
-- KOF_YM_LOG, for tools/p3_sim.py's key-on check
local ym = assert(io.open(out .. '/ym.log', 'w'))
p3_ym = z.spaces['io']:install_write_tap(0x0000, 0xffff, 'p3ym', function(offset, data, mask)
  local port = offset & 0xff
  if port < 4 or port > 7 then return end
  local t = manager.machine.time
  ym:write(string.format('%d %d %d %d %d\n', t.seconds, t.attoseconds, port, data & 0xff, z.state['PC'].value))
end)
local frame = 0
emu.register_frame_done(function()
  frame = frame + 1
  dbg:command(string.format('printf "P3F %d %%d\\n",totalcycles', frame))
  for _, e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  frames:write(string.format('%d\t%s\n', frame, tostring(manager.machine.time)))
  if frame >= last then cmds:close(); frames:close(); ym:close(); manager.machine:exit() end
end)
