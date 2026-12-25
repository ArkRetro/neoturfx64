-- 68K work RAM (0x100000-0x10ffff) at the frame_done of each frame in
-- KOF_DUMP_FRAMES, with the inputs of capture_video.lua: KOF_DUMP_DIR/ram_N.bin
if KOF_DUMP_LOADED then return end
KOF_DUMP_LOADED=true
local frames={}
local last=0
for f in (os.getenv('KOF_DUMP_FRAMES') or ''):gmatch('%d+') do frames[tonumber(f)]=true; last=math.max(last,tonumber(f)) end
local dir=os.getenv('KOF_DUMP_DIR')
local inputs={}
for a,b,port,field in (os.getenv('KOF_CAPTURE_INPUTS') or ''):gmatch('(%d+):(%d+):([^;]+):([^:;]+)') do
  inputs[#inputs+1]={tonumber(a),tonumber(b),manager.machine.ioport.ports[port].fields[field]}
end
local cpu=manager.machine.devices[':maincpu'].spaces.program
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  if frames[frame] then
    local t={}
    for a=0x100000,0x10fffe,2 do t[#t+1]=string.pack('>I2',cpu:read_u16(a)) end
    local f=assert(io.open(string.format('%s/ram_%06d.bin',dir,frame),'wb')); f:write(table.concat(t)); f:close()
  end
  for _,i in ipairs(inputs) do
    if frame+1>=i[1] and frame+1<=i[2] then i[3]:set_value(1) else i[3]:set_value(0) end
  end
  if frame>=last then manager.machine:exit() end
end)
