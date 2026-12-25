-- Render kof98 sound commands in isolation (MAME 0.264, euro BIOS). Adapted
-- from the Metal Slug X port. The machine boots with no input; at
-- KOF_SUSPEND_FRAME (after the game has switched the Z80 to 242-m1 and sent
-- its own 03,07 start-up pair) the 68000 is suspended with the debugger, so
-- it can no longer write the latch; this script kicks the watchdog 0x300001
-- and writes each planned byte sequence to the sound latch 0x320000 itself,
-- one byte per video frame as the game does. Every entry is preceded by the
-- driver reset 03 and, 6 frames later, 07 (enable music and effects: the
-- reset leaves both disabled, FD11=FD12=FF), as the game does at boot
-- (frames 533 and 539 of the attract capture), then a silent gap.
-- Plan file (KOF_RENDER_PLAN): one line per entry "label hexbytes frames",
-- hexbytes comma-separated. Log: render.jsonl (frame, emulated time, kind).
if kof_render_started then return end
kof_render_started=true
local output=assert(os.getenv('KOF_CAPTURE_DIR'))
local suspend_at=tonumber(os.getenv('KOF_SUSPEND_FRAME') or '700')
local gap=tonumber(os.getenv('KOF_GAP_FRAMES') or '40')
local plan={}
for line in io.lines(assert(os.getenv('KOF_RENDER_PLAN'))) do
 local label,bytes,frames=line:match('^(%S+)%s+(%S+)%s+(%d+)')
 if label then
  local list={}
  for b in bytes:gmatch('%x+') do list[#list+1]=tonumber(b,16) end
  plan[#plan+1]={label=label,bytes=list,frames=tonumber(frames)}
 end
end
assert(#plan>0,'Empty plan')
local cpu=manager.machine.devices[':maincpu']
local space=cpu.spaces['program']
local dbg=assert(manager.machine.debugger,'Launch MAME with -debug -debugger none')
local log=assert(io.open(output..'/render.jsonl','w'))
local screen=manager.machine.screens[':screen']
local queue={};local cursor=1;local t=0
-- KOF_RENDER_PREFIX: the bytes before every entry, 6 frames apart (default "03,07", the reset and start above;
-- turfmast's 200-m1 has no start byte, its 07 is a tempo mode: "03" alone, docs/TURF_SONIDO.md)
local prefix={}
for b in (os.getenv('KOF_RENDER_PREFIX') or '03,07'):gmatch('%x+') do prefix[#prefix+1]=tonumber(b,16) end
local function push(at,kind,value,label) queue[#queue+1]={at=at,kind=kind,value=value,label=label} end
for _,entry in ipairs(plan) do
 for i,b in ipairs(prefix) do push(t+6*(i-1),'write',b,entry.label) end
 t=t+6*(#prefix-1)+gap
 push(t,'start',0,entry.label)
 for i,b in ipairs(entry.bytes) do push(t+i-1,'write',b,entry.label) end
 t=t+entry.frames
 push(t,'end',0,entry.label)
end
-- KOF_TICK_LOG=1 (music): at every timer-A IRQ (the IRQ writes FD9B=1 at
-- 19B4 before the sequencer runs at 19BC) the 11 music channel blocks
-- FA24..FBD0 (0x27 bytes each, set up at 117C) are read. An IRQ whose blocks
-- differ from the previous IRQ's is a sequencer step (2605: FD8B += FD89, a
-- step per 0xD0). Each step's blocks are compared with every earlier step of
-- the same entry: the first repeat gives the loop (steps, emulated times and
-- the tempo accumulator FD8B at both, whose phase may differ by less than one
-- IRQ); all eleven active bytes (iy+0) at 0 mark the end of the song.
local ticklog=nil;local current=nil;local seen={};local tick=0;local done_label={};local prev=nil
if os.getenv('KOF_STATE_DUMP') then kof_state_dump=assert(io.open(os.getenv('KOF_STATE_DUMP'),'wb')) end
if os.getenv('KOF_TICK_LOG')=='1' then
 ticklog=assert(io.open(output..'/ticks.jsonl','w'))
 local z=manager.machine.devices[':audiocpu'].spaces['program']
 kof_tick_tap=z:install_write_tap(0xFD9B,0xFD9B,'ticks',function(offset,data,mask)
  if data~=1 or not current or done_label[current] then return end
  local parts={};local active=0
  for a=0xFA24,0xFBD0 do parts[#parts+1]=string.char(z:read_u8(a)) end
  for c=0,10 do if z:read_u8(0xFA24+c*0x27)~=0 then active=active+1 end end
  local key=table.concat(parts)
  local now=tostring(manager.machine.time)
  local acc=z:read_u8(0xFD8B)|(z:read_u8(0xFD8C)<<8)
  if kof_state_dump then kof_state_dump:write(string.format('%-24s',now),key) end
  if key==prev then return end
  prev=key;tick=tick+1
  if active==0 then
   ticklog:write(string.format('{"label":"%s","kind":"end","tick":%d,"time":"%s"}\n',current,tick,now));done_label[current]=true
  elseif seen[key] then
   ticklog:write(string.format('{"label":"%s","kind":"loop","tick":%d,"time":"%s","acc":%d,"first_tick":%d,"first_time":"%s","first_acc":%d}\n',current,tick,now,acc,seen[key][1],seen[key][2],seen[key][3]));done_label[current]=true
  else seen[key]={tick,now,acc} end
 end)
end
-- KOF_LOOP_LOG=1 (music): loops.tsv, the sequencer's own steps and jumps.
--  * IRQ: the IRQ writes FD9B=1 at 19B4 (timer A, one per IRQ).
--  * Step: 2605 adds the tempo FD89 to FD8B and takes 0xD0 off when it
--    reaches it; the write at 261C is a step when the stored value is not
--    the old one plus FD89 ("T label step irq time acc tempo active id";
--    id numbers the distinct contents of the 11 channel blocks FA24..FBD0
--    before the step, without the tempo accumulator).
--  * Jump: command CB (table 1C8A entry 0B, handler 216B: ld a,(hl);
--    inc hl; ld h,(hl); ld l,a) reads its 16-bit target from the track;
--    the opcode fetch of 216B (taps see fetches) is logged with HL, the
--    operand's address, and the channel FD17 (set at 1BB5)
--    ("J label step chan operand target time").
--  * Tempo writes to FD89 ("P label step tempo time pc").
if os.getenv('KOF_LOOP_LOG')=='1' then
 local zc=manager.machine.devices[':audiocpu']
 local z=zc.spaces['program']
 local looplog=assert(io.open(output..'/loops.tsv','w'))
 kof_loop_log=looplog
 local irq=0;local step=0;local lab=nil;local acc=nil
 kof_loop_ids={};kof_loop_nid=0
 local function sync() if lab~=current then lab=current;irq=0;step=0;acc=nil;kof_loop_ids={};kof_loop_nid=0 end end
 kof_loop_irq=z:install_write_tap(0xFD9B,0xFD9B,'loopirq',function(offset,data,mask)
  if data==1 and current then sync();irq=irq+1 end
 end)
 kof_loop_acc=z:install_write_tap(0xFD8B,0xFD8B,'loopacc',function(offset,data,mask)
  if not current then return end
  sync()
  local pc=zc.state['PC'].value
  local v=data&0xff
  if pc>=0x261C and pc<=0x261F then
   local t=z:read_u8(0xFD89)
   if acc~=nil and v~=acc+t then
    step=step+1
    local active=0
    for c=0,10 do if z:read_u8(0xFA24+c*0x27)~=0 then active=active+1 end end
    -- id of the 11 channel blocks FA24..FBD0 as left by the previous step
    -- (this write precedes the channels' processing of this step)
    local parts={}
    for a=0xFA24,0xFBD0 do parts[#parts+1]=string.char(z:read_u8(a)) end
    local key=table.concat(parts)
    if not kof_loop_ids[key] then kof_loop_nid=kof_loop_nid+1;kof_loop_ids[key]=kof_loop_nid end
    looplog:write(string.format('T\t%s\t%d\t%d\t%s\t%d\t%d\t%d\t%d\n',current,step,irq,tostring(manager.machine.time),v,t,active,kof_loop_ids[key]))
   end
   acc=v
  else
   looplog:write(string.format('A\t%s\t%d\t%d\t%s\t%d\n',current,step,v,tostring(manager.machine.time),pc))
   acc=v
  end
 end)
 kof_loop_tempo=z:install_write_tap(0xFD89,0xFD8A,'looptempo',function(offset,data,mask)
  if not current or offset~=0xFD89 then return end
  sync()
  looplog:write(string.format('P\t%s\t%d\t%d\t%s\t%d\n',current,step,data&0xff,tostring(manager.machine.time),zc.state['PC'].value))
 end)
 -- the opcode fetch of 216B goes through the tap; HL then points at the operand
 kof_loop_jump=z:install_read_tap(0x216B,0x216B,'loopjump',function(offset,data,mask)
  if not current or kof_loop_busy then return data end
  if zc.state['PC'].value~=0x216B then return data end
  sync()
  kof_loop_busy=true
  local hl=zc.state['HL'].value
  local target=z:read_u8(hl)|(z:read_u8((hl+1)&0xffff)<<8)
  kof_loop_busy=false
  looplog:write(string.format('J\t%s\t%d\t%d\t%d\t%d\t%s\n',current,step,z:read_u8(0xFD17),hl,target,tostring(manager.machine.time)))
  return data
 end)
end
-- KOF_YM_LOG=1: every Z80 write to the YM2610 ports 04-07 (neogeo.cpp
-- audio_io_map, mirror 0xff00) from boot on, with the Z80's local emulated
-- time (seconds, attoseconds) and PC: ym.log, one "sec atto port data pc"
-- line per write, in order. MAME's ymfm device updates its stream to that
-- time before applying the write.
if os.getenv('KOF_YM_LOG')=='1' then
 local zc=manager.machine.devices[':audiocpu']
 kof_ym_log=assert(io.open(output..'/ym.log','w'))
 kof_ym_tap=zc.spaces['io']:install_write_tap(0x0000,0xffff,'ymlog',function(offset,data,mask)
  local port=offset&0xff
  if port<4 or port>7 then return end
  local t=manager.machine.time
  kof_ym_log:write(string.format('%d %d %d %d %d\n',t.seconds,t.attoseconds,port,data&0xff,zc.state['PC'].value))
 end)
end
local frame=0;local base=nil
emu.register_frame_done(function()
 local now_frame=screen:frame_number()
 if now_frame<=frame then return end
 frame=now_frame
 if frame>=suspend_at and not base then
  dbg:command('suspend 0');base=frame+1
  -- KOF_Z80_COVER=path: debugger trace of the Z80 from here on (MAME's loop
  -- detection on); its PCs give the recompiler the indirect jump targets.
  if os.getenv('KOF_Z80_COVER') then dbg:command('trace '..os.getenv('KOF_Z80_COVER')..',:audiocpu') end
 end
 if base then
  space:write_u8(0x300001,0)
  while cursor<=#queue and frame-base>=queue[cursor].at do
   local q=queue[cursor]
   if q.kind=='write' then space:write_u8(0x320000,q.value) end
   if q.kind=='start' then current=q.label;seen={};tick=0;prev=nil end
   if q.kind=='end' then current=nil end
   log:write(string.format('{"frame":%d,"time":"%s","kind":"%s","value":%d,"label":"%s"}\n',frame,tostring(manager.machine.time),q.kind,q.value,q.label))
   cursor=cursor+1
  end
  if cursor>#queue then if os.getenv('KOF_Z80_COVER') then dbg:command('trace off,:audiocpu') end;log:close();if ticklog then ticklog:close() end;if kof_state_dump then kof_state_dump:close() end;if kof_ym_log then kof_ym_log:close() end;if kof_loop_log then kof_loop_log:close() end;manager.machine:exit() end
 end
end,'frame')
