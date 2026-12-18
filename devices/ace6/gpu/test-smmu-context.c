/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "SmmuContextLease.h"
static struct {
 uint32_t reg[0x40000/4];
 _Alignas(16384) uint64_t memory[4][2048];
 Ace6SmmuContextLease lease;Ace6SmmuReadReport report;
 unsigned op,fail,thread,allocated,published,freed,write_count,effective_failure,freeze,corrupt;
 uint64_t time;
} m;
static int tick(void){return ++m.op==m.fail;}
static int th(void *p){(void)p;return m.thread;}
static int rd(void *p,uint32_t at,uint32_t *v)
{(void)p;assert(at<0x40000&&!(at&3));if(tick())return -1;*v=m.reg[at/4];if((at&4095)==0x7f4&&at>=0x20000&&m.freeze)*v=1;return 0;}
static int wr(void *p,uint32_t at,uint32_t v)
{
 (void)p;assert(Ace6ContextWriteAllowed(&m.lease,at,4,v));int fail=tick();
 if(fail&&!m.effective_failure)return -1;
 m.reg[at/4]=v;m.write_count++;
 if((at&4095)==0x10&&at>=0x20000)m.reg[at/4]|=0x60;
 if(m.corrupt&&(at&4095)==0x30&&at>=0x20000)m.reg[at/4]^=1;
 return fail?-1:0;
}
static int wr64(void *p,uint32_t at,uint64_t v)
{
 (void)p;assert(!(at&7)&&Ace6ContextWriteAllowed(&m.lease,at,8,v));int fail=tick();
 if(fail&&!m.effective_failure)return -1;
 m.reg[at/4]=(uint32_t)v;m.reg[at/4+1]=(uint32_t)(v>>32);m.write_count++;return fail?-1:0;
}
static uint64_t now(void *p){(void)p;return m.time;}
static int delay(void *p,unsigned us){(void)p;m.time+=us;return tick()?-1:0;}
static int prep(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b)
{
 (void)p;assert(n<2&&bits==36&&!(m.allocated&(1u<<n)));if(tick())return -1;
 const uint64_t pa=UINT64_C(0x900000000)+n*0x100000;
 *b=(Ace6SmmuBacking){(uintptr_t)m.memory[n*2],(uintptr_t)m.memory[n*2+1],pa,pa+16384,16384,16384};
 m.allocated|=1u<<n;return 0;
}
static int pub(void *p,unsigned n){(void)p;assert(m.allocated&(1u<<n));if(tick())return -1;m.published|=1u<<n;return 0;}
static int rel(void *p,unsigned n)
{
 (void)p;assert(m.allocated&(1u<<n));
 if(m.lease.mutated)for(unsigned k=0;k<2;++k){
  assert(m.lease.bank[k].cleared);const uint32_t at=m.lease.bank[k].base;
  assert(!m.reg[at/4]&&!m.reg[(at+0x20)/4]&&!m.reg[(at+0x24)/4]&&!m.reg[(at+0x28)/4]&&!m.reg[(at+0x2c)/4]);
 }
 if(tick())return -1;m.allocated&=~(1u<<n);m.published&=~(1u<<n);m.freed++;return 0;
}
static const Ace6SmmuContextOps ops={NULL,0x40000,th,rd,wr,wr64,now,delay,prep,pub,rel,NULL,NULL,NULL};
static void reset(unsigned groups,unsigned banks)
{
 memset(&m,0,sizeof m);m.thread=1;m.reg[0x20/4]=0x4c017e00|groups;m.reg[0x24/4]=0x40000000|banks;
 m.reg[0x28/4]=0x5511;m.reg[0]=0x280406;m.reg[0x10/4]=0x1c;
 for(unsigned n=0;n<groups;++n)m.reg[(0xc00+4*n)/4]=0x03000018;
 for(unsigned n=0;n<banks;++n){unsigned base=(32+n)*4096;m.reg[base/4]=0x12345678;m.reg[(base+4)/4]=3;m.reg[(base+0x58)/4]=0x40;}
}
static int run(void){return Ace6ContextRun(&ops,&m.lease,&m.report,1);}
int main(void)
{
 unsigned cases=0;const unsigned groups[]={24,132,255},banks[]={21,32};
 for(unsigned a=0;a<3;++a)for(unsigned b=0;b<2;++b){
  reset(groups[a],banks[b]);assert(run()==0);assert(m.lease.completed==3&&m.lease.syncs==4&&m.freed==2&&!m.allocated);
  assert(m.lease.bank[0].walked==4&&m.lease.bank[1].walked==4&&m.lease.bank[0].seen.tcr==0x802019);
  for(unsigned n=0;n<groups[a];++n)assert(!m.reg[(0x800+4*n)/4]&&m.reg[(0xc00+4*n)/4]==0x03000018);
  assert(m.reg[0]==0x280406&&m.reg[0x10/4]==0x1c);
  for(unsigned n=0;n<banks[b];++n)assert(m.reg[((32+n)*4096+4)/4]==3&&m.reg[((32+n)*4096+0x58)/4]==0x40);
  assert(Ace6ContextCanReturn(&m.lease)&&Ace6ContextPrepareReturn(&m.lease));
  const unsigned op=m.op;assert(run()==Ace6ContextBusy&&m.op==op);cases++;
 }
 reset(24,21);assert(run()==0);const unsigned total=m.op;unsigned retained=0,clean=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned at=1;at<=total;++at){
  reset(24,21);m.fail=at;m.effective_failure=effective;assert(run()!=0);
  if(m.lease.mutated||m.lease.prepared){
   assert(m.lease.phase==4&&m.lease.quarantines==1&&!Ace6ContextCanReturn(&m.lease)&&!Ace6ContextPrepareReturn(&m.lease));retained++;
  }else{assert(!m.allocated&&Ace6ContextCanReturn(&m.lease));clean++;}
 }
 for(unsigned k=0;k<5;++k){reset(255,21);const unsigned last=254;
  m.reg[(0x800+4*last)/4]=0x80000000|(k==0?0:k==1?1:k==2?5:7);
  m.reg[(0xc00+4*last)/4]=k==3?0:k==4?2:0x20300;
  assert(run()==Ace6ContextForeign&&!m.write_count&&!m.allocated);
 }
 reset(24,21);m.reg[0]&=~0x400u;assert(run()==Ace6ContextMismatch&&!m.write_count);
 reset(24,21);m.thread=0;assert(run()==Ace6ContextArgument&&!m.op);
 reset(24,21);assert(Ace6ContextRun(&ops,&m.lease,&m.report,0)==Ace6ContextArgument&&!m.op);
 reset(24,21);m.corrupt=1;assert(run()==Ace6ContextMismatch&&m.lease.phase==4&&!m.lease.enabled&&m.allocated==3);
 reset(24,21);m.freeze=1;assert(run()==Ace6ContextTimeout&&m.lease.phase==4&&m.allocated==3&&m.time>=10000);
 reset(24,21);assert(run()==0);m.lease.phase=1;m.lease.prepared=3;
 const uint32_t forbidden[]={0,0x10,0x48,0x800,0xc00,0x20004,0x20058,0x21000,0x21020,0x210610};
 for(unsigned n=0;n<sizeof forbidden/sizeof forbidden[0];++n)assert(!Ace6ContextWriteAllowed(&m.lease,forbidden[n],4,0));
 assert(!Ace6ContextWriteAllowed(&m.lease,0x20020,8,0xdeadbeef));
 printf("PASS: %u dynamic layouts; %u operation faults (%u retained, %u clean); effective-write errors, pre-enable mismatch, 10ms timeout, foreign routes and closure\n",cases,total*2,retained,clean);
 return 0;
}
