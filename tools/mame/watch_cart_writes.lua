-- Logs every 68000 write into the cartridge window 0x200000-0x2fffff (bank
-- register 0x2ffff0 and the kof98 protection port) with frame, PC and data,
-- and the CPU's view of 0x000100-0x000103 each frame (docs/CPU.md).
-- MAME runs the autoboot script again on every machine reset (the game resets
-- the machine once during boot): keep only the first instance's callbacks
-- and count frames with the screen's own counter.
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG(manager.machine.screens[':screen']:frame_number()) end
  return
end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local last=tonumber(os.getenv('KOF_END_FRAME') or '1200')
local space=manager.machine.devices[':maincpu'].spaces.program
local dbg=assert(manager.machine.debugger)
local log=assert(io.open(out..'/header.txt','w'))
local events={}
local inf=os.getenv('KOF_INPUTS')
if inf and inf~='' then
  for l in io.lines(inf) do
    local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
  end
end
local frame=0;local prev=nil
emu.register_frame_done(function()
  frame=frame+1;dbg:command(string.format('temp9=%x',frame))
  for _,e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if frame==1 then dbg:command('wpset 200000,100000,w,1,{printf "CARTW frame=%d pc=%06X addr=%06X data=%04X\\n",temp9,curpc,wpaddr,wpdata;g}') end
  local v=space:read_u32(0x100)
  if v~=prev then log:write(string.format('frame=%d hdr100=%08X\n',frame,v));log:flush();prev=v end
  if frame>=last then manager.machine:exit() end
end)
