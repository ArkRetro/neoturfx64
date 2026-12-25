-- probe_vb.lua (tools/mame/run_probe.sh, KOF_PROBE_SCRIPT): turfmast at every IRQ1 (a read tap on its vector, 0x64), for tools/turf_vb.py:
-- KOF_PROBE_OUT/vb.txt, "interrupt 102E55 102E54 reply(10ECDA) PC", and every KOF_VB_EVERY interrupts (default 40; those with 102E54
-- set too, up to KOF_VB_LONG of them) in vb.bin: u32 interrupt, the work RAM, the VRAM (0x8800 words) and the palette shown. KOF_INPUTS:
-- "frame port field value"; KOF_PROBE_END: the last frame. It writes no memory
if VB_LOADED then return end
VB_LOADED=true
local out=os.getenv('KOF_PROBE_OUT'); local every=tonumber(os.getenv('KOF_VB_EVERY') or '40'); local long=tonumber(os.getenv('KOF_VB_LONG') or '150')
local ev={}
for l in io.lines(os.getenv('KOF_INPUTS')) do local f,p,n,v=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$'); if f then f=tonumber(f); ev[f]=ev[f] or {}; table.insert(ev[f],{p,n,tonumber(v)}) end end
local cpu=manager.machine.devices[':maincpu']; local sp=cpu.spaces['program']
local vram=emu.item(manager.machine.devices[':spritegen'].items['0/m_videoram'])
local t=assert(io.open(out..'/vb.txt','w')); local b=assert(io.open(out..'/vb.bin','wb'))
local n,fr,last,nl=-1,0,-1,0
local zend=tonumber(os.getenv('KOF_PROBE_END'))
VB_TAP=sp:install_read_tap(0x64,0x65,'vb',function(a,d,m)
  local c=manager.machine.time; local cyc=c.seconds*12000000+c.attoseconds//83333333333
  if cyc-last<1000 then return end
  last=cyc; n=n+1
  local s=cpu.state['SP'].value&0xffffff
  local e=sp:read_u8(0x102e54)
  t:write(string.format('%d %02x %02x %02x %x\n',n,sp:read_u8(0x102e55),e,sp:read_u8(0x10ecda),sp:read_u32(s+2)&0xffffff))
  if n>tonumber(os.getenv('KOF_VB_FROM') or '530') and (n%every==0 or (e~=0 and nl<long)) then
    if n%every~=0 then nl=nl+1 end
    b:write(string.pack('<I4',n)); b:write(sp:read_range(0x100000,0x10ffff,8)); b:write(vram:read_block(0,0x8800*2)); b:write(sp:read_range(0x400000,0x401fff,8))
  end end)
-- KOF_VB_IO=FROM:TO (interrupts): io.txt, "IOW pc a d cycle" of the writes to the LSPC (0x3C0000-0x3C000F), for the step's clock
local i0,i1=(os.getenv('KOF_VB_IO') or ''):match('^(%d+):(%d+)$')
if i0 then i0=tonumber(i0); i1=tonumber(i1); local io_=assert(io.open(out..'/io.txt','w')); local pc=cpu.state['CURPC']
  VB_IOT=sp:install_write_tap(0x3c0000,0x3c000f,'vbio',function(a,d,m) if n>=i0 and n<i1 then local c=manager.machine.time
    io_:write(string.format('IOW pc=%X a=%X d=%X c=%d\n',pc.value,a,d,c.seconds*12000000+c.attoseconds//83333333333)) elseif n==i1 then io_:flush() end end) end
emu.register_frame_done(function() fr=fr+1
  for _,e in ipairs(ev[fr] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if fr>=zend then t:close(); b:close(); manager.machine:exit() end end)
