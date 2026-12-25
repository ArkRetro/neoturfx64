-- tools/mame/probe_z80trace.lua (tools/mame/run_probe.sh with -debug): the Z80's instruction trace, each line
-- prefixed by its totalcycles, from screen frame KOF_TRACE_FROM to KOF_TRACE_TO into KOF_TRACE_FILE (a FIFO or a file).
-- The autoboot script runs again on every machine reset: keep only the first instance.
if KOF_SCRIPT_LOADED then return end
KOF_SCRIPT_LOADED=true
local from=tonumber(os.getenv('KOF_TRACE_FROM')); local to=tonumber(os.getenv('KOF_TRACE_TO'))
local f=assert(os.getenv('KOF_TRACE_FILE'))
local dbg=assert(manager.machine.debugger)
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  if frame==from then dbg:command('trace '..f..',audiocpu,noloop') end
  if frame>=from and frame<=to then dbg:command(string.format('tracelog "FRAME %d\\n"',frame)) end
  if frame>=to then dbg:command('trace off,audiocpu'); manager.machine:exit() end
end)
