-- Captures, for KOF_COUNT consecutive IRQ1 (vertical blank) interrupts from
-- frame KOF_FIRST on, the 68000 state at the interrupt entry (vector 25) and
-- at its handler's RTE, before it executes (CPU view of 0x000000-0x00007f too): registers, work RAM
-- 0x100000-0x10ffff and backup RAM 0xd00000-0xd0ffff, the first 1 KB of the
-- cartridge bank window (identifies the bank), and logs every access
-- in between to I/O (0x300000-0x3fffff), palette RAM (0x400000-0x401fff) and
-- the cartridge window (0x200000-0x2fffff writes). Used by the recompiler's
-- host test bench (tools/recomp/bench.c, docs/CPU.md). KOF_INPUTS: optional
-- input script (tools/inputs_combat.py format).
if KOF_SCRIPT_LOADED then
  if KOF_RESET_LOG then KOF_RESET_LOG() end
  return
end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local first=tonumber(os.getenv('KOF_FIRST') or '1')
local count=tonumber(os.getenv('KOF_COUNT') or '10')
local dbg=assert(manager.machine.debugger)
local REGS='pc=%X sr=%X d0=%X d1=%X d2=%X d3=%X d4=%X d5=%X d6=%X d7=%X a0=%X a1=%X a2=%X a3=%X a4=%X a5=%X a6=%X a7=%X usp=%X'
local RARGS='curpc,sr,d0,d1,d2,d3,d4,d5,d6,d7,a0,a1,a2,a3,a4,a5,a6,sp,usp'
local frame=0
-- interrupted PCs of a previous identical run (MAME is deterministic): the
-- arrivals at that PC between an RTE and the next interrupt are counted, so
-- the bench can stop at the very instruction where the interrupt was taken
local events={}
local inf=os.getenv('KOF_INPUTS')
if inf and inf~='' then
  for l in io.lines(inf) do
    local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
    if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
  end
end
local waitpcs={}
for x in string.gmatch(os.getenv('KOF_WAIT_PCS') or '',"[%x]+") do waitpcs[#waitpcs+1]=x end
KOF_RESET_LOG=function() dbg:command(string.format('printf "RESET after_frame=%d\\n"',frame)) end
-- Interrupt entries: the cartridge vector (0x00a3da) and, while the BIOS
-- vector table is mapped, the BIOS one (0xc00438, which the cartridge handler
-- also jumps to: temp7 keeps one interrupt from counting twice). Exits: the
-- RTE of each handler (0x00a494 cartridge, 0xc11678 BIOS), before it executes.
local function arm_all()
  dbg:command('temp3=0');dbg:command('temp5=0');dbg:command('temp4=0');dbg:command('temp7=0')
  for n=0,count-1 do
    local e=string.format('%s/e%03d',out,n)
    local inact=string.format('{temp8=1;temp5=0;temp7=1;temp1=sp+6;printf "IN n=%d visits=%%d %s\\n",temp4,%s;save %s_in_ram.bin,100000,10000;save %s_in_sram.bin,d00000,10000;save %s_in_bank.bin,200000,400;save %s_in_vec.bin,0,80;temp3=temp3+1;g}',n,REGS,RARGS,e,e,e,e)
    dbg:command(string.format('bpset a3da,temp3==0x%x,%s',n,inact))
    dbg:command(string.format('bpset c00438,temp3==0x%x && temp7==0,%s',n,inact))
    local outact=string.format('{printf "OUT n=%d %s\\n",%s;save %s_out_ram.bin,100000,10000;save %s_out_sram.bin,d00000,10000;save %s_out_bank.bin,200000,400;save %s_out_vec.bin,0,80;temp4=0;temp5=1;temp1=0;temp7=0;g}',n,REGS,RARGS,e,e,e,e)
    dbg:command(string.format('bpset a494,temp3==0x%x && sp==temp1-6,%s',n+1,outact))
    dbg:command(string.format('bpset c11678,temp3==0x%x && sp==temp1-6,%s',n+1,outact))
    if waitpcs[n+2] then
      dbg:command(string.format('bpset %s,temp3==0x%x && temp5==1,{temp4=temp4+1;g}',waitpcs[n+2],n+1))
    end
  end
end
emu.register_frame_done(function()
  frame=frame+1
  for _,e in ipairs(events[frame] or {}) do
    manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3])
  end
  if frame==first-1 then
    dbg:command(string.format('save %s/bios.bin,c00000,20000',out))
    dbg:command('wpset 300000,100000,r,temp8==1,{printf "IOR pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command('wpset 300000,100000,w,temp8==1,{printf "IOW pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command('wpset 400000,2000,r,temp8==1,{printf "IOR pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command('wpset 400000,2000,w,temp8==1,{printf "IOW pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command('wpset 200000,100000,w,temp8==1,{printf "IOW pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    arm_all()
  end
  if frame>=first+3*count+60 then manager.machine:exit() end
end)
