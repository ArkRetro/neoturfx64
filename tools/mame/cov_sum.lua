-- Replay check (docs/COVERAGE.md): replays KOF_INPUTS (a tools/cov_run.sh inputs.txt) as trace_pcs.lua does and
-- prints "KOF SUM frame ramsum" (tools/mame/cov_drive.lua's work RAM sum) at the frame_done of every frame in
-- KOF_SUM_FRAMES (comma list); exits after the last. tools/recomp/covhost.c COV_SUMS prints the same at its interrupts.
if KOF_SUM_LOADED then return end
KOF_SUM_LOADED = true
local events = {}
for l in io.lines(assert(os.getenv('KOF_INPUTS'))) do
  local f, port, field, val = l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f = tonumber(f); events[f] = events[f] or {}; table.insert(events[f], {port, field, tonumber(val)}) end
end
local want, last = {}, 0
for s in (os.getenv('KOF_SUM_FRAMES') or ''):gmatch('%d+') do want[tonumber(s)] = true; last = math.max(last, tonumber(s)) end
local cpu = manager.machine.devices[':maincpu']
local sp = cpu.spaces['program']
-- MAME with the debugger (-debug: trace_pcs.lua, cov_tracewin.lua, capture_chain*.lua, tools/recomp/covhost.c's frames)
-- has one frame_done more at power-on than without it: without the debugger the count starts at 1, so that frame N
-- is the same machine state in every tool (docs/COVERAGE.md "Numeración de fotogramas")
local frame = manager.machine.debugger and 0 or 1
-- KOF_SUM_IRQ=FIRST,LAST (needs -debug): at the entry of every IRQ1 (the handler 0x00a3da) of those frames, a line
-- "IRQ cycles words..." of the game state (covhost's COV_IRQSIG prints the same at its interrupts), into KOF_SUM_OUT
local irq = os.getenv('KOF_SUM_IRQ')
local irqf, irql, irqout, logn = 0, -1, nil, 0
local SIG = 'printf "IRQ %d %04x %04x %04x %04x %04x %04x %02x %04x %04x %04x %04x %04x %04x\\n",totalcycles,' ..
  'w@108118,w@108318,w@108172,w@108372,w@108238,w@108438,b@10a83a,w@100d18,w@100f18,w@100d2a,w@100f2a,w@10da46,w@10da5e'
if irq then
  irqf, irql = irq:match('(%d+),(%d+)'); irqf, irql = tonumber(irqf), tonumber(irql)
  irqout = assert(io.open(assert(os.getenv('KOF_SUM_OUT')), 'w'))
  last = math.max(last, irql)
end
emu.register_frame_done(function()
  frame = frame + 1
  for _, e in ipairs(events[frame] or {}) do
    manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3])
  end
  if irq then
    if frame == irqf - 1 then cpu.debug:bpset(0xa3da, '1', SIG .. ';g') end
    local cl = manager.machine.debugger.consolelog
    for i = logn + 1, #cl do if cl[i]:match('^IRQ') then irqout:write(cl[i], '\n') end end
    logn = #cl
    if frame >= irql then irqout:close(); manager.machine:exit() end
  end
  if want[frame] then
    -- the sum of 0x100100-0x10dfff: the game's state without what differs between this instant (frame_done) and
    -- covhost's (the interrupt's entry): the stack, the BIOS's input and frame bytes, 0x10008f/0x100091
    local sum = 0
    for a = 0x100100, 0x10dffe, 2 do sum = (sum * 31 + sp:read_u16(a)) % 4294967291 end
    local full = 0      -- cov_drive.lua's END ramsum (all the work RAM, this same instant): the replay check
    for a = 0x100000, 0x10fffe, 2 do full = (full * 31 + sp:read_u16(a)) % 4294967291 end
    print(string.format('KOF SUM %d %08x ramsum=%08x', frame, sum, full)); io.stdout:flush()
    local dd = os.getenv('KOF_SUM_DUMP')   -- also the RAM itself, DIR/mame_FRAME.bin
    if dd then local f = io.open(string.format('%s/mame_%d.bin', dd, frame), 'wb'); f:write(sp:read_range(0x100000, 0x10ffff, 8)); f:close() end
  end
  if frame >= last then manager.machine:exit() end
end)
