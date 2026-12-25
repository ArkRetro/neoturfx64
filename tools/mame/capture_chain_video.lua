-- capture_chain.lua and capture_video.lua in one MAME run, so that the
-- frames of capture_video come from the run whose outside world (inputs,
-- Z80 replies, calendar) hwchain replays (tools/recomp/hwchain.c,
-- HWCHAIN_VIDEO). Both read KOF_CAPTURE_DIR; leave KOF_CAPTURE_LAST unset
-- (capture_chain's KOF_END_FRAME ends the run). capture_video reads the
-- palette RAM through the 68000's address space at each frame_done; the
-- watchpoints are disabled around its callback so that those reads stay
-- out of the I/O log. frames.txt gets, for every frame_done, its number
-- (capture_video's count) and the machine time in 12 MHz CPU cycles, so
-- that hwchain can tell which frame_done calls fall on line 240.
-- MAME runs the autoboot script again at every machine reset (the watchdog
-- reset too: mame_machine_manager::reset re-arms the autoboot timer); a
-- second capture_video would count frames from the reset and rewrite the
-- files, so only the first run loads anything.
if KOF_CHAIN_VIDEO_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG() end
  return
end
KOF_CHAIN_VIDEO_LOADED=true
local dir=debug.getinfo(1,'S').source:match('^@(.*/)') or './'
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local dbg=manager.machine.debugger
if dbg then dofile(dir..'capture_chain.lua') end
local reg=emu.register_frame_done
local tf=assert(io.open(out..'/frames.txt','w'))
local n=0
reg(function()
  n=n+1
  local t=manager.machine.time
  tf:write(string.format('%d %d %d\n',n,t.seconds,t.attoseconds))
  tf:flush()
end)
if dbg then
  emu.register_frame_done=function(cb)
    return reg(function(...) dbg:command('wpdisable') cb(...) dbg:command('wpenable') end)
  end
end
dofile(dir..'capture_video.lua')
emu.register_frame_done=reg
