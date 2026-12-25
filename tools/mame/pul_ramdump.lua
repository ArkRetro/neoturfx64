-- Replays KOF_INPUTS like pul_snap.lua and writes work RAM 0x100000-0x10ffff of every frame in PUL_DUMP=A,B to
-- KOF_SNAP_DIR/rNNNNNN.bin (68k byte order), plus the BIOS P1 current pad 0x10fd96 in the log; exits after B.
-- PUL_RD_POS=1: instead, a line per frame with the ship's y, x (0x10132c/e), the map column 0x1017e2, lives, stage word.
if PUL_RD_LOADED then return end
PUL_RD_LOADED = true
local ev = {}
for l in io.lines(os.getenv('KOF_INPUTS')) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); ev[f] = ev[f] or {}; table.insert(ev[f], {port, field, tonumber(val)}) end
end
local a, b = os.getenv('PUL_DUMP'):match('(%d+),(%d+)'); a = tonumber(a); b = tonumber(b)
local sp = manager.machine.devices[':maincpu'].spaces['program']
local frame = 1
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(ev[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if frame >= a and os.getenv('PUL_RD_POS') then
    print(string.format('POS %d y %d x %d scroll %d lives %d word %d', frame, sp:read_i16(0x10132c), sp:read_i16(0x10132e),
      sp:read_u16(0x1017e2), sp:read_u8(0x10132a), sp:read_u16(0x101320)) .. string.format(' boss %04x st %02x f3 %02x hp %d y %d', sp:read_u16(0x105c54), sp:read_u8(0x105c56), sp:read_u8(0x105c57), sp:read_i16(0x105c6e), sp:read_i16(0x105c58)))
  elseif frame >= a then
    local t = {}
    for x = 0x100000, 0x10ffff, 2 do local w = sp:read_u16(x); t[#t + 1] = string.char(w >> 8, w & 255) end
    local fh = io.open(string.format('%s/r%06d.bin', os.getenv('KOF_SNAP_DIR'), frame), 'wb')
    fh:write(table.concat(t)); fh:close()
    print(string.format('RD %d pad %02x', frame, sp:read_u8(0x10fd96)))
  end
  if frame >= b then manager.machine:exit() end
end)
