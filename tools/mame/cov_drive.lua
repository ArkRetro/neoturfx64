-- Coverage driver (docs/COVERAGE.md): runs a scenario of tools/mame/cov_scen.lua as a coroutine that reads the
-- game's RAM and the ROM's own tables and decides the inputs, and records every input change it makes as a
-- "frame port field value" line in KOF_RECORD (the format of KOF_INPUTS in trace_pcs.lua / capture_chain.lua),
-- so that the same run is replayed bit for bit by those scripts (same frame count: frame_done callbacks from
-- power-on, kept across the watchdog reset by the reload guard; same power-on date: tools/mame/fixtime.c).
-- The scenario is a test stimulus, not game logic: the replayed traces are what counts.
--   KOF_SCENARIO  name of the scenario (cov_scen.lua)       KOF_RECORD  output input script
--   KOF_END_FRAME hard stop                                  KOF_SNAP_DIR  snapshots (scenario's snap())
--   KOF_STATE_SAVE / KOF_STATE_LOAD  name of a MAME save state at the end / to start from (development only)
if KOF_COV_LOADED then
  if KOF_COV_RESET then KOF_COV_RESET() end
  return
end
KOF_COV_LOADED = true
local dir = debug.getinfo(1, 'S').source:match('^@(.*/)') or './'
local last = tonumber(os.getenv('KOF_END_FRAME') or '200000')
local rec = assert(io.open(assert(os.getenv('KOF_RECORD')), 'w'))
local snapdir = os.getenv('KOF_SNAP_DIR')
local cpu = manager.machine.devices[':maincpu']
local sp = cpu.spaces['program']
local ports = manager.machine.ioport.ports
-- MAME with the debugger (-debug: trace_pcs.lua, cov_tracewin.lua, capture_chain*.lua, tools/recomp/covhost.c's frames)
-- has one frame_done more at power-on than without it: without the debugger the count starts at 1, so that frame N
-- is the same machine state in every tool (docs/COVERAGE.md "Numeración de fotogramas")
local frame = manager.machine.debugger and 0 or 1
local state = {}            -- current value of every field the scenario touched
local api = {}
api.frame = function() return frame end
api.r8 = function(a) return sp:read_u8(a) end
api.r16 = function(a) return sp:read_u16(a) end
api.r32 = function(a) return sp:read_u32(a) end
api.s16 = function(a) local v = sp:read_u16(a); if v >= 0x8000 then v = v - 0x10000 end return v end
api.log = function(...) print(string.format('KOF COV %6d ', frame) .. string.format(...)) io.stdout:flush() end
-- set a field now (this frame_done) and record it
api.set = function(port, field, v)
  local key = port .. '\t' .. field
  if state[key] == v then return end
  state[key] = v
  local p = assert(ports[port], port)
  assert(p.fields[field], field):set_value(v)
  rec:write(string.format('%d %s %s %d\n', frame, port, field, v))
end
api.wait = function(n) for _ = 1, (n or 1) do coroutine.yield() end end
api.snap = function(name)
  if snapdir then manager.machine.screens[':screen']:snapshot(string.format('%s/%s_%06d.png', snapdir, name, frame)) end
end
-- wait until cond() is true (checked once per frame), at most `limit` frames; returns true if it became true
api.wait_until = function(cond, limit)
  for _ = 1, (limit or 1e9) do
    if cond() then return true end
    coroutine.yield()
  end
  return cond()
end
api.done = false
api.finish = function() api.done = true; coroutine.yield() end
-- KOF_SCEN_FILE: the scenario file in tools/mame (default cov_scen.lua, kof98's; pulstar: cov_scen_pulstar.lua)
local scen = dofile(dir .. (os.getenv('KOF_SCEN_FILE') or 'cov_scen.lua'))
local name = assert(os.getenv('KOF_SCENARIO'))
local fn = assert(scen[name], 'no scenario ' .. name)
local co = coroutine.create(function() fn(api) api.finish() end)
KOF_COV_RESET = function() api.log('machine reset') end
if os.getenv('KOF_STATE_LOAD') then manager.machine:load(os.getenv('KOF_STATE_LOAD')) end
-- KOF_SNAPWIN=FIRST:LAST:STEP: a snapshot every STEP frames in that window (development)
local sw = {}
if os.getenv('KOF_SNAPWIN') then sw = {os.getenv('KOF_SNAPWIN'):match('(%d+):(%d+):(%d+)')} end
emu.register_frame_done(function()
  frame = frame + 1
  if sw[1] and frame >= tonumber(sw[1]) and frame <= tonumber(sw[2]) and frame % tonumber(sw[3]) == 0 then api.snap('win') end
  if not api.done then
    local ok, err = coroutine.resume(co)
    if not ok then print('KOF COV ERROR ' .. tostring(err)); print(debug.traceback(co)); api.done = true; frame = last end
  end
  if api.done or frame >= last then
    rec:flush()
    if os.getenv('KOF_STATE_SAVE') and not api.saved then api.saved = true; manager.machine:save(os.getenv('KOF_STATE_SAVE')); return end
    local sum = 0
    for a = 0x100000, 0x10fffe, 2 do sum = (sum * 31 + sp:read_u16(a)) % 4294967291 end
    print(string.format('KOF COV END frame=%d ramsum=%08x', frame, sum)); io.stdout:flush()
    rec:close()
    manager.machine:exit()
  end
end)
