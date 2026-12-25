-- Hardware probe (docs/CPU.md): after KOF_END_FRAME frames, writes each value
-- 0..7 to the cartridge bank register 0x2ffffe and reports which 1 MB slice
-- of ':cslot1:maincpu' the CPU then sees at 0x200000-0x2fffff.
-- MAME runs the autoboot script again on every machine reset (the game resets
-- the machine once during boot): keep only the first instance's callbacks
-- and count frames with the screen's own counter.
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG(manager.machine.screens[':screen']:frame_number()) end
  return
end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local last=tonumber(os.getenv('KOF_END_FRAME') or '400')
local space=manager.machine.devices[':maincpu'].spaces.program
local r=manager.machine.memory.regions[':cslot1:maincpu']
local log=assert(io.open(out..'/bank.txt','w'))
local function which()
  local res={}
  for s=0,5 do
    local ok=true
    for a=0,0xfffff,0x1fe2 do if space:read_u16(0x200000+a)~=r:read_u16(s*0x100000+a) then ok=false break end end
    if ok then res[#res+1]=string.format('%06X',s*0x100000) end
  end
  return table.concat(res,',')
end
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  if frame==1 or frame==last then log:write(string.format('frame=%d current=%s\n',frame,which())) end
  if frame==last then
    for v=0,7 do space:write_u16(0x2ffffe,v);log:write(string.format('write %d -> %s\n',v,which())) end
    log:close();manager.machine:exit()
  end
end)
