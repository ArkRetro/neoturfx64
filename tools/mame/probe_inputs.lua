-- probe_inputs.lua (carril B, Pulstar F3): which 68000 code reads the input ports. With tools/mame/run_probe.sh
-- (KOF_INPUTS drives the pads), read taps on 0x300000/1 (P1 / DSW), 0x340000 (P2), 0x380000 (START/SELECT),
-- 0x320000 (coins); at exit KOF_PROBE_OUT/inputs_pcs.txt lists, per port, each reading PC (MAME's PC state at the
-- access), its count and its first and last frame. Frame 1 is the first frame_done (no debugger, docs/PLAN.md §4).
-- (MAME runs the autoboot script again after the watchdog reset at power-on: one instance only, so that the
-- frame count goes on from power-on, as tools/mame/cov_drive.lua)
if KOF_PROBE_INPUTS_LOADED then return end
KOF_PROBE_INPUTS_LOADED = true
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
local seen = {}
local function tap(name, a0, a1)
  return sp:install_read_tap(a0, a1, name, function(offset, data, mask)
    local pc = pcst.value
    local k = string.format('%s %06x %06x %04x', name, offset, pc, mask)
    local s = seen[k]
    if not s then s = {0, frame, frame}; seen[k] = s end
    s[1] = s[1] + 1; s[3] = frame
  end)
end
local taps
local function install()   -- (again after each reset: the watchdog's at power-on rebuilds the handlers)
  taps = {tap('p1', 0x300000, 0x300001), tap('p2', 0x340000, 0x340001), tap('st', 0x380000, 0x380001),
          tap('coin', 0x320000, 0x320001)}
end
install()
emu.add_machine_reset_notifier(install)
local snap = os.getenv('KOF_PROBE_SNAPEVERY') and tonumber(os.getenv('KOF_PROBE_SNAPEVERY'))
local watch = {}
for a in (os.getenv('KOF_PROBE_WATCH') or ''):gmatch('%x+') do watch[#watch + 1] = tonumber(a, 16) end
local wlog = io.open(out .. '/watch.txt', 'w')
local prev = {}
emu.register_frame_done(function()
  frame = frame + 1
  for _, t in ipairs(taps) do t:reinstall() end   -- (MAME drops passthroughs when handlers are installed again)
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  for _, a in ipairs(watch) do
    local v = sp:read_u8(a)
    if prev[a] ~= v then wlog:write(string.format('%d %06x %02x\n', frame, a, v)); prev[a] = v end
  end
  if snap and frame % snap == 0 then manager.machine.screens[':screen']:snapshot(string.format('%s/s%06d.png', out, frame)) end
  if frame >= last then
    local keys = {}
    for k in pairs(seen) do keys[#keys + 1] = k end
    table.sort(keys)
    local fh = assert(io.open(out .. '/inputs_pcs.txt', 'w'))
    for _, k in ipairs(keys) do local s = seen[k]; fh:write(string.format('%s count=%d first=%d last=%d\n', k, s[1], s[2], s[3])) end
    fh:close(); wlog:close()
    manager.machine:exit()
  end
end)
