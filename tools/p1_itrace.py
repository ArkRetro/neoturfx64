#!/usr/bin/env python3
"""tools/p1_itrace.py ROM OUT DISPLAY [FROM TO]: ares-cprof's I-cache line trace (OUT.itr, OUT.log) of the P1 measurement
cartridge ROM (KOF_FRAME_LOG=1) between the fractions FROM and TO of its steps (its KOF FT lines; 0.05 0.95): a first run
finds their emulated times, a second one traces. ARES_CPROF_EMU: the emulator's directory (build/ares-rsp/emu, the ares
with ARES_CPROF). For tools/p1_layout.sh. One ares at a time."""
import os,subprocess,sys,time,re
from pathlib import Path
EMU=os.path.abspath(os.environ.get('ARES_CPROF_EMU','build/ares-rsp/emu')); rom,out,disp=sys.argv[1:4]; f0,f1=(float(x) for x in (sys.argv[4:6] or ('0.05','0.95')))
out=Path(out); O,name=out.parent,out.name; O.mkdir(parents=True,exist_ok=True); base=O/f'ares{disp}'
for d in ('run','runtime','config146','data146'): (base/d).mkdir(parents=True,exist_ok=True)
os.chmod(base/'runtime',0o700)
import shutil; shutil.copyfile(rom,base/'run/pulstar.z64')
def run(extra,until,limit=600):
    env=dict(os.environ,DISPLAY=':'+disp,XDG_DATA_HOME=str(base/'data146'),XDG_CONFIG_HOME=str(base/'config146'),XDG_RUNTIME_DIR=str(base/'runtime'),
      LD_LIBRARY_PATH=EMU+'/root/usr/lib/x86_64-linux-gnu',VK_DRIVER_FILES=EMU+'/root/usr/share/vulkan/icd.d/lvp_icd.json',LIBGL_ALWAYS_SOFTWARE='1',**extra)
    log=O/(name+'.log'); xv=None
    if not Path('/tmp/.X11-unix/X'+disp).exists():
        xv=subprocess.Popen(['Xvfb',':'+disp,'-screen','0','1024x768x24','-ac','-nolisten','tcp'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL); time.sleep(1)
    with log.open('w') as lf:
        p=subprocess.Popen(['nice',EMU+'/build/rundir/bin/ares','--setting','Video/Driver=OpenGL 3.2','--setting','Audio/Driver=None','--setting','General/HomebrewMode=true','--system','Nintendo 64','--no-file-prompt',str(base/'run/pulstar.z64')],stdout=lf,stderr=subprocess.STDOUT,env=env)
        t0=time.time()
        while p.poll() is None and time.time()-t0<limit:
            time.sleep(1); t=log.read_bytes()
            if any(k in t for k in until): time.sleep(1); break
        p.kill(); p.wait()
        if xv: xv.terminate(); xv.wait()
    return log.read_text(errors='replace')
t=run(dict(ARES_CPROF='/dev/null',ARES_CPROF_EVERY='100'),(b'KOF P1 END',b'KOF ERROR'))
d=0; a=[]
for l in t.split('\n'):
    m=re.match(r'CPROF dump (\d+)',l)
    if m: d=int(m[1])
    if l.startswith('KOF FT'): a.append(d)
n=len(a); lo,hi=a[int(n*f0)]+1,a[int(n*f1)]; ms=f'{(lo+1)*100},{(hi+1)*100}'
t=run(dict(ARES_CPROF='/dev/null',ARES_CPROF_EVERY='100000',ARES_CPROF_ITRACE=str(O/(name+'.itr')),ARES_CPROF_ITRACE_MS=ms),(b'CPROF itrace done',b'KOF ERROR',b'KOF P1 END'))
print(name,'steps',n,'emulated ms',ms,re.findall('CPROF itrace done.*',t),os.path.getsize(O/(name+'.itr')))
