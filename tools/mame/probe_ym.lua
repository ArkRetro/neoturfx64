-- probe_ym.lua (carril B, Pulstar audio): the Z80's YM2610 register writes (I/O ports 4/5: port A address/data,
-- 6/7: port B; the Z80 puts A on the high address byte, so the tap covers all 64K) per frame, with tools/mame/run_probe.sh (KOF_PROBE_SCRIPT=probe_ym.lua, KOF_INPUTS, KOF_PROBE_END):
-- KOF_PROBE_OUT/ym.txt has "frame A|B reg value" for every data write. Frame 1 is the first frame_done.
if KOF_PROBE_YM_LOADED then return end
KOF_PROBE_YM_LOADED = true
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
local fh = assert(io.open(out .. '/ym.txt', 'w'))
local addr = {0, 0}
local tap
local function install()
  tap = io_:install_write_tap(0x0000, 0xffff, 'ym', function(offset, data, mask)
    local o = offset & 0xff
    if o == 4 then addr[1] = data & 0xff elseif o == 6 then addr[2] = data & 0xff
    elseif o == 5 then fh:write(string.format('%d A %02x %02x\n', frame, addr[1], data & 0xff))
    elseif o == 7 then fh:write(string.format('%d B %02x %02x\n', frame, addr[2], data & 0xff)) end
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
