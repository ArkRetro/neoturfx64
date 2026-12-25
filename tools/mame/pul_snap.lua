-- Replays KOF_INPUTS (frame numbering as cov_sum.lua without the debugger) and saves a snapshot of the screen
-- at each frame of PUL_SNAPS (comma list) into KOF_SNAP_DIR, with the stage word, stage count, lives and score in
-- the log (both players: stage counts 0x101adc/0x101ade, lives 0x10132a/b, BIOS status 0x10fdb6/7, the one
-- playing 0x101736, scores 0x101322/6); exits after the last.
if PUL_SNAP_LOADED then return end
PUL_SNAP_LOADED = true
local ev = {}
for l in io.lines(os.getenv('KOF_INPUTS')) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); ev[f] = ev[f] or {}; table.insert(ev[f], {port, field, tonumber(val)}) end
end
local want, last = {}, 0
for s in os.getenv('PUL_SNAPS'):gmatch('%d+') do want[tonumber(s)] = true; last = math.max(last, tonumber(s)) end
local sp = manager.machine.devices[':maincpu'].spaces['program']
local frame = 1
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(ev[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if want[frame] then
    manager.machine.screens[':screen']:snapshot(string.format('%s/f%06d.png', os.getenv('KOF_SNAP_DIR'), frame))
    print(string.format('SNAP %d word %d count %d/%d lives %d/%d status %d/%d player %d score %08x/%08x', frame,
      sp:read_u16(0x101320), sp:read_u16(0x101adc), sp:read_u16(0x101ade), sp:read_u8(0x10132a), sp:read_u8(0x10132b),
      sp:read_u8(0x10fdb6), sp:read_u8(0x10fdb7), sp:read_u8(0x101736), sp:read_u32(0x101322), sp:read_u32(0x101326)))
  end
  if want[frame] and os.getenv('PUL_SNAP_TABLE') then
    local t = {}
    for a = 0x100000, 0x10002f, 4 do t[#t + 1] = string.format('%08x', sp:read_u32(a)) end
    print('TABLE ' .. frame .. ' ' .. table.concat(t, ' '))   -- BEST PILOTS in work RAM (0x612's layout)
  end
  if frame >= last then manager.machine:exit() end
end)
