-- kof98 protection check (docs/CPU.md): from frame KOF_FIRST, logs the code
-- the game runs from RAM at 0x10fc00 (saved when the first write to the
-- protection port 0x20aaaa happens), every write to the cartridge window and
-- every read of 0x000100-0x000103 (the header word the protection replaces),
-- with the value the CPU reads. KOF_INPUTS: input script.
if KOF_SCRIPT_LOADED then return end
KOF_SCRIPT_LOADED=true
local out=assert(os.getenv('KOF_CAPTURE_DIR'))
local first=tonumber(os.getenv('KOF_FIRST') or '1730')
local last=tonumber(os.getenv('KOF_END_FRAME') or '1745')
local dbg=assert(manager.machine.debugger)
local events={}
for l in io.lines(assert(os.getenv('KOF_INPUTS'))) do
  local f,port,field,val=l:match('^(%d+)%s+(%S+)%s+(.-)%s+(%d+)$')
  if f then f=tonumber(f);events[f]=events[f] or {};table.insert(events[f],{port,field,tonumber(val)}) end
end
local frame=0
emu.register_frame_done(function()
  frame=frame+1
  for _,e in ipairs(events[frame] or {}) do manager.machine.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
  if frame==first then
    dbg:command('temp6=0')
    dbg:command('wpset 200000,100000,w,1,{printf "CARTW pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command(string.format('wpset 20aaaa,2,w,temp6==0,{temp6=1;printf "REGS a0=%%X a1=%%X a5=%%X sp=%%X\\n",a0,a1,a5,sp;save %s/ramcode.bin,10fc00,200;g}',out))
    dbg:command('wpset 100,4,r,1,{printf "HDRR pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
    dbg:command('wpset 10fc00,50,w,1,{printf "RAMW pc=%X a=%X d=%X\\n",curpc,wpaddr,wpdata;g}')
  end
  if frame>=last then manager.machine:exit() end
end)
