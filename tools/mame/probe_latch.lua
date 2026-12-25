-- probe_latch.lua (carril B, Pulstar audio): every 68000 write of the sound latch (0x320000, high byte) as
-- "frame value pc" lines in KOF_PROBE_OUT/latch.txt, with tools/mame/run_probe.sh (KOF_PROBE_SCRIPT=probe_latch.lua;
-- KOF_INPUTS drives the pads; exit at KOF_PROBE_END). Frame 1 is the first frame_done (no debugger, PLAN §4).
if KOF_PROBE_LATCH_LOADED then return end
KOF_PROBE_LATCH_LOADED = true
local out = assert(os.getenv('KOF_PROBE_OUT'))
local last = tonumber(os.getenv('KOF_PROBE_END') or '3000')
local inev = {}
local inf = os.getenv('KOF_INPUTS')
if inf and inf ~= '' then
  for line in io.lines(inf) do
    local f, p, n, v = line:match('^(%d+) (%S+) (.-) (%d+)$')
    if f then inev[#inev + 1] = {tonumber(f), p, n, tonumber(v)} end
  end
end
local cpu = manager.machine.devices[':maincpu']
local sp = cpu.spaces['program']
local pcst = cpu.state['CURPC']
local ports = manager.machine.ioport.ports
local frame, ii = 0, 1
local fh = assert(io.open(out .. '/latch.txt', 'w'))
local tap
local function install()
  tap = sp:install_write_tap(0x320000, 0x320001, 'latch', function(offset, data, mask)
    if mask & 0xff00 ~= 0 then fh:write(string.format('%d %02x %06x\n', frame, (data >> 8) & 0xff, pcst.value)) end
  end)
end
install()
emu.add_machine_reset_notifier(install)
emu.register_frame_done(function()
  frame = frame + 1
  tap:reinstall()
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  if frame >= last then fh:close(); manager.machine:exit() end
end)
