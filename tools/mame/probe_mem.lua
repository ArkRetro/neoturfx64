-- probe_mem.lua (carril B, Pulstar F3): runs MAME 0.264 with no debugger from power-on and, at the frames of
-- KOF_PROBE_AT (comma separated; frame 1 = the first frame_done, docs/PLAN.md §4), writes the 68000's view of
-- KOF_PROBE_RANGES ("start:len,...", hex) to KOF_PROBE_OUT/m<frame>_<start>.bin and, with KOF_PROBE_SNAP, a
-- snapshot; exits after the last. KOF_INPUTS: "frame port field value" lines (the format of capture_chain.lua).
-- (MAME runs the autoboot script again after the watchdog reset at power-on: one instance only, so that the
-- frame count goes on from power-on, as tools/mame/cov_drive.lua)
if KOF_PROBE_MEM_LOADED then return end
KOF_PROBE_MEM_LOADED = true
local out = assert(os.getenv('KOF_PROBE_OUT'))
local at, last = {}, 0
for f in (os.getenv('KOF_PROBE_AT') or ''):gmatch('%d+') do at[tonumber(f)] = true; if tonumber(f) > last then last = tonumber(f) end end
local ranges = {}
for s, l in (os.getenv('KOF_PROBE_RANGES') or '10fd80:20'):gmatch('(%x+):(%x+)') do ranges[#ranges + 1] = {tonumber(s, 16), tonumber(l, 16)} end
local inev = {}
local inf = os.getenv('KOF_INPUTS')
if inf and inf ~= '' then
  for line in io.lines(inf) do
    local f, p, n, v = line:match('^(%d+) (%S+) (.-) (%d+)$')
    if f then inev[#inev + 1] = {tonumber(f), p, n, tonumber(v)} end
  end
end
local sp = manager.machine.devices[':maincpu'].spaces['program']
local ports = manager.machine.ioport.ports
local frame, ii = 0, 1
emu.register_frame_done(function()
  frame = frame + 1
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  if at[frame] then
    for _, r in ipairs(ranges) do
      local fh = assert(io.open(string.format('%s/m%06d_%06x.bin', out, frame, r[1]), 'wb'))
      local t = {}
      for a = r[1], r[1] + r[2] - 1 do t[#t + 1] = string.char(sp:read_u8(a)) end
      fh:write(table.concat(t)); fh:close()
    end
    if os.getenv('KOF_PROBE_SNAP') then manager.machine.screens[':screen']:snapshot(string.format('%s/s%06d.png', out, frame)) end
  end
  if frame >= last then manager.machine:exit() end
end)
