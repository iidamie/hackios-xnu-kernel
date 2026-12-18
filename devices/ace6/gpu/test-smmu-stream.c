/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "SmmuStreamLease.h"
static struct {
 uint32_t reg[0x40000/4];_Alignas(16384) uint64_t memory[4][2048];
 Ace6SmmuContextLease lease;Ace6SmmuStreamLease stream;Ace6SmmuReadReport report;
 unsigned op,fail,thread,allocated,freed,write_count,effective_failure,idle,idle_checks,drop_idle,take_slot,add_foreign;
 int context_rc,stream_rc;uint64_t time;
 unsigned body_calls,body_fail,body_idle_loss;
} m;
static int tick(void){return ++m.op==m.fail;}
static int th(void *p){(void)p;return m.thread;}
static int rd(void *p,uint32_t at,uint32_t *v){(void)p;assert(at<0x40000&&!(at&3));if(tick())return -1;*v=m.reg[at/4];return 0;}
static int wr(void *p,uint32_t at,uint32_t v)
{
 (void)p;assert(Ace6ContextWriteAllowed(&m.lease,at,4,v)||Ace6StreamWriteAllowed(&m.stream,at,v));int fail=tick();
 if(fail&&!m.effective_failure)return -1;m.reg[at/4]=v;m.write_count++;
 if((at&4095)==0x10&&at>=0x20000)m.reg[at/4]|=0x60;return fail?-1:0;
}
static int wr64(void *p,uint32_t at,uint64_t v)
{
 (void)p;assert(!(at&7)&&Ace6ContextWriteAllowed(&m.lease,at,8,v));int fail=tick();
 if(fail&&!m.effective_failure)return -1;m.reg[at/4]=(uint32_t)v;m.reg[at/4+1]=(uint32_t)(v>>32);m.write_count++;return fail?-1:0;
}
static uint64_t now(void *p){(void)p;return m.time;}
static int delay(void *p,unsigned us){(void)p;m.time+=us;return tick()?-1:0;}
static int prep(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b)
{
 (void)p;assert(n<2&&bits==36);if(tick())return -1;const uint64_t pa=UINT64_C(0x900000000)+n*0x100000;
 *b=(Ace6SmmuBacking){(uintptr_t)m.memory[n*2],(uintptr_t)m.memory[n*2+1],pa,pa+16384,16384,16384};m.allocated|=1u<<n;return 0;
}
static int pub(void *p,unsigned n){(void)p;assert(m.allocated&(1u<<n));return tick()?-1:0;}
static int rel(void *p,unsigned n)
{
 (void)p;assert(m.allocated&(1u<<n));assert(Ace6StreamCanReturn(&m.stream));
 if(m.lease.mutated)for(unsigned k=0;k<2;++k){unsigned at=m.lease.bank[k].base;assert(m.lease.bank[k].cleared&&!m.reg[at/4]&&!m.reg[(at+0x20)/4]&&!m.reg[(at+0x24)/4]);}
 if(tick())return -1;m.allocated&=~(1u<<n);m.freed++;return 0;
}
static int idle(void *p)
{
 (void)p;m.idle_checks++;if(tick())return 0;
 if(m.take_slot&&m.idle_checks==2){unsigned slot=m.stream.stream[0].slot;m.reg[(0x800+4*slot)/4]=0x80000300;m.reg[(0xc00+4*slot)/4]=0x20300;}
 if(m.add_foreign&&m.idle_checks==3){unsigned slot=m.report.groups-1;m.reg[(0x800+4*slot)/4]=0x80000005;m.reg[(0xc00+4*slot)/4]=0x20300;}
 return m.idle&&m.idle_checks!=m.drop_idle;
}
static const Ace6SmmuContextOps ops={NULL,0x40000,th,rd,wr,wr64,now,delay,prep,pub,rel,NULL,NULL,NULL};
static const Ace6StreamMasterOps master={NULL,idle};
static int cycle(void *p,const Ace6SmmuContextOps *o,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{(void)p;m.stream_rc=Ace6StreamRun(o,&master,&m.stream,c,r);return m.stream_rc&&!Ace6StreamCanReturn(&m.stream)?Ace6ContextIo:0;}
static const Ace6ContextStage stage={NULL,cycle};
static int held_body(void *p)
{
 (void)p;m.body_calls++;assert(m.allocated==3&&m.lease.enabled==3&&m.stream.phase==1&&m.stream.step==30&&m.stream.routed==7&&!m.stream.faulted);
 for(unsigned n=0;n<3;++n){const Ace6SmmuStream *s=&m.stream.stream[n];assert(m.reg[(0x800+4*s->slot)/4]==(0x80000000u|s->sid)&&(m.reg[(0xc00+4*s->slot)/4]&0x030303ff)==(0x300|s->bank));}
 if(m.body_idle_loss)m.idle=0;return tick()||m.body_fail?-1:0;
}
static int held_cycle(void *p,const Ace6SmmuContextOps *o,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{(void)p;return Ace6StreamRunWithBody(o,&master,&m.stream,c,r,held_body,NULL);}
static const Ace6ContextStage held_stage={NULL,held_cycle};
static void reset(unsigned groups,unsigned banks)
{
 memset(&m,0,sizeof m);m.thread=m.idle=1;m.reg[0x20/4]=0x4c017e00|groups;m.reg[0x24/4]=0x40000000|banks;m.reg[0x28/4]=0x5511;m.reg[0]=0x280406;m.reg[0x10/4]=0x1c;
 for(unsigned n=0;n<groups;++n)m.reg[(0xc00+4*n)/4]=0x03000018;
 for(unsigned n=0;n<banks;++n){unsigned b=(32+n)*4096;m.reg[b/4]=0x12345678;m.reg[(b+4)/4]=3;m.reg[(b+0x58)/4]=0x400;}
 m.reg[(0x800+4*2)/4]=0x80006000;m.reg[(0xc00+4*2)/4]=0x20300;
}
static int run(void){m.context_rc=Ace6ContextRunStages(&ops,&m.lease,&m.report,1,&stage);return m.context_rc?m.context_rc:m.stream_rc;}
int main(void)
{
 const unsigned groups[]={24,132,255},banks[]={21,32};unsigned profiles=0;
 for(unsigned a=0;a<3;++a)for(unsigned b=0;b<2;++b){
  reset(groups[a],banks[b]);assert(run()==0&&m.stream.step==60&&m.stream.claimed==7&&m.stream.routed==7&&m.stream.faulted==7&&m.stream.detached==7&&m.stream.writes==15&&m.freed==2&&!m.allocated);
  assert(m.stream.master_checks==6&&m.reg[(0x800+8)/4]==0x80006000&&m.reg[(0xc00+8)/4]==0x20300);
  for(unsigned n=0;n<3;++n){Ace6SmmuStream *s=&m.stream.stream[n];assert(s->slot!=2&&!m.reg[(0x800+4*s->slot)/4]&&m.reg[(0xc00+4*s->slot)/4]==0x20300);}
  assert(Ace6StreamPrepareReturn(&m.stream));profiles++;
 }
 reset(255,32);for(unsigned n=0;n<255;++n){m.reg[(0x800+4*n)/4]=0x80000100+n;m.reg[(0xc00+4*n)/4]=0x20300;}
 const unsigned free_slots[]={130,131,254};for(unsigned n=0;n<3;++n)m.reg[(0x800+4*free_slots[n])/4]=0;
 assert(run()==0);for(unsigned n=0;n<3;++n)assert(m.stream.stream[n].slot==free_slots[n]);profiles++;
 reset(24,21);assert(run()==0);const unsigned total=m.op;unsigned retained=0,clean=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned at=1;at<=total;++at){
  reset(24,21);m.fail=at;m.effective_failure=effective;assert(run()!=0);
  if(m.lease.phase==4||m.stream.phase==4){assert(!Ace6ContextCanReturn(&m.lease)||!Ace6StreamCanReturn(&m.stream));retained++;}
  else {assert(!m.allocated&&Ace6ContextCanReturn(&m.lease)&&Ace6StreamCanReturn(&m.stream));clean++;}
 }
 reset(24,21);m.idle=0;assert(run()==Ace6StreamPrerequisite&&!m.stream.writes&&!m.context_rc&&!m.allocated);
 reset(24,21);m.take_slot=1;assert(run()==Ace6StreamForeign&&!m.stream.writes&&!m.context_rc&&!m.allocated);
 reset(24,21);m.add_foreign=1;assert(run()!=0&&m.stream.phase==4&&m.lease.phase==4&&m.allocated==3);
 for(unsigned at=3;at<=6;++at){reset(24,21);m.drop_idle=at;assert(run()!=0&&m.stream.phase==4&&m.allocated==3);}
 reset(24,21);m.reg[0x20/4]|=0x100;assert(run()!=0&&!m.write_count&&!m.allocated);
 reset(24,21);m.stream.phase=2;assert(run()==Ace6StreamBusy&&!m.stream.writes&&!m.allocated);
 printf("PASS: %u stream/context layouts including slots beyond 128; %u operation faults (%u retained, %u clean); effective-write errors, reserved slot, takeover, late conflicts, idle loss and closure\n",profiles,total*2,retained,clean);
 reset(24,21);assert(!Ace6ContextRunStages(&ops,&m.lease,&m.report,1,&held_stage)&&m.body_calls==1&&m.stream.master_checks==7&&m.freed==2&&!m.allocated);
 const unsigned held_total=m.op;unsigned held_retained=0,held_clean=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned at=1;at<=held_total;++at){
  reset(24,21);m.fail=at;m.effective_failure=effective;assert(Ace6ContextRunStages(&ops,&m.lease,&m.report,1,&held_stage)!=0);
  if(m.lease.phase==4||m.stream.phase==4){held_retained++;assert(!Ace6ContextCanReturn(&m.lease)||!Ace6StreamCanReturn(&m.stream));}
  else {held_clean++;assert(!m.allocated&&Ace6ContextCanReturn(&m.lease)&&Ace6StreamCanReturn(&m.stream));}
 }
 reset(24,21);m.body_fail=1;assert(Ace6ContextRunStages(&ops,&m.lease,&m.report,1,&held_stage)!=0&&m.allocated==3&&!m.freed&&m.stream.phase==4);
 reset(24,21);m.body_idle_loss=1;assert(Ace6ContextRunStages(&ops,&m.lease,&m.report,1,&held_stage)!=0&&m.allocated==3&&!m.freed&&m.stream.phase==4);
 printf("PASS: retained live stream body and post-stop cold recheck; %u operation faults (%u retained, %u clean); body failure/idle loss retain routes, contexts and backing\n",held_total*2,held_retained,held_clean);
 return 0;
}
