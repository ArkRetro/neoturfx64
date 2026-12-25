-- Replays KOF_INPUTS (as pul_snap.lua) and prints, every frame up to PUL_END, the objects in use (word (0) != 0, 64-byte
-- slots) of the player side 0x104554-0x105b13 and of the enemy side 0x105b14-0x107513 (pools of 0xbfac-0xc16a), with the
-- stage word 0x101320: "OBJ frame player enemy word"
if PUL_OC_LOADED then return end
PUL_OC_LOADED = true
local ev = {}
for l in io.lines(os.getenv('KOF_INPUTS')) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); ev[f] = ev[f] or {}; table.insert(ev[f], {port, field, tonumber(val)}) end
end
local last = tonumber(os.getenv('PUL_END'))
local sp = manager.machine.devices[':maincpu'].spaces['program']
local frame = 1
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(ev[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  local p, e = 0, 0
  for o = 0x104554, 0x105b13, 64 do if sp:read_u16(o) ~= 0 then p = p + 1 end end
  for o = 0x105b14, 0x107513, 64 do if sp:read_u16(o) ~= 0 then e = e + 1 end end
  print(string.format('OBJ %d %d %d %d', frame, p, e, sp:read_u16(0x101320)))
  if frame >= last then manager.machine:exit() end
end)
