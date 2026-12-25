-- Instruction trace of the 68000 into KOF_TRACE_FILE (a FIFO read by
-- tools/trace_coverage.py), with a "FRAME n" marker after every frame.
-- KOF_END_FRAME ends the run. KOF_INPUTS optionally names a file of
-- "frame port field value" lines (pressed=1) to drive inputs (docs/CPU.md).
-- MAME runs the autoboot script again on every machine reset (the game resets
-- the machine once during boot): keep only the first instance's callbacks
-- and count frames with the screen's own counter.
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG(manager.machine.screens[':screen']:frame_number()) end
  return
end
KOF_SCRIPT_LOADED=true
local last=tonumber(os.getenv('KOF_END_FRAME') or '300')
local tracef=assert(os.getenv('KOF_TRACE_FILE'))
-- KOF_TRACE_CPU: the CPU to trace (default maincpu; audiocpu for the Z80),
-- KOF_TRACE_START: the frame the trace starts at (default 1)
local cpu=os.getenv('KOF_TRACE_CPU') or 'maincpu'
local first=tonumber(os.getenv('KOF_TRACE_START') or '1')
local dbg=assert(manager.machine.debugger)
local snap=tonumber(os.getenv('KOF_SNAP_EVERY') or '0')
local events={}
local inf=os.getenv('KOF_INPUTS')
if inf and inf~='' then
  for l in io.lines(inf) do
    local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
  end
end
local frame=0
KOF_RESET_LOG=function(n) print(string.format('KOF machine reset after frame %d (screen frame %d)',frame,n)) dbg:command(string.format('tracelog "RESET %d\\n"',frame)) end
emu.register_frame_done(function()
  frame=frame+1
  if frame==first then dbg:command('trace '..tracef..','..cpu..',noloop') end
  dbg:command(string.format('tracelog "FRAME %d\\n"',frame))
  for _,e in ipairs(events[frame] or {}) do
    local p=assert(manager.machine.ioport.ports[e[1]],e[1])
    local fl=assert(p.fields[e[2]],e[2]);fl:set_value(e[3])
  end
  if snap>0 and frame%snap==0 then manager.machine.screens[':screen']:snapshot(string.format('f%05d.png',frame)) end
  if frame>=last then dbg:command('trace off,'..cpu);manager.machine:exit() end
end)
