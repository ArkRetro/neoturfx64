-- Dumps the 68000 program as MAME 0.264 holds it for kof98 (docs/CPU.md):
-- the ':cslot1:maincpu' region (p1 after the cartridge decryption, then p2)
-- and the CPU's view of 0x000000-0x0fffff and of the 0x200000 bank, at the
-- frames listed in KOF_DUMP_FRAMES (0 = before the first frame runs).
-- MAME runs the autoboot script again on every machine reset (the game resets
-- the machine once during boot): keep only the first instance's callbacks
-- and count frames with the screen's own counter.
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG(manager.machine.screens[':screen']:frame_number()) end
  return
end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local frames={};local last=0
for f in string.gmatch(os.getenv('KOF_DUMP_FRAMES') or '0',"%d+") do f=tonumber(f);frames[f]=true;if f>last then last=f end end
local cpu=manager.machine.devices[':maincpu']
local space=cpu.spaces.program
local function dump(tag)
  local r=assert(manager.machine.memory.regions[':cslot1:maincpu'],'cartridge program region')
  local f=assert(io.open(out..'/region_'..tag..'.bin','wb'))
  local n=r.size;local i=0
  while i<n do local t={} for k=0,4095 do t[#t+1]=string.char(r:read_u8(i+k)) end f:write(table.concat(t));i=i+4096 end
  f:close()
  for _,rg in ipairs({{0x000000,0x100000,'cpu000000'},{0x200000,0x100000,'cpu200000'}}) do
    local g=assert(io.open(out..'/'..rg[3]..'_'..tag..'.bin','wb'))
    local a=rg[1]
    while a<rg[1]+rg[2] do local t={} for k=0,4094,2 do t[#t+1]=string.pack('>I2',space:read_u16(a+k)) end g:write(table.concat(t));a=a+4096 end
    g:close()
  end
  local info=assert(io.open(out..'/info_'..tag..'.txt','w'))
  info:write(string.format('region_size=%d pc=%08X\n',n,(cpu.state['CURPC'] or cpu.state['PC'] or {value=0}).value))
  for k,v in pairs(manager.machine.memory.regions) do info:write('region '..k..' '..v.size..'\n') end
  info:close()
end
if frames[0] then dump('f0') end
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  if frames[frame] then dump('f'..frame) end
  if frame>=last then manager.machine:exit() end
end)
