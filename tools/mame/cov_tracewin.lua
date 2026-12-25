-- Windowed instruction trace for the coverage runs (docs/COVERAGE.md): replays KOF_INPUTS as trace_pcs.lua does
-- and traces the 68000 (debugger trace into the FIFO KOF_TRACE_FILE, read by tools/cov_pcs.py --reopen) only in
-- the frames of KOF_TRACE_FRAMES (a file of frame numbers, tools/cov_windows.py: where tools/recomp/covhost.c saw
-- code no trace has), each with KOF_TRACE_MARGIN frames (default 1) before and after. "FRAME n" at every traced
-- frame_done, "END" after the last window; exits there (or at KOF_END_FRAME).
if KOF_TW_LOADED then
  if KOF_TW_RESET then KOF_TW_RESET() end
  return
end
KOF_TW_LOADED = true
local tracef = assert(os.getenv('KOF_TRACE_FILE'))
local margin = tonumber(os.getenv('KOF_TRACE_MARGIN') or '1')
local dbg = assert(manager.machine.debugger)
local events = {}
for l in io.lines(assert(os.getenv('KOF_INPUTS'))) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); events[f] = events[f] or {}; table.insert(events[f], {port, field, tonumber(val)}) end
end
-- on[f]: trace the code that runs after frame_done f (MAME's frame f + 1)
local on, last = {}, 0
for l in io.lines(assert(os.getenv('KOF_TRACE_FRAMES'))) do
  local f = tonumber(l:match('%d+'))
  if f then for g = f - 1 - margin, f - 1 + margin do if g >= 1 then on[g] = true; last = math.max(last, g) end end end
end
last = math.min(last + 1, tonumber(os.getenv('KOF_END_FRAME') or '1e9'))
local frame, tracing = 0, false
KOF_TW_RESET = function() if tracing then dbg:command(string.format('tracelog "RESET %d\\n"', frame)) end end
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(events[frame] or {}) do
    manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3])
  end
  if frame >= last then
    if not tracing then dbg:command('trace ' .. tracef .. ',maincpu,noloop') end
    dbg:command('tracelog "END\\n"'); dbg:command('trace off,maincpu')
    manager.machine:exit(); return
  end
  if on[frame] and not tracing then dbg:command('trace ' .. tracef .. ',maincpu,noloop'); tracing = true
  elseif not on[frame] and tracing then dbg:command('trace off,maincpu'); tracing = false end
  if tracing then dbg:command(string.format('tracelog "FRAME %d\\n"', frame)) end
end)
