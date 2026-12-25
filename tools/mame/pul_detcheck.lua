-- Determinism check of the search's save/load (tools/mame/pul_search.lua): replays KOF_INPUTS (as cov_sum.lua) and
-- prints "DET frame ramsum" (cov_sum.lua's ramsum=, all the work RAM) at the frame_done of every frame from
-- DET_FROM to DET_TO, then exits. DET_MODE=plain: nothing else. DET_MODE=reload: from DET_FROM, every DET_SEG
-- (default 20) frames a save state as the search makes it (after the frame_done of the segment's first frame, the
-- inputs of that frame kept), the segment played, then the state loaded and the segment played again with the same
-- inputs (the search's undo; the frame number set back as pul_search.lua's `pending`): the sums printed are those
-- of the second pass, and with DET_FIRST=1 also the first ("DET1"). Equal lines with plain mean the round trip
-- does not change the game.
if PUL_DET_LOADED then return end
PUL_DET_LOADED = true
local ev = {}
for l in io.lines(os.getenv('KOF_INPUTS')) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); ev[f] = ev[f] or {}; table.insert(ev[f], {port, field, tonumber(val)}) end
end
local from, to = tonumber(os.getenv('DET_FROM')), tonumber(os.getenv('DET_TO'))
local reload = os.getenv('DET_MODE') == 'reload'
local L = tonumber(os.getenv('DET_SEG') or '20')
local first = os.getenv('DET_FIRST')
local sp = manager.machine.devices[':maincpu'].spaces['program']
local ports = manager.machine.ioport.ports
local cur = {}          -- cur[port..'\0'..field] = {port, field, value}: the inputs as set now
local function set(p, f, v) cur[p .. '\0' .. f] = {p, f, v}; ports[p].fields[f]:set_value(v) end
local function ramsum()
  local sum = 0
  for a = 0x100000, 0x10fffe, 2 do sum = (sum * 31 + sp:read_u16(a)) % 4294967291 end
  return sum
end
for _, fd in ipairs({'P1 Up', 'P1 Down', 'P1 Left', 'P1 Right', 'P1 A'}) do set(':edge:joy:JOY1', fd, 0) end
set(':edge:joy:START', '1 Player Start', 0)
local frame, pending, segstart, pass, saved = 1, nil, nil, 1, nil
emu.register_frame_done(function()
  frame = frame + 1
  if pending then frame = pending; pending = nil end
  for _, e in ipairs(ev[frame] or {}) do set(e[1], e[2], e[3]) end
  if frame >= from and frame <= to and (pass == 2 or not reload or frame == segstart) then
    print(string.format('DET %d %08x', frame, ramsum())); io.stdout:flush()
  elseif first and reload and frame >= from and frame <= to then
    print(string.format('DET1 %d %08x', frame, ramsum())); io.stdout:flush()
  end
  if frame >= to then manager.machine:exit() return end
  -- DET_MODE=savecheck: a save state requested at every frame_done from DET_FROM (the file deleted first); at the
  -- next frame_done, "SAVELATE frame" if the file is not there yet (MAME defers a save while anonymous timers are
  -- pending, running_machine::handle_saveload)
  if os.getenv('DET_MODE') == 'savecheck' and frame >= from then
    local fn = os.getenv('DET_STA') .. '/det_chk.sta'
    if frame > from then
      local h = io.open(fn, 'rb')
      if h then h:close() else print(string.format('SAVELATE %d', frame - 1)); io.stdout:flush() end
    end
    os.remove(fn)
    manager.machine:save('det_chk')
    return
  end
  if not reload or frame < from then return end
  if segstart == nil or frame == segstart + L then
    if segstart ~= nil and pass == 1 then
      -- the end of the first pass: back to the segment's start, its inputs as they were then
      for _, c in pairs(saved) do set(c[1], c[2], c[3]) end
      pass = 2; pending = segstart + 1
      manager.machine:load('det_seg')
      return
    end
    segstart = frame; pass = 1; saved = {}
    for k, c in pairs(cur) do saved[k] = {c[1], c[2], c[3]} end
    manager.machine:save('det_seg')
  end
end)
