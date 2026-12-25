-- Every picture of a range of frames (lane B, the renderer checked picture by
-- picture, docs/INTEGRATION.md 1.6.1), from a run without the debugger with
-- capture_chain.lua's input script and frame count:
--   KOF_INPUTS        the input script (capture_chain.lua's format), each
--                     line applied at the frame_done of its frame
--   KOF_PICTURES      FIRST-LAST: the frames whose pictures are written
--   KOF_END_FRAME     the frame after which MAME exits
--   KOF_CAPTURE_DIR   output: pictures.bin, per frame F of the range:
--                     u32 F, u16 width, u16 height, the pixels as
--                     screen:pixels() gives them
-- Frame F counts the frame_done calls as capture_video.lua does, and its
-- picture is screen:pixels() at the frame_done of F + 1 (capture_video.lua's
-- lag). MAME runs the autoboot script again at every machine reset (the
-- watchdog's included): only the first run counts.
if KOF_PICTURES_LOADED then return end
KOF_PICTURES_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local first,lastp=assert(os.getenv('KOF_PICTURES')):match('^(%d+)-(%d+)$')
first,lastp=tonumber(first),tonumber(lastp)
local last=assert(tonumber(os.getenv('KOF_END_FRAME')))
local events={}
for l in io.lines(assert(os.getenv('KOF_INPUTS'))) do
  local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
end
local screen
local pf=assert(io.open(out..'/pictures.bin','wb'))
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  if frame==1 then screen=manager.machine.screens[':screen'] end
  if frame-1>=first and frame-1<=lastp then
    local px,w,h=screen:pixels()
    pf:write(string.pack('<I4I2I2',frame-1,w,h),px)
  end
  for _,e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if frame>=last then pf:close();manager.machine:exit() end
end)
