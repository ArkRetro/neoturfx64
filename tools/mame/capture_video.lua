-- MAME 0.264 video-state capture for kof98 (docs/VIDEO.md).
--
-- MAME draws a Neo Geo line at the start of the next one with the video RAM
-- and palette of that moment (neogeo_spr.cpp sprite_line_timer_callback), and
-- kof98 writes both while lines are being drawn. So for each listed frame F
-- the file holds the state at the frame_done of F-1 (start of line 240, the
-- end of the previous picture), every video write until the frame_done of F
-- with the scanline and pixel it happened at, the state at the frame_done of
-- F and the 320x224 screen bitmap MAME produced for F (read at the frame_done
-- of F+1, see `lag`).
-- A state: the LSPC video RAM (SCB1..SCB4, fix, sprite lists: 0x8800 words),
-- the palette RAM the 68K sees (0x1000 words, the current bank), every pen of
-- the palette device (0x4000 colours: two banks, normal and shadow), the LSPC
-- registers (fix source, auto-animation counter, speed, frame counter,
-- disabled). A write: s16 line (vpos, 240..263 as -24..-1), u16 hpos, u8 kind
-- (1 VRAM word: address, data; 2 palette word: index, data, mask; 3 LSPC
-- mode 3C0006: data; 4 system latch: bit, value), u16 address, u16 data,
-- u16 mask.
--
-- Environment:
--   KOF_CAPTURE_DIR     output directory
--   KOF_CAPTURE_FRAMES  comma list of frame numbers (1 = first frame_done)
--   KOF_CAPTURE_INPUTS  ';' list of first:last:port:field (held on those frames)
--   KOF_CAPTURE_SURVEY  N: also write the bare screen every N frames
--   KOF_CAPTURE_LAST    frame after which MAME exits
--   KOF_CAPTURE_LUT     1: at frame 2 write the 64 (level, dark) values to
--                       palette RAM, read the pens back, write lut.bin, exit
-- MAME runs the autoboot script again on every machine reset (the watchdog
-- one at frame 291 included): a second copy would count frames from there and
-- overwrite the files of the first.
if KOF_VIDEO_LOADED then return end
KOF_VIDEO_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local frames={}
for f in (os.getenv('KOF_CAPTURE_FRAMES') or ''):gmatch('%d+') do frames[tonumber(f)]=true end
local survey=tonumber(os.getenv('KOF_CAPTURE_SURVEY') or '0')
local last=tonumber(os.getenv('KOF_CAPTURE_LAST') or '0')
local lut=os.getenv('KOF_CAPTURE_LUT')=='1'
-- The picture of a field is screen:pixels() at the NEXT frame_done: at a
-- frame_done, pixels() still returns the field before (measured: with the
-- picture taken one frame_done later, the 9 attract frames that have writes
-- during the picture replay exactly in tools/test_lspc.c; taken at the same
-- frame_done they do not). KOF_CAPTURE_LAG=0 restores the same-frame read.
local lag=os.getenv('KOF_CAPTURE_LAG')~='0'
local pending
local inputs={}
-- (port tags have colons of their own: the field is what follows the last one)
for a,b,port,field in (os.getenv('KOF_CAPTURE_INPUTS') or ''):gmatch('(%d+):(%d+):([^;]+):([^:;]+)') do
  inputs[#inputs+1]={tonumber(a),tonumber(b),manager.machine.ioport.ports[port].fields[field]}
  assert(inputs[#inputs][3],'no input '..port..' '..field)
end
local screen,spr,vram,fixsrc,aac,aas,aaf,aad,pal,cpu
local function init()
screen=manager.machine.screens[':screen']
spr=manager.machine.devices[':spritegen']
local function item(name) local i=spr.items['0/'..name];assert(i,name);return emu.item(i) end
vram=item('m_videoram')
fixsrc=item('m_fixed_layer_source')
aac=item('m_auto_animation_counter')
aas=item('m_auto_animation_speed')
aaf=item('m_auto_animation_frame_counter')
aad=item('m_auto_animation_disabled')
pal=manager.machine.palettes[':palette']
cpu=manager.machine.devices[':maincpu'].spaces.program
end
local frame=0
local function state(f)
  local t={}
  for i=0,0x87ff do t[#t+1]=string.pack('>I2',vram:read(i)) end
  f:write(table.concat(t));t={}
  for i=0,0xfff do t[#t+1]=string.pack('>I2',cpu:read_u16(0x400000+2*i)) end
  f:write(table.concat(t));t={}
  for i=0,0x3fff do t[#t+1]=string.pack('>I4',pal:pen_color(i)) end
  f:write(table.concat(t))
  f:write(string.pack('>BBBBB',fixsrc:read(0),aac:read(0),aas:read(0),aaf:read(0),aad:read(0)))
end
local logging,log,base=false,{},nil
local vofs
local errors=0
local function wlog(kind,addr,data,mask)
  if not logging then return end
  local ok,e=pcall(function()
    -- the beam position from the time to the next line 0 (as the Metal Slug X raster probe)
    local p=(screen.frame_period-screen:time_until_pos(0))/screen.scan_period+1e-7
    local v=math.floor(p)%264
    local h=math.floor((p-math.floor(p))*384)
    if v>=240 then v=v-264 end
    return string.pack('>i2I2BI2I2I2',v,h,kind,addr,data,mask)
  end)
  if ok then log[#log+1]=e else errors=errors+1;if errors<4 then print('kof capture error',e) end end
end
local taps={}
local function install_taps()
  vofs=emu.item(spr.items['0/m_vram_offset'])
  taps[#taps+1]=cpu:install_write_tap(0x3c0000,0x3dffff,'kof_vram',function(a,d,m)
    if m==0x00ff then return end
    if m==0xff00 then d=(d&0xff00)|(d>>8) end
    local r=(a>>1)&7
    if r==1 then wlog(1,vofs:read(0),d,m) elseif r==3 then wlog(3,0,d,m) end
  end)
  taps[#taps+1]=cpu:install_write_tap(0x400000,0x7fffff,'kof_pal',function(a,d,m) wlog(2,(a&0x1fff)>>1,d,m) end)
  taps[#taps+1]=cpu:install_write_tap(0x3a0000,0x3bffff,'kof_latch',function(a,d,m)
    if m&0x00ff==0 then return end
    local o=(a>>1)&0xf
    wlog(4,o&7,(o>>3)&1,m)
  end)
end
emu.register_frame_done(function()
  frame=frame+1
  if frame==1 then init() end
  if lut and frame==2 then
    -- MAME's paletteram_w: dark = d15, r = d14 | d11..d8<<1, g = d13 | d7..d4<<1, b = d12 | d3..d0<<1
    local f=assert(io.open(out..'/lut.bin','wb'))
    for dark=0,1 do for v=0,31 do
      local w=dark<<15|(v&1)<<14|(v&1)<<13|(v&1)<<12|(v>>1)<<8|(v>>1)<<4|(v>>1)
      cpu:write_u16(0x400000,w)
      local a,b=pal:pen_color(0),pal:pen_color(0x1000)
      f:write(string.pack('>I2I4I4I4I4',w,pal:pen_color(0),pal:pen_color(0x1000),pal:pen_color(0x2000),pal:pen_color(0x3000)))
    end end
    f:close();manager.machine:exit();return
  end
  if pending then
    local px,w,h=screen:pixels()
    pending:write(string.pack('>I2I2',w,h),px);pending:close();pending=nil
  end
  if frames[frame] and logging then
    local f=assert(io.open(string.format('%s/frame_%06d.bin',out,frame),'wb'))
    f:write('KOFV',string.pack('>I4',2),base)
    state(f)
    f:write(string.pack('>I4',#log),table.concat(log))
    if lag then pending=f else
      local px,w,h=screen:pixels()
      f:write(string.pack('>I2I2',w,h),px)
      f:close()
    end
  end
  assert(errors==0,'write log errors')
  logging=false
  if #taps>0 and not frames[frame+1] then for _,t in ipairs(taps) do t:remove() end taps={} end
  if frames[frame+1] then
    if #taps==0 then install_taps() end
    local tmp=io.tmpfile();state(tmp);tmp:seek('set',0);base=tmp:read('a');tmp:close()
    log={};logging=true
  end
  if survey>0 and frame%survey==0 then
    local px,w,h=screen:pixels()
    local f=assert(io.open(string.format('%s/survey_%06d.raw',out,frame),'wb'));f:write(px);f:close()
  end
  for _,i in ipairs(inputs) do
    if frame+1>=i[1] and frame+1<=i[2] then i[3]:set_value(1) else i[3]:set_value(0) end
  end
  if last>0 and frame>=last then manager.machine:exit() end
end)
