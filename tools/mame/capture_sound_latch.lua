-- Sound-command capture for kof98 (MAME 0.264, euro BIOS). Inputs only: no
-- RAM or register is written. Records:
--   debug.log     LATCH lines: every 68000 write to the sound latch 0x320000
--                 (frame, PC, value): what the Z80 driver receives;
--   frames.jsonl  emulated time of every frame boundary;
--   inputs.jsonl  every input change;
--   snap/         a PNG every KOF_SNAP_EVERY frames (to identify the phase).
-- Phases (MAME frame numbers): attract until KOF_COIN_FRAME, then coin and
-- start, then A every 40 frames (mode, team, order select) until
-- KOF_FIGHT_FRAME, then a fixed pattern of moves and buttons until the end.
-- Write taps on 0x320000 are dropped by the Neo Geo map in 0.264, so the
-- debugger watchpoint method of the Metal Slug X port is used.
-- A machine reset (the BIOS does one) re-runs the autoboot script in the same
-- Lua state: refuse to start a second instance (doubled watchpoints).
if kof_capture_started then return end
kof_capture_started=true
local output=assert(os.getenv('KOF_CAPTURE_DIR'),'Set KOF_CAPTURE_DIR')
local finish=tonumber(os.getenv('KOF_CAPTURE_END_FRAME') or '14000')
local coin=tonumber(os.getenv('KOF_COIN_FRAME') or '4200')
local fight_at=tonumber(os.getenv('KOF_FIGHT_FRAME') or '6200')
local snap_every=tonumber(os.getenv('KOF_SNAP_EVERY') or '100')
local frame=0
local screen=manager.machine.screens[':screen']
local timing=assert(io.open(output..'/frames.jsonl','w'))
local inputs=assert(io.open(output..'/inputs.jsonl','w'))
local function button(name,value)
 local found=false
 for tag,port in pairs(manager.machine.ioport.ports) do
  for key,field in pairs(port.fields) do
   if key==name or (tag:find('JOY1') and key=='%p '..name:sub(4)) then field:set_value(value);found=true end
  end
 end
 assert(found,'Missing input '..name)
 inputs:write(string.format('{"frame":%d,"name":"%s","value":%d}\n',frame,name,value))
end
local held={}
local function hold(name,value) if held[name]~=value then held[name]=value;button(name,value) end end
local function drive(f)
 if f>=coin and f<coin+10 then hold('Coin 1',1) else hold('Coin 1',0) end
 if f>=coin+60 and f<coin+70 then hold('1 Player Start',1) else hold('1 Player Start',0) end
 if f>=coin+120 and f<fight_at then hold('P1 A',(f%40)<6 and 1 or 0) return end
 if f>=fight_at then
  -- 600-frame cycle: walk right, jump, crouch, punches and kicks.
  local p=f%600
  hold('P1 Right',(p<200 or (p>=300 and p<360)) and 1 or 0)
  hold('P1 Up',(p>=200 and p<206) and 1 or 0)
  hold('P1 Down',(p>=400 and p<460) and 1 or 0)
  hold('P1 A',(p%24)<4 and 1 or 0)
  hold('P1 B',(p%36)>=12 and (p%36)<16 and 1 or 0)
  hold('P1 C',(p%60)>=30 and (p%60)<34 and 1 or 0)
  hold('P1 D',(p%84)>=50 and (p%84)<54 and 1 or 0)
 end
end
local dbg=assert(manager.machine.debugger,'Launch MAME with -debug -debugger none')
emu.register_frame_done(function()
 local current=screen:frame_number()
 if current<=frame then return end
 local previous=frame
 frame=current;dbg:command(string.format('temp9=%x',frame))
 if previous==0 then
  dbg:command('wpset 320000:maincpu,1,w,1,{printf "LATCH frame=%d pc=%X value=%02X\\n",temp9,curpc,wpdata;g}')
 end
 for f=previous+1,frame do drive(f) end
 if frame%snap_every==0 then manager.machine.video:snapshot() end
 timing:write(string.format('{"frame":%d,"time":"%s","callbacks_skipped":%d}\n',frame,tostring(manager.machine.time),frame-previous-1))
 if frame>=finish then
  timing:close();inputs:close()
  manager.machine:exit()
 end
end,'frame')
