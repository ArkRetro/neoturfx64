-- Which 68000 instructions write (and read) the work-RAM fields of
-- docs/SYMBOLS.md: memory taps on the program space log, for every byte
-- address in KOF_WATCH (hex ranges LO-HI[,LO-HI...]), the PC of each
-- instruction that writes it (CURPC, the instruction being executed) and how
-- many times; KOF_WATCH_READS adds the reads of its ranges. Plays KOF_INPUTS
-- (tools/inputs_*.py format) from power-on and stops at KOF_END_FRAME;
-- writes KOF_CAPTURE_DIR/ram_pcs.tsv: kind addr pc count first_frame.
-- MAME runs the autoboot script again at the watchdog reset (frame ~290) and
-- the reset drops the taps: they are installed again then, the rest is kept.
if KOF_WATCH_LOADED then KOF_WATCH_INSTALL() return end
KOF_WATCH_LOADED = true
local out = assert(os.getenv('KOF_CAPTURE_DIR'))
local last = tonumber(os.getenv('KOF_END_FRAME') or '4000')
local cpu = manager.machine.devices[':maincpu']
local sp = cpu.spaces['program']
local pcreg = cpu.state['CURPC']
local events = {}
local inf = os.getenv('KOF_INPUTS')
if inf and inf ~= '' then
  for l in io.lines(inf) do
    local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f = tonumber(f); events[f] = events[f] or {}; table.insert(events[f], {port, field, tonumber(val)}) end
  end
end
local frame = 0
local seen = {}      -- key "kind addr pc" -> {count, first frame}
local function note(kind, a, pc)
  local k = string.format('%s %06x %06x', kind, a, pc)
  local e = seen[k]
  if e then e[1] = e[1] + 1 else seen[k] = {1, frame} end
end
local function ranges(s)
  local r = {}
  for lo, hi in (s or ''):gmatch('(%x+)-(%x+)') do table.insert(r, {tonumber(lo, 16), tonumber(hi, 16)}) end
  return r
end
local taps = {}
KOF_WATCH_INSTALL = function()
taps = {}
-- the tap gets the word-aligned offset and the mask of the bytes accessed
local function bytes(offset, mask, f)
  if mask & 0xff00 ~= 0 then f(offset) end
  if mask & 0x00ff ~= 0 then f(offset + 1) end
end
for _, r in ipairs(ranges(os.getenv('KOF_WATCH'))) do
  table.insert(taps, sp:install_write_tap(r[1] & ~1, r[2] | 1, 'watchw', function(offset, data, mask)
    local pc = pcreg.value
    bytes(offset, mask, function(a) if a >= r[1] and a <= r[2] then note('W', a, pc) end end)
  end))
end
for _, r in ipairs(ranges(os.getenv('KOF_WATCH_READS'))) do
  table.insert(taps, sp:install_read_tap(r[1] & ~1, r[2] | 1, 'watchr', function(offset, data, mask)
    local pc = pcreg.value
    bytes(offset, mask, function(a) if a >= r[1] and a <= r[2] then note('R', a, pc) end end)
  end))
end
end
KOF_WATCH_INSTALL()
-- KOF_DUMP_EVERY=N: also work RAM every N frames (ram_FFFFF.bin), to check an input script quickly
local every = tonumber(os.getenv('KOF_DUMP_EVERY') or '0')
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if every > 0 and frame % every == 0 then
    local t = {}
    for a = 0x100000, 0x10ffff, 2 do local w = sp:read_u16(a); t[#t + 1] = string.char(w >> 8, w & 0xff) end
    local f = assert(io.open(string.format('%s/ram_%05d.bin', out, frame), 'wb')); f:write(table.concat(t)); f:close()
  end
  if frame >= last then
    local f = assert(io.open(out .. '/ram_pcs.tsv', 'w'))
    local keys = {}
    for k in pairs(seen) do table.insert(keys, k) end
    table.sort(keys)
    for _, k in ipairs(keys) do f:write(string.format('%s %d %d\n', k, seen[k][1], seen[k][2])) end
    f:close()
    manager.machine:exit()
  end
end)
