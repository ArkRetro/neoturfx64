#include <libdragon.h>
#include <stdio.h>
#include "colour.h"
uintptr_t Q[64][7]; int nQ; extern int colour_table_sets;
static uint16_t pal[4096],cur[4096],pens[224][320],tlut[4096],bg; static uint32_t out[2][224*320]; static int16_t remap[256]; static uint8_t used[256]; static lspc_write_t w[4096];
static uint16_t shot[224][320]; static uintptr_t PQ[64][7]; static int nPQ; static uint16_t ppens[224][320]; static uint32_t pwant[224*320];
static uint8_t L[4][32];
int main(int c,char**v){ int seed=atoi(v[1]),N=atoi(v[2]); srand(seed); for(int i=0;i<4;i++)for(int j=0;j<32;j++)L[i][j]=(uint8_t)(rand());
 if(c>3)colour_table_sets=atoi(v[3]);
 colour_init((const uint8_t(*)[32])L); long bad=0,cpu=0,rsp=0,wr=0; int nc=20+rand()%230;
 for(int i=0;i<4096;i++)pal[i]=(uint16_t)rand();
 int sh=0;
 for(int f=0;f<N;f++){
  if(rand()%200==0){nc=1+rand()%255; } if(rand()%300==0)sh^=1;
  int m=rand()%6; /* flashes, fades, loads as a boss's */
  if(m==0)for(int k=rand()%12;k>0;k--){int p=rand()%256;for(int i=0;i<16;i++)pal[p*16+i]=(uint16_t)0x7fff;}
  if(m==1)for(int k=rand()%12;k>0;k--){int p=rand()%256,q=rand()%256;memcpy(pal+p*16,pal+q*16,32);}
  if(m==2){int p=rand()%256;for(int i=0;i<16;i++)pal[p*16+i]=(uint16_t)rand();}
  if(m==3&&rand()%30==0)for(int i=0;i<4096;i++)pal[i]=(uint16_t)(rand()%2000);
  for(int i=0;i<256;i++)remap[i]=-1; remap[255]=0;used[0]=255;int k=1; int np=1+rand()%nc;
  for(int i=0;i<np;i++){int p=rand()%256;if(remap[p]<0){remap[p]=(int16_t)k;used[k++]=(uint8_t)p;}}
  int nw=0; if(rand()%4==0){int cuts=rand()%10,line=LSPC_FIRST_LINE-3;for(int q=0;q<cuts;q++){line+=1+rand()%30;int n=1+rand()%40,a=rand()%4000;for(int i=0;i<n;i++)w[nw++]=(lspc_write_t){.kind=LSPC_W_PALETTE,.addr=(uint16_t)(a+i),.data=(uint16_t)rand(),.line=(int16_t)line};}}
  wr+=nw>0;
  bool ok=colour_prepare(pal,remap,used,k,sh,w,nw,tlut,&bg);
  /* the previous picture's pass ends only now, its tables may not have been touched */
  for(int b=0;b<nPQ;b++){const uint8_t*t=(void*)PQ[b][2];const uint16_t*s=(void*)PQ[b][3];uintptr_t o=PQ[b][4]-(uintptr_t)out[0];for(uintptr_t i=0;i<PQ[b][5];i++){const uint8_t*e=t+(s[i]>>2)*3;uint32_t g=(uint32_t)e[0]<<24|e[1]<<16|e[2]<<8|0xff;if(g!=pwant[o/4+i]){printf("RSP pass f=%d band=%d of %d y=%d x=%d id=%d got %08x want %08x\n",f-1,b,nPQ,(int)((o/4+i)/320),(int)((o/4+i)%320),s[i]>>2,g,pwant[o/4+i]);bad++;break;}}}
  nPQ=0;
  memcpy(cur,pal,sizeof cur);int wi=0; static uint32_t want[224*320];
  for(int y=0;y<224;y++){for(;wi<nw&&w[wi].line<=y+LSPC_FIRST_LINE;wi++)cur[w[wi].addr]=w[wi].data;
   for(int x=0;x<320;x++){int j=rand()%k,i=1+rand()%15; if(x<2){pens[y][x]=bg;want[y*320+x]=colour_rgba(cur[4095],sh);continue;} pens[y][x]=tlut[j*16+i];want[y*320+x]=colour_rgba(cur[used[j]*16+i],sh);}}
  if(ok){rsp++;memcpy(ppens,pens,sizeof pens);nQ=0;colour_submit(ppens,out[0]);memcpy(PQ,Q,sizeof Q);nPQ=nQ;memcpy(pwant,want,sizeof want);}
  else {cpu++;static uint32_t P[4096];memcpy(cur,pal,sizeof cur);for(int j=0;j<k*16;j++)P[j]=colour_rgba(cur[used[j/16]*16+j%16],sh);wi=0;
   for(int y=0;y<224;y++){for(;wi<nw&&w[wi].line<=y+LSPC_FIRST_LINE;wi++){unsigned a=w[wi].addr;if(remap[a>>4]>=0)P[remap[a>>4]*16+(a&15)]=colour_rgba(w[wi].data,sh);}
    for(int x=0;x<320;x++)if(P[pens[y][x]>>1]!=want[y*320+x]){if(bad<9)printf("CPU pass f=%d y=%d x=%d k=%d pen=%d got %08x want %08x nw=%d\n",f,y,x,k,pens[y][x]>>1,P[pens[y][x]>>1],want[y*320+x],nw);bad++;x=320;}}}
  for(int i=0;i<nw;i++)pal[w[i].addr]=w[i].data;
 }
 printf("seed %d: %d frames, %ld RSP, %ld CPU, %ld with mid-picture writes, %ld wrong\n",seed,N,rsp,cpu,wr,bad); return bad!=0; }
