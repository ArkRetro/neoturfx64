-- PCs of the 68K writes of sprite tile words (SCB1 even words) in frames
-- KOF_TRACE_FIRST..KOF_TRACE_LAST, with the inputs of capture_video.lua.
-- Output: KOF_TRACE_OUT, one line per write: frame pc vram_addr data a0..a6 d0..d7
-- (KOF_TRACE_OBJ=1: only the first write of each object draw)
-- and the longs at A4+128, +120, +124, +112, +40 (frame) and +60 (piece table)
if KOF_SCB1_LOADED then return end
KOF_SCB1_LOADED=true
local first=tonumber(os.getenv('KOF_TRACE_FIRST')); local last=tonumber(os.getenv('KOF_TRACE_LAST'))
local out=assert(io.open(os.getenv('KOF_TRACE_OUT'),'w'))
local inputs={}
for a,b,port,field in (os.getenv('KOF_CAPTURE_INPUTS') or ''):gmatch('(%d+):(%d+):([^;]+):([^:;]+)') do
  inputs[#inputs+1]={tonumber(a),tonumber(b),manager.machine.ioport.ports[port].fields[field]}
end
local frame=0
local cpudev=manager.machine.devices[':maincpu']
local cpu=cpudev.spaces.program
local st=cpudev.state
local vofs,tap
local objonly=os.getenv('KOF_TRACE_OBJ')=='1'
local lastkey
local regs={'A0','A1','A2','A3','A4','A5','A6','D0','D1','D2','D3','D4','D5','D6','D7'}
emu.register_frame_done(function()
  frame=frame+1
  if frame+1==first then
    local spr=manager.machine.devices[':spritegen']
    vofs=emu.item(spr.items['0/m_vram_offset'])
    tap=cpu:install_write_tap(0x3c0000,0x3c0003,'kof_scb1',function(a,d,m)
      if (a>>1)&7~=1 then return end
      local v=vofs:read(0)
      if v<0x7000 and objonly then
        local key=string.format('%d %08x %08x',frame,st['A4'].value,cpu:read_u32(st['A4'].value+40))
        if key==lastkey then return end
        lastkey=key
      end
      if v<0x7000 then
        local t={string.format('%d %06x %04x %04x',frame+1,st['CURPC'].value,v,d)}
        for _,r in ipairs(regs) do t[#t+1]=string.format('%08x',st[r].value) end
        local a4=st['A4'].value
        t[#t+1]=string.format('%08x %08x %08x %08x %08x %08x',cpu:read_u32(a4+128),cpu:read_u32(a4+120),cpu:read_u32(a4+124),cpu:read_u32(a4+112),cpu:read_u32(a4+40),cpu:read_u32(a4+60))
        out:write(table.concat(t,' '),'\n')
      end
    end)
  end
  for _,i in ipairs(inputs) do
    if frame+1>=i[1] and frame+1<=i[2] then i[3]:set_value(1) else i[3]:set_value(0) end
  end
  if frame>=last then out:close(); manager.machine:exit() end
end)
