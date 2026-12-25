-- Capture for the chained bench (tools/chain_bench.py, docs/CPU.md): from
-- frame KOF_FIRST, at every IRQ1 entry (the cartridge's vector KOF_IRQ_PC,
-- kof98 0x00a3da, pulstar 0x000584, or the BIOS one 0xc00438 while the BIOS
-- vectors are mapped; KOF_RTE_PC: the cartridge handler's RTE, kof98 0x00a494,
-- pulstar 0x0005b6, from the disassembly of its vector 25) prints the registers
-- and MAME's totalcycles and saves work RAM, backup RAM, the bank window and
-- the visible vector table; logs every I/O, palette and cartridge-window
-- access; and traces every instruction with totalcycles during the first
-- KOF_TRACE windows (fix the vertical-blank phase). Stops after
-- KOF_COUNT interrupts or at KOF_END_FRAME. KOF_INPUTS: input script.
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG() end
  return
end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local first=tonumber(os.getenv('KOF_FIRST') or '600')
local count=tonumber(os.getenv('KOF_COUNT') or '600')
local last=tonumber(os.getenv('KOF_END_FRAME') or tostring(first+count+60))
-- KOF_TRACE: windows FIRST:FRAMES[,FIRST:FRAMES...]
local ton,toff={},{}
for f,c in (os.getenv('KOF_TRACE') or ''):gmatch('(%d+):(%d+)') do
  f=tonumber(f);c=tonumber(c);ton[f-1]=true;toff[f-1+c]=true
end
-- KOF_IRQ_PC / KOF_RTE_PC (hex): the cartridge's IRQ1 handler (its vector 25, 0x000064) and that handler's RTE;
-- default kof98's 0x00a3da / 0x00a494 (pulstar: 0x000584 / 0x0005b6, docs/PULSTAR_ROM.md)
-- (KOF_IRQ_ENTRY / KOF_IRQ_RTE: the same, older names from lane A)
local irqpc=os.getenv('KOF_IRQ_PC') or os.getenv('KOF_IRQ_ENTRY') or 'a3da'
local rtepc=os.getenv('KOF_RTE_PC') or os.getenv('KOF_IRQ_RTE') or 'a494'
local dbg=assert(manager.machine.debugger)
local REGS='pc=%X sr=%X d0=%X d1=%X d2=%X d3=%X d4=%X d5=%X d6=%X d7=%X a0=%X a1=%X a2=%X a3=%X a4=%X a5=%X a6=%X a7=%X usp=%X cyc=%d'
local RARGS='curpc,sr,d0,d1,d2,d3,d4,d5,d6,d7,a0,a1,a2,a3,a4,a5,a6,sp,usp,totalcycles'
local events={}
local inf=os.getenv('KOF_INPUTS')
if inf and inf~='' then
  for l in io.lines(inf) do
    local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
  end
end
local frame=0
KOF_RESET_LOG=function() dbg:command(string.format('printf "RESET after_frame=%d cyc=%%d\\n",totalcycles',frame)) end
local function setup()
    dbg:command('temp3=0');dbg:command('temp7=0')
    for _,w in ipairs({'300000,100000,r','300000,100000,w','400000,2000,r','400000,2000,w','200000,100000,w'}) do
      local kind=w:sub(-1)=='r' and 'IOR' or 'IOW'
      dbg:command('wpset '..w..',temp3<'..string.format('0x%x',count)..',{printf "'..kind..' pc=%X a=%X d=%X c=%d\\n",curpc,wpaddr,wpdata,totalcycles;g}')
    end
    for n=0,count-1 do
      local e=string.format('%s/e%04d',out,n)
      local act=string.format('{temp7=1;printf "IN n=%d %s\\n",%s;save %s_ram.bin,100000,10000;save %s_sram.bin,d00000,10000;save %s_bank.bin,200000,400;save %s_vec.bin,0,80;temp3=temp3+1;g}',n,REGS,RARGS,e,e,e,e)
      dbg:command(string.format('bpset %s,temp3==0x%x,%s',irqpc,n,act))
      dbg:command(string.format('bpset c00438,temp3==0x%x && temp7==0,%s',n,act))
    end
    -- temp7 keeps the cartridge handler's jump to 0xc00438 from counting
    -- twice; it is cleared at the handlers' RTE
    dbg:command('bpset '..rtepc..',1,{temp7=0;g}')
    dbg:command('bpset c11678,1,{temp7=0;g}')
end
-- KOF_FIRST=1: from power-on (the I/O log starts before the first instruction)
if first<=1 then
  setup()
  dbg:command(string.format('printf "INIT %s\n",%s',REGS,RARGS))
  dbg:command(string.format('save %s/init_ram.bin,100000,10000',out))
  dbg:command(string.format('save %s/init_sram.bin,d00000,10000',out))
end
emu.register_frame_done(function()
  frame=frame+1
  for _,e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  -- a window (KOF_FIRST > 1): the backup RAM as the 68000 sees it at the window's IRQ 0 (the state the breakpoints start
  -- from, at this frame_done), in the format of the power-on init_sram.bin
  if frame==first-1 then setup(); dbg:command(string.format('save %s/init_sram.bin,d00000,10000',out)) end
  if toff[frame] then dbg:command('trace off,maincpu'); if os.getenv('KOF_TRACE_Z80') then dbg:command('trace off,audiocpu') end end
  if ton[frame] then
    dbg:command(string.format('trace %s/trace_%04d.txt,maincpu,noloop,{tracelog "%%d ",totalcycles}',out,frame+1))
    if os.getenv('KOF_TRACE_Z80') then dbg:command(string.format('trace %s/ztrace_%04d.txt,audiocpu,noloop,{tracelog "%%d ",totalcycles}',out,frame+1)) end
  end
  if frame>=last then manager.machine:exit() end
end)
