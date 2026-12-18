/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ZapMapProbe.h"
static struct {Ace6ZapMapReport r;unsigned op,fail,mapped,effective,mode;uint64_t va;} m;
static int tick(void){return ++m.op==m.fail;}
static int cpu(void *p,uint64_t *t){(void)p;if(tick())return -1;*t=UINT64_C(2)<<30;return 0;}
static int map(void *p,uint64_t pa,uint32_t bytes,uint64_t *va,uint32_t *length){
 (void)p;assert(pa==0x9b09a000&&bytes==4096&&!m.mapped&&!Ace6ZapMapCanReturn(&m.r));int f=tick();if(f&&!m.effective)return -1;m.mapped=1;*va=m.va;*length=m.mode==1?8192:4096;return f?-1:0;
}
static int at(void *p,uint64_t va,uint64_t *par){
 (void)p;if(tick())return -1;assert(va>=m.va-8192&&va<m.va+8192&&!(va&4095));
 if(!m.mapped){*par=m.mode==4?0:1;return 0;}
 *par=UINT64_C(0x440000009b098000)+(va-(m.va-8192));
 if(m.mode==2)*par^=UINT64_C(1)<<56;if(m.mode==3)*par^=4096;return 0;
}
static int unmap(void *p){(void)p;assert(m.mapped);int f=tick();if(!f||m.effective)m.mapped=0;return f?-1:0;}
static const Ace6ZapMapOps ops={0,cpu,map,at,unmap};
static void setup(void){memset(&m,0,sizeof m);m.va=0xfffffff010002000ull;}
int main(void){
 setup();assert(!Ace6ZapMapRun(&ops,&m.r)&&m.r.rw_mask==15&&m.r.fault_mask==15&&m.r.length==4096&&!m.mapped&&Ace6ZapMapCanReturn(&m.r));unsigned count=m.op;
 unsigned controls=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){setup();m.fail=n;m.effective=effect;assert(Ace6ZapMapRun(&ops,&m.r));controls++;
  if(m.r.phase==4)assert(!Ace6ZapMapCanReturn(&m.r)&&!Ace6ZapMapPrepareReturn(&m.r));
  else assert(!m.mapped&&Ace6ZapMapCanReturn(&m.r));assert(Ace6ZapMapRun(&ops,&m.r));
 }
 for(unsigned mode=1;mode<=4;++mode){setup();m.mode=mode;assert(Ace6ZapMapRun(&ops,&m.r)&&!m.mapped&&Ace6ZapMapCanReturn(&m.r));}
 setup();assert(Ace6ZapMapPrepareReturn(&m.r)&&Ace6ZapMapRun(&ops,&m.r)&&!m.op);
 printf("PASS: mapping translation-only state machine; four 4KiB PAR observations over native16 cover, WC/PA and post-unmap faults; %u operation failures, four length/attribute/PA/reuse controls; map/unmap uncertainty retains ownership; no RAM load/store operation available\n",controls);return 0;
}
