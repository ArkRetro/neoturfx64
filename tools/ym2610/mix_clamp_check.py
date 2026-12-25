#!/usr/bin/env python3
"""tools/ym2610/mix_clamp_check.py: rsp_mix.S's x = clamp16(ADPCM-A + ADPCM-B + FM) and |x| in vectors (int32 as high and
low halves, vaddc / vadd, the clamp by the high half, |x| = (x ^ -1) + 1 modulo 2^16) against the C clamp, for every
sum in [-2^20, 2^20) split into the three terms at random (fixed seed). Prints the count of differences (0)."""
import random
random.seed(1)
def s16(v): v&=0xffff; return v-0x10000 if v&0x8000 else v
def addc(alo,ahi,blo,bhi):
    lo=(alo&0xffff)+(blo&0xffff); c=lo>>16
    hi=max(-32768,min(32767,s16(ahi)+s16(bhi)+c)); return lo&0xffff,hi
def split(v): return v&0xffff, s16(v>>16)
bad=0
for S in range(-(1<<20),1<<20):
    # S as FM + A + B with random split: exactness of the two adds
    b=random.randint(-32768,32767); a=random.randint(-200000,200000); f=S-a-b
    flo,fhi=split(f); alo,ahi=split(a)
    lo,hi=addc(flo,fhi,alo,ahi)
    lo,hi=addc(lo,hi,b&0xffff,-1 if b<0 else 0)
    sat=0x8000 if hi<0 else 0x7fff
    sl=-1 if s16(lo)<0 else 0
    x=s16(lo) if hi==sl else s16(sat)
    ax=((x^0xffff)+1)&0xffff if x<0 else x
    want=max(-32768,min(32767,S))
    if x!=want or ax!=abs(want): bad+=1
print('bad',bad)
