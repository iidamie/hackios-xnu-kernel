/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "GxPowerLease.h"
static struct {
 Ace6GxLease s;uint32_t info,gfx,gdscr,cfg,op,fail,effective,stuck,writes;
 uint32_t set,clear,ack_clear,collapse,votes;uint64_t us;
 uint32_t read_count,all_ones,write_count,drop_write;
} m;
static int tick(void){return ++m.op==m.fail;}
static int ready(void *p){(void)p;return !tick()&&m.stuck!=1;}
static int quiet(void *p){(void)p;assert(m.s.step==20&&m.clear==1);return !tick()&&m.stuck!=2;}
static int vote(void *p){(void)p;assert(m.s.quiet&&m.s.step==21);
 int f=tick();if(!f||m.effective)m.votes++;return f||m.stuck==3?-1:1;}
static int read32(void *p,uint32_t at,uint32_t *out)
{
 (void)p;assert(Ace6GxReadAllowed(at));if(tick())return -1;m.read_count++;
 assert(!Ace6GxCanReturn(&m.s)&&!Ace6GxPrepareReturn(&m.s));
 if(at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO))*out=m.info;
 else if(at==A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS))*out=m.gfx;
 else if(at==A830_GX_GDSCR_PHYS)*out=m.gdscr;
 else {assert(at==A830_GX_CFG_GDSCR_PHYS);*out=m.cfg;}
 if(m.stuck==10||m.read_count==m.all_ones)*out=UINT32_MAX;
 return 0;
}
static int write32(void *p,uint32_t at,uint32_t v)
{
 (void)p;assert(Ace6GxWriteAllowed(&m.s,at,v));assert(!Ace6GxCanReturn(&m.s)&&!Ace6GxPrepareReturn(&m.s));
 int f=tick();if(f&&!m.effective)return -1;m.writes++;
 if(++m.write_count==m.drop_write)return 0;
 if(at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR)){
  assert(v==A830_OOB_GPU_ACK);m.ack_clear++;if(m.stuck!=4)m.info&=~v;
 }else if(at==A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET)){
  if(v==A830_OOB_GPU_SET){m.set++;if(m.stuck!=5)m.info|=A830_OOB_GPU_ACK;if(m.stuck!=6)m.gfx=0;}
  else{assert(v==A830_OOB_GPU_CLEAR);m.clear++;}
 }else{
  assert(at==A830_GX_GDSCR_PHYS&&m.votes==1&&m.clear==1&&m.s.quiet);
  assert(v==(m.gdscr|1u));m.collapse++;m.gdscr=v;
  if(m.stuck!=7)m.cfg|=SM8750_GDSC_CFG_POWER_DOWN_COMPLETE;
  if(m.stuck!=8)m.gdscr&=~SM8750_GDSC_PWR_ON;
  if(m.stuck!=9)m.gfx=3;
 }return f?-1:0;
}
static uint64_t now(void *p){(void)p;return m.us;}
static int delay_us(void *p,uint32_t us){(void)p;m.us+=us;return tick()?-1:0;}
static const Ace6GxOps ops={0,ready,quiet,vote,read32,write32,now,delay_us};
static void setup(unsigned residue,unsigned stuck)
{memset(&m,0,sizeof m);m.info=0x20|(residue?A830_OOB_GPU_ACK:0);m.gfx=3;m.gdscr=0x82200000;m.stuck=stuck;}
static int run(void){if(Ace6GxStart(&ops,&m.s))return -1;return Ace6GxStop(&ops,&m.s);}
int main(void)
{
 unsigned faults=0,retained=0,all_ones=0,dropped=0;
 for(unsigned residue=0;residue<2;++residue){
  setup(residue,0);assert(Ace6GxCanReturn(&m.s));assert(!run());unsigned n=m.op,nread=m.read_count,nwrite=m.write_count;
  assert(m.s.stopped&&m.s.phase==3&&m.s.rails_retained&&m.set==1&&m.clear==1&&m.votes==1&&m.collapse==1);
  assert(m.info==0x20&&m.ack_clear==1+residue&&m.gdscr==0x2200001&&m.gfx==3&&(m.cfg&0x8000));
  assert(!Ace6GxCanReturn(&m.s)&&!Ace6GxPrepareReturn(&m.s));
  assert(!Ace6GxFinish(&m.s)&&Ace6GxCanReturn(&m.s)&&Ace6GxPrepareReturn(&m.s));
  assert(Ace6GxStart(&ops,&m.s)&&Ace6GxStop(&ops,&m.s)&&Ace6GxFinish(&m.s));
  for(unsigned effect=0;effect<2;++effect)for(unsigned f=1;f<=n;++f){
   setup(residue,0);m.fail=f;m.effective=effect;assert(run());faults++;
   assert(m.s.phase==4&&m.s.code&&m.s.quarantines==1&&!m.s.armed);retained++;
   unsigned count=m.op;assert(!Ace6GxCanReturn(&m.s)&&!Ace6GxPrepareReturn(&m.s));
   assert(Ace6GxStart(&ops,&m.s)&&Ace6GxStop(&ops,&m.s)&&Ace6GxFinish(&m.s)&&m.op==count);
   if(m.collapse)assert(m.votes&&m.s.quiet);if(m.s.rails_retained)assert(m.votes);
  }
  for(unsigned f=1;f<=nread;++f){setup(residue,0);m.all_ones=f;assert(run()&&m.s.phase==4&&!Ace6GxCanReturn(&m.s));all_ones++;}
  /* OOB clear is a posted command with no independent completion readback.
   * Do not claim silent loss of that command is detectable here; final
   * reset/GX-off proof belongs to the subsequent integrated stop. */
  for(unsigned f=1;f<=nwrite;++f){if(f==nwrite-1)continue;setup(residue,0);m.drop_write=f;assert(run()&&m.s.phase==4&&!Ace6GxCanReturn(&m.s));dropped++;}
 }
 for(unsigned n=1;n<=10;++n){setup(1,n);assert(run()&&m.s.phase==4&&!Ace6GxCanReturn(&m.s));if(n==4)assert(!m.set);if(n>=7&&n<=9)assert(m.votes==1&&m.collapse==1);}
 setup(0,0);m.s.phase=2;assert(Ace6GxStart(&ops,&m.s)&&!m.op);
 assert(Ace6GxStart(0,&m.s)&&Ace6GxStart(&ops,0)&&Ace6GxStop(0,&m.s)&&Ace6GxFinish(0));
 for(unsigned field=0;field<8;++field){Ace6GxOps bad=ops;switch(field){case 0:bad.ready=0;break;case 1:bad.quiet=0;break;case 2:bad.retain_rails=0;break;case 3:bad.read=0;break;case 4:bad.write=0;break;case 5:bad.now=0;break;case 6:bad.delay=0;break;default:bad.cookie=0;break;}setup(0,0);if(field<7)assert(Ace6GxStart(&bad,&m.s)&&!m.op);else assert(!Ace6GxStart(&bad,&m.s));}
 setup(0,0);m.s.phase=1;m.s.armed=1;m.s.offset=A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET);m.s.value=A830_OOB_GPU_SET;m.s.step=11;
 assert(!Ace6GxWriteAllowed(&m.s,m.s.offset,m.s.value));m.s.ready=1;assert(Ace6GxWriteAllowed(&m.s,m.s.offset,m.s.value));
 assert(!Ace6GxWriteAllowed(&m.s,m.s.offset,A830_OOB_PERFCNTR_SET));
 m.s.step=22;m.s.offset=A830_GX_GDSCR_PHYS;m.s.gdscr_before=0x2200000;m.s.value=0x2200001;
 assert(!Ace6GxWriteAllowed(&m.s,m.s.offset,m.s.value));m.s.quiet=m.s.rails_retained=1;assert(Ace6GxWriteAllowed(&m.s,m.s.offset,m.s.value));
 assert(!Ace6GxWriteAllowed(&m.s,m.s.offset,m.s.value^2)&&!Ace6GxReadAllowed(0x3d00000)&&!Ace6GxReadAllowed(A830_GX_GDSCR_PHYS+1));
 printf("PASS: OOB/GX closure model; two ACK residue profiles, %u operation faults (%u permanently retained), %u individual all-ones reads, %u silent set/ACK/collapse write losses, ten readiness/stale/timeout/collapse failures; exact OOB bits and preserved collapse fields; host shared votes never dropped; no retry; no hardware binding\n",faults,retained,all_ones,dropped);return 0;
}
