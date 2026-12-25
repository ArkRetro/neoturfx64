-- probe_watch.lua (lane C, Neo Turf Masters item 6): replays KOF_INPUTS ("frame port field value" lines, as
-- tools/cov_run.sh records them) with tools/mame/run_probe.sh (KOF_PROBE_SCRIPT=probe_watch.lua) and, each frame,
-- reads the bytes of KOF_WATCH (hex addresses, e.g. "102ea6 10fdb6 10fdb7"): every change is a line
-- "frame address old new" in KOF_PROBE_OUT/watch.txt (frame 1 is the first frame_done). Reads only: no RAM writes.
-- KOF_SNAP_EVERY=N: a snapshot every N frames (DIR/s_FRAME.png); KOF_SNAP_ON_CHANGE=1: one at each change of a
-- watched byte (DIR/c_FRAME.png); KOF_SNAP_AT="f1 f2 ...": at those frames. KOF_RTAP="addr ...": the 68000's reads
-- of those bytes by PC, as runs of frames "pc address first_frame last_frame reads" in DIR/rtap.txt (a new run when a
-- PC reads again after a gap of more than 60 frames). KOF_DUMP=FIRST:LAST:STEP: the work RAM 0x100000-0x10FFFF
-- appended to DIR/ram.bin every STEP frames in that window (development: finding the game's variables). Exit at
-- KOF_PROBE_END.
if KOF_PROBE_WATCH_LOADED then return end
KOF_PROBE_WATCH_LOADED = true
local out = assert(os.getenv('KOF_PROBE_OUT'))
local last = tonumber(os.getenv('KOF_PROBE_END') or '3000')
local every = tonumber(os.getenv('KOF_SNAP_EVERY') or '0')
local onchange = os.getenv('KOF_SNAP_ON_CHANGE') == '1'
local at = {}
for f in (os.getenv('KOF_SNAP_AT') or ''):gmatch('%d+') do at[tonumber(f)] = true end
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
local screen = manager.machine.screens[':screen']
local watch, prev = {}, {}
for a in (os.getenv('KOF_WATCH') or ''):gmatch('%x+') do watch[#watch + 1] = tonumber(a, 16) end
local log = io.open(out .. '/watch.txt', 'w')
local frame, ii = 0, 1
local pcst = manager.machine.devices[':maincpu'].state['CURPC']
local runs, rtaps, rlog = {}, {}, nil
local function rflush(k, r) rlog:write(string.format('%06x %06x %d %d %d\n', r.pc, r.a, r.f0, r.f1, r.n)) end
for a in (os.getenv('KOF_RTAP') or ''):gmatch('%x+') do
  rlog = rlog or io.open(out .. '/rtap.txt', 'w')
  local addr = tonumber(a, 16); local w = addr & ~1
  rtaps[#rtaps + 1] = sp:install_read_tap(w, w + 1, 'rt' .. a, function(offset, data, mask)
    local sh = (addr & 1) == 0 and 8 or 0
    if (mask >> sh) & 0xff ~= 0 then
      local pc = pcst.value; local k = pc .. ':' .. addr; local r = runs[k]
      if r and frame - r.f1 > 60 then rflush(k, r); r = nil end
      if not r then r = {pc = pc, a = addr, f0 = frame, f1 = frame, n = 0}; runs[k] = r end
      r.f1 = frame; r.n = r.n + 1
    end
  end)
end
-- KOF_LATCH=1: every byte the 68000 writes to the sound latch (0x320000), as "frame pc byte" in latch.txt
local ltap, llog
if os.getenv('KOF_LATCH') == '1' then
  llog = io.open(out .. '/latch.txt', 'w')
  ltap = sp:install_write_tap(0x320000, 0x320001, 'latch', function(offset, data, mask)
    if offset == 0x320000 and (mask & 0xff00) ~= 0 then llog:write(string.format('%d %06x %02x\n', frame, pcst.value, (data >> 8) & 0xff)) end
  end)
end
-- KOF_REPLY=1: the latch's writes and the 68000's reads of the reply (0x320000), as debug.log's "IOW/IOR pc=PC
-- a=320000 d=BYTE c=CYCLE" lines (the cycle: the emulated time x 12 MHz) in reply.log (tools/turf_marks_check.py)
local rplog, rptap, rwtap
if os.getenv('KOF_REPLY') == '1' then
  rplog = io.open(out .. '/reply.log', 'w')
  local function cyc() local t = manager.machine.time; return math.floor(t.seconds * 12000000 + t.attoseconds / 1e18 * 12000000 + 0.5) end
  rwtap = sp:install_write_tap(0x320000, 0x320001, 'rpw', function(offset, data, mask)
    if offset == 0x320000 and (mask & 0xff00) ~= 0 then rplog:write(string.format('IOW pc=%06X a=320000 d=%X c=%d\n', pcst.value, (data >> 8) & 0xff, cyc())) end
  end)
  rptap = sp:install_read_tap(0x320000, 0x320001, 'rpr', function(offset, data, mask)
    if offset == 0x320000 and (mask & 0xff00) ~= 0 then rplog:write(string.format('IOR pc=%06X a=320000 d=%X c=%d\n', pcst.value, (data >> 8) & 0xff, cyc())) end
  end)
end
local dw = {}
for x in (os.getenv('KOF_DUMP') or ''):gmatch('%d+') do dw[#dw + 1] = tonumber(x) end
local dump = dw[3] and io.open(out .. '/ram.bin', 'wb')
local function snap(kind) screen:snapshot(string.format('%s/%s_%06d.png', out, kind, frame)) end
emu.register_frame_done(function()
  frame = frame + 1
  for _, t in ipairs(rtaps) do t:reinstall() end
  if ltap then ltap:reinstall() end
  if rptap then rptap:reinstall(); rwtap:reinstall() end
  local changed = false
  for _, a in ipairs(watch) do
    local v = sp:read_u8(a)
    if prev[a] ~= v then
      log:write(string.format('%d %06x %s %02x\n', frame, a, prev[a] and string.format('%02x', prev[a]) or '--', v))
      if prev[a] then changed = true end
      prev[a] = v
    end
  end
  if (changed and onchange) then snap('c') end
  if dump and frame >= dw[1] and frame <= dw[2] and (frame - dw[1]) % dw[3] == 0 then
    local t = {}
    for a = 0x100000, 0x10ffff, 2 do local w = sp:read_u16(a); t[#t + 1] = string.char(w >> 8, w & 0xff) end
    dump:write(table.concat(t))
  end
  if (every > 0 and frame % every == 0) or at[frame] then snap('s') end
  while inev[ii] and inev[ii][1] <= frame do
    local e = inev[ii]; assert(ports[e[2]].fields[e[3]], e[3]):set_value(e[4]); ii = ii + 1
  end
  if frame >= last then
    log:close(); if dump then dump:close() end; if llog then llog:close() end
    if rlog then for k, r in pairs(runs) do rflush(k, r) end; rlog:close() end
    manager.machine:exit()
  end
end)
