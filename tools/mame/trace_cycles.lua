-- Full instruction trace (every instruction, no loop folding) with MAME's
-- totalcycles before each one, for frames KOF_FIRST..KOF_END_FRAME, into
-- KOF_TRACE_FILE. Checks the 68000 timing model (tools/m68k_cycles.py) and
-- the interrupt timing (docs/CPU.md). KOF_INPUTS: optional input script.
if KOF_SCRIPT_LOADED then return end
KOF_SCRIPT_LOADED=true
local first=tonumber(os.getenv('KOF_FIRST') or '1000')
local last=tonumber(os.getenv('KOF_END_FRAME') or '1004')
local tracef=assert(os.getenv('KOF_TRACE_FILE'))
local dbg=assert(manager.machine.debugger)
local events={}
local inf=os.getenv('KOF_INPUTS')
if inf and inf~='' then
  for l in io.lines(inf) do
    local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
  end
end
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  for _,e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if frame==first then dbg:command('trace '..tracef..',maincpu,noloop,{tracelog "%d ",totalcycles}') end
  if frame>=first then dbg:command(string.format('tracelog "FRAME %d\\n"',frame)) end
  if frame==last then dbg:command('trace off,maincpu');manager.machine:exit() end
end)
