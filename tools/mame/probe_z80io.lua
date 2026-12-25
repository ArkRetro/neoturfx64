-- probe_z80io.lua (carril B, Pulstar audio): every Z80 I/O access as "R|W port data seconds attoseconds" (MAME's
-- time at the access, as tools/mame/capture_z80_io.lua) in KOF_PROBE_OUT/z80io.txt, with tools/mame/run_probe.sh
-- (KOF_PROBE_SCRIPT=probe_z80io.lua, KOF_INPUTS, KOF_PROBE_END; frame 1 is the first frame_done, as probe_ym.lua).
-- Against the model: tools/recomp/nathost.c NATHOST_IO_LOG (time = Z80 cycle * 250 000 000 000 as).
if KOF_PROBE_Z80IO_LOADED then return end
KOF_PROBE_Z80IO_LOADED = true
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
local io_ = manager.machine.devices[':audiocpu'].spaces['io']
local ports = manager.machine.ioport.ports
local frame, ii = 0, 1
local fh = assert(io.open(out .. '/z80io.txt', 'w'))
local function tm() local t = manager.machine.time; return t.seconds, t.attoseconds end
local rtap, wtap
local function install()
  rtap = io_:install_read_tap(0x0000, 0xffff, 'zr', function(offset, data, mask)
    local s, a = tm(); fh:write(string.format('R %04X %02X %d %d\n', offset, data & 0xff, s, a))
  end)
  wtap = io_:install_write_tap(0x0000, 0xffff, 'zw', function(offset, data, mask)
    local s, a = tm(); fh:write(string.format('W %04X %02X %d %d\n', offset, data & 0xff, s, a))
  end)
end
install()
emu.add_machine_reset_notifier(install)
emu.register_frame_done(function()
  frame = frame + 1
  rtap:reinstall(); wtap:reinstall()
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  if frame >= last then fh:close(); manager.machine:exit() end
end)
