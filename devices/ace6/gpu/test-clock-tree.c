/* SPDX-License-Identifier: MIT */
/* Reuse the pinned MIT upstream dependency model unchanged. Its standalone
 * test main is compiled but this adapter suite has its own entry point. */
#define main upstream_power_model_main
#include "../../../../references/UniXNU-Adreno830/tests/test_sm8750_power.c"
#undef main
#include "GccVoteLease.h"
#include "ClockTreeLease.h"
#include <pthread.h>
#include <sched.h>
static Ace6GccVoteLease gpll;
static unsigned locked,irq,pause_read,paused,resume_read,effective_write_at,drop_restore;
static Ace6TreeLease tree;
typedef struct {const Sm8750GpuPowerIo *io;} VoteBinding;
static int thread_ok(void *p){(void)p;return !irq;}
static int take(void *p){(void)p;assert(!locked);locked=1;return 1;}
static int drop(void *p){(void)p;assert(locked);locked=0;return 1;}
static int vote_read(void *p,uint32_t *out){VoteBinding *b=p;assert(locked);return b->io->read32(b->io->cookie,0,0x52000,out);}
static int vote_write(void *p,uint32_t v){VoteBinding *b=p;assert(locked);return b->io->write32(b->io->cookie,0,0x52000,v);}
static int vote_wait(void *p,unsigned us){VoteBinding *b=p;return b->io->delay_us(b->io->cookie,us);}
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *io,Sm8750GpuPowerTrace *t,uint32_t request);
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *io,Sm8750GpuPowerTrace *t,uint32_t request)
{
 (void)t;VoteBinding b={io};const Ace6GccVoteOps o={&b,(uintptr_t)io,thread_ok,take,drop,vote_read,vote_write,vote_wait};
 int rc=Ace6GccVote(&gpll,&o,request);return !rc?Sm8750GpuPowerOk:Sm8750GpuPowerIoError;
}
static int gpll_idle(void *p){(void)p;return Ace6GccCanReturn(&gpll);}
static int host_read(void *p,unsigned b,uint32_t off,uint32_t *v)
{
 if(pause_read){pause_read=0;__atomic_store_n(&paused,1,__ATOMIC_RELEASE);while(!__atomic_load_n(&resume_read,__ATOMIC_ACQUIRE))sched_yield();}
 return model_read(p,b,off,v);
}
static int host_write(void *p,unsigned b,uint32_t off,uint32_t v)
{
 if(drop_restore&&tree.cleaning&&b==1&&off==0x10&&v==0x00440000){m.writes++;return 0;}
 int rc=model_write(p,b,off,v);if(!rc&&m.writes==effective_write_at)return -1;return rc;
}
static const Sm8750GpuPowerIo base={&m,host_read,host_write,model_delay};
static const Ace6TreeOps ops={NULL,(uintptr_t)&tree,&base,thread_ok,gpll_idle,Sm8750GpuPowerOn,Sm8750GpuPowerOff};
static void setup(unsigned pattern)
{
 reset(&m);memset(&tree,0,sizeof tree);memset(&gpll,0,sizeof gpll);locked=irq=pause_read=paused=resume_read=effective_write_at=drop_restore=0;
 m.gcc[0x71004/4]=0x88000003;m.gcc[0x52000/4]=0x60257f;
 m.gpucc[0x9080/4]=0x228800;m.gpucc[0]=0x100;m.gpucc[1]=0;m.gpucc[0x18/4]=1;
 m.gpucc[0x10/4]=0x00440000;m.gpucc[0x1c/4]=2;
 m.gpucc[0x931c/4]=m.gpucc[0x93f0/4]=0x100000;m.latched[0]=m.latched[1]=0x100000;
 for(unsigned n=0;n<Ace6TreeCount;++n)if(Ace6TreeFields[n].kind==A6TreeBranch){
  uint32_t *r=reg(&m,Ace6TreeFields[n].block,Ace6TreeFields[n].offset);
  if(pattern==1||(pattern==2&&(n&1)))*r|=1;else *r&=~1u;
 }
}
static void clean(void)
{
 assert(Ace6TreeCanReturn(&tree)&&gpll_idle(NULL)&&!m.violation&&tree.restored==22&&tree.parked==3);
 for(unsigned n=0;n<Ace6TreeCount;++n){
  const Ace6TreeField *f=&Ace6TreeFields[n];
  if(f->kind!=A6TreeCritical)assert(!((*reg(&m,f->block,f->offset)^tree.before[n])&f->mask));
 }
 assert((m.gcc[0x52000/4]&0x18000)==0&&(m.latched[0]&0x700)==0&&(m.latched[1]&0x700)==0);
 assert((m.gpucc[0x9080/4]&1)==0); /* CX remains caller-owned. */
}
typedef struct {int rc;} ReleaseContext;
static void *release_thread(void *p){ReleaseContext *r=p;r->rc=Ace6TreeRelease(&tree,&ops);return NULL;}
int main(void)
{
 unsigned acquire_faults=0,rolled_back=0,retained=0,release_faults=0,effective_faults=0;
 for(unsigned pattern=0;pattern<3;++pattern){
  setup(pattern);assert(!Ace6TreeAcquire(&tree,&ops,1)&&tree.on_trace.step==Sm8750GpuStepDone&&!m.violation);
  assert(!Ace6TreeCanReturn(&tree)&&tree.on_gmu_cfg==0x201&&tree.on_hub_cfg==0x505);
  assert(Ace6TreeAcquire(&tree,&ops,1)==Ace6TreeBusy);
  m.gcc[0x52000/4]^=1u<<22;const uint32_t unrelated=m.gcc[0x52000/4]&~0x18000u;
  assert(!Ace6TreeRelease(&tree,&ops));clean();
  assert((m.gcc[0x52000/4]&~0x18000u)==unrelated);assert(!Ace6TreeRelease(&tree,&ops));
 }
 setup(2);assert(!Ace6TreeAcquire(&tree,&ops,1));
 const unsigned ar=m.reads,aw=m.writes,ad=m.delays;assert(!Ace6TreeRelease(&tree,&ops));clean();
 const unsigned rr=m.reads-ar,rw=m.writes-aw,rd=m.delays-ad;
 for(unsigned kind=0;kind<3;++kind)for(unsigned n=1;n<=(kind==0?ar:kind==1?aw:ad);++n){
  setup(2);if(kind==0)m.fail_read_at=n;if(kind==1)m.fail_write_at=n;if(kind==2)m.fail_delay_at=n;
  assert(Ace6TreeAcquire(&tree,&ops,1));
  int rc=Ace6TreeRelease(&tree,&ops);assert(!m.violation);
  if(!rc){assert(Ace6TreeCanReturn(&tree)&&gpll_idle(NULL));if(tree.started)clean();++rolled_back;}
  else{assert(tree.phase==2&&!Ace6TreeCanReturn(&tree));const unsigned r=m.reads,w=m.writes;
   assert(Ace6TreeRelease(&tree,&ops)==Ace6TreeQuarantine&&m.reads==r&&m.writes==w);++retained;}
  ++acquire_faults;
 }
 for(unsigned kind=0;kind<3;++kind)for(unsigned n=1;n<=(kind==0?rr:kind==1?rw:rd);++n){
  setup(2);assert(!Ace6TreeAcquire(&tree,&ops,1));
  if(kind==0)m.fail_read_at=m.reads+n;if(kind==1)m.fail_write_at=m.writes+n;if(kind==2)m.fail_delay_at=m.delays+n;
  assert(Ace6TreeRelease(&tree,&ops)&&tree.phase==2&&!m.violation&&!Ace6TreeCanReturn(&tree));++release_faults;
 }
 for(unsigned n=1;n<=aw;++n){
  setup(2);effective_write_at=n;assert(Ace6TreeAcquire(&tree,&ops,1));
  int rc=Ace6TreeRelease(&tree,&ops);assert(!m.violation);
  if(!rc)clean();else assert(tree.phase==2&&!Ace6TreeCanReturn(&tree));++effective_faults;
 }
 setup(2);assert(!Ace6TreeAcquire(&tree,&ops,1));drop_restore=1;
 assert(Ace6TreeRelease(&tree,&ops)==Ace6TreeRestore&&tree.phase==2&&!m.violation);
 setup(2);assert(!Ace6TreeAcquire(&tree,&ops,1));m.frozen_rcg=0x93ec;
 assert(Ace6TreeRelease(&tree,&ops)&&tree.phase==2&&!m.violation&&(m.gpucc[0]&1)&&m.gpucc[1]==1&&gpll.active);
 for(unsigned bad=0;bad<7;++bad){
  setup(2);if(bad==0)m.gcc[0x71004/4]=0;if(bad==1)m.gpucc[1]=1;if(bad==2)m.gpucc[0x931c/4]=0x201;
  if(bad==3)m.gpucc[0x93ec/4]|=2;if(bad==4)m.gpucc[0x907c/4]=1;if(bad==5)irq=1;
  assert(Ace6TreeAcquire(&tree,&ops,bad!=6)&&!m.writes&&Ace6TreeCanReturn(&tree));
 }
 setup(2);assert(!Ace6TreeAcquire(&tree,&ops,1));Ace6TreeOps foreign=ops;foreign.domain++;
 assert(Ace6TreeRelease(&tree,&foreign)==Ace6TreeArgument);
 pause_read=1;ReleaseContext result={-999};pthread_t worker;assert(!pthread_create(&worker,NULL,release_thread,&result));
 while(!__atomic_load_n(&paused,__ATOMIC_ACQUIRE))sched_yield();
 assert(Ace6TreeRelease(&tree,&ops)==Ace6TreeBusy&&!Ace6TreePrepareReturn(&tree));
 __atomic_store_n(&resume_read,1,__ATOMIC_RELEASE);assert(!pthread_join(worker,NULL)&&!result.rc);clean();
 assert(Ace6TreeAcquire(&tree,&ops,1)==Ace6TreeClosed);
 printf("PASS: three inherited-branch profiles; actual pinned power bodies and dependency model; %u acquire faults (%u restored, %u retained); %u release faults quarantined; %u effective-write failures; ignored restore quarantine; frozen RCG preserves live sources; seven zero-write refusals; concurrent release/return closure; borrowed branches and unrelated votes preserved\n",acquire_faults,rolled_back,retained,release_faults,effective_faults);
}
