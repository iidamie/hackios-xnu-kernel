/* SPDX-License-Identifier: MIT */
#include "rscc-cycle-helper.inc"
#include <stdarg.h>
#include "GxPowerLease.h"
#include "HfiProtocol.h"
static Ace6GxLease ace6_gx_lease;
static Ace6HfiReport h;
const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void){return &h;}
static struct {uint32_t routed;} ace6_stream_lease;
static struct {uint32_t enabled;} ace6_context_lease;
static unsigned rails_called,quiet_failed;
static int a6gc_thread(void *p){(void)p;return 1;}
int hakios_ace6_gpu_smmu_memory_active(void){return b.armed&&!b.quiesced;}
int hakios_ace6_gpu_gx_rails_retain(void){rails_called++;return !tick();}
void hakios_tl(const char *f,...){(void)f;}
#define ace6_gmu_boot b.lease
static int integrated_memory(void *,unsigned);
static const Ace6GmuBootOps a6gb_ops={NULL,cold,cycle_read,cycle_write,now,wait_us,integrated_memory};
#define a6sec_now now
#define a6gc_delay_us wait_us
static int a6gx_read(void *p,uint32_t at,uint32_t *v)
{(void)p;assert(Ace6GxReadAllowed(at));if(tick())return -1;*v=*reg(at);return 0;}
static int a6gx_write(void *p,uint32_t at,uint32_t v)
{
 (void)p;assert(Ace6GxWriteAllowed(&ace6_gx_lease,at,v));int f=tick();if(f&&!b.effective)return -1;
 if(at==A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET)&&v==A830_OOB_GPU_SET){
  *reg(A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO))|=A830_OOB_GPU_ACK;
  *reg(A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS))=0;*reg(A830_GX_GDSCR_PHYS)=0x82200000;
 }else if(at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR))*reg(A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO))&=~v;
 else if(at==A830_GX_GDSCR_PHYS){
  assert(b.lease.reset==1&&b.lease.tcs_idle==1023&&(*reg(A6GX_AT(A8XX_GBIF_HALT_ACK))&2)&&rails_called==1);
  *reg(at)=v&~SM8750_GDSC_PWR_ON;*reg(A830_GX_CFG_GDSCR_PHYS)=0x8000;*reg(A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS))=3;
 }
 return f?-1:0;
}
#define ACE6_GPU_GX_HOST 1
#include "XnuGxPowerProbe.inc"
static int integrated_memory(void *p,unsigned op)
{
 if(op==4||op==5){if(op==5&&quiet_failed)*reg(A6GX_AT(A8XX_GMUCX_CM3_SYSRESET))=0;return a6gx_memory(op);}
 if(op==3){int r=memory(p,op);if(!r){h.phase=3;h.vote_enabled=h.votes=1;h.sent=h.acks=6;}return r;}
 return memory(p,op);
}
static void init(unsigned asleep)
{
 cycle_setup(asleep,0);memset(&ace6_gx_lease,0,sizeof ace6_gx_lease);memset(&h,0,sizeof h);
 rails_called=a6gx_denied=a6gx_halt_held=quiet_failed=0;
 ace6_stream_lease.routed=7;ace6_context_lease.enabled=3;b.lease.gx_enabled=1;
 *reg(A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS))=3;
}
int main(void)
{
 legacy_cycle_main();unsigned total=0,retained=0,clean=0;
 for(unsigned asleep=0;asleep<2;++asleep){
  init(asleep);assert(!Ace6GmuBootRun(&a6gb_ops,&b.lease));unsigned count=b.op;
  assert(Ace6GmuBootStopped(&b.lease)&&b.lease.gx_done&&b.lease.gx_stopped&&ace6_gx_lease.phase==3&&b.quiesced&&!a6gx_halt_held);
  assert(rails_called==1&&ace6_gx_lease.rails_retained&&b.lease.cycle_completed);
  assert(!Ace6GmuBootFinish(&a6gb_ops,&b.lease));assert(!Ace6GxCanReturn(&ace6_gx_lease));
  assert(!Ace6GxFinish(&ace6_gx_lease));b.lease.phase=0;assert(Ace6GmuBootCanReturn(&b.lease)&&Ace6GxCanReturn(&ace6_gx_lease));
  a6gx_report();
  for(unsigned effect=0;effect<2;++effect)for(unsigned f=1;f<=count;++f){
   init(asleep);b.fail=f;b.effective=effect;(void)Ace6GmuBootRun(&a6gb_ops,&b.lease);total++;
   if(b.lease.phase==4||ace6_gx_lease.phase==4){retained++;assert(!b.quiesced&&!Ace6GmuBootCanReturn(&b.lease));}
   else if(Ace6GmuBootStopped(&b.lease)){clean++;assert(!b.lease.gx_attempted||ace6_gx_lease.stopped);}
   else{clean++;assert(!b.lease.writes&&!b.armed);}
  }
 }
 init(0);quiet_failed=1;assert(Ace6GmuBootRun(&a6gb_ops,&b.lease)&&b.lease.phase==4&&!b.quiesced&&!rails_called);
 init(0);h.sent=5;ace6_context_lease.enabled=0;
 assert(Ace6GmuBootRun(&a6gb_ops,&b.lease)&&!ace6_gx_lease.writes&&b.lease.phase==4&&!b.quiesced);
 init(0);b.lease.protocol_enabled=0;assert(Ace6GmuBootRun(&a6gb_ops,&b.lease)&&!b.op);
 printf("PASS: actual GX adapter ready/quiet/stop dispatcher with GMU/RSCC engine; %u operation faults (%u retained, %u clean); reset/TCS/GBIF precede collapse, halt released before sleep; native backing never quiesced on uncertain GX state; no hardware\n",total,retained,clean);return 0;
}
