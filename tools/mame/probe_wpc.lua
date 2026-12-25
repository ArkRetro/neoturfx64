-- probe_wpc.lua (carril B): every 68000 write to the bytes of KOF_PROBE_WPC (hex addresses, e.g. "10fdb6 10fdb7") as
-- "frame address data pc" lines in KOF_PROBE_OUT/wpc.txt, with tools/mame/run_probe.sh (KOF_PROBE_SCRIPT=probe_wpc.lua;
-- KOF_INPUTS drives the pads; exit at KOF_PROBE_END). Frame 1 is the first frame_done.
if KOF_PROBE_WPC_LOADED then return end
KOF_PROBE_WPC_LOADED = true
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
local log = io.open(out .. '/wpc.txt', 'w')
local taps = {}
for a in (os.getenv('KOF_PROBE_WPC') or ''):gmatch('%x+') do
  local addr = tonumber(a, 16)
  local w = addr & ~1
  taps[#taps + 1] = sp:install_write_tap(w, w + 1, 'wpc' .. a, function(offset, data, mask)
    local sh = (addr & 1) == 0 and 8 or 0
    if (mask >> sh) & 0xff ~= 0 then
      log:write(string.format('%d %06x %02x %06x\n', frame, addr, (data >> sh) & 0xff, pcst.value))
    end
  end)
end
emu.register_frame_done(function()
  frame = frame + 1
  for _, t in ipairs(taps) do t:reinstall() end
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  if frame >= last then log:close(); manager.machine:exit() end
end)
