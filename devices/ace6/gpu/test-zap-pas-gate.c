/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "Sm8750Scm.h"
#include "ZapPasGate.h"
static Ace6ZapPasGate gate;
static Sm8750Scm scm;
static uint64_t us;
static unsigned held,calls,behavior,round,denied;
static void request(uint64_t r[8],unsigned stage)
{memset(r,0,64);r[0]=Ace6ZapPasFid(stage);r[1]=stage==1?0x82:(stage==2?3:1);r[2]=13;if(stage==1)r[3]=0x940000000ull;if(stage==2){r[3]=0x9b09a000;r[4]=4096;}}
static int smc(void *p,uint64_t r[8])
{
 (void)p;assert(held);if(!Ace6ZapPasAuthorize(&gate,r)){denied++;return -1;}calls++;
 if(r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX){r[0]=0;r[1]=7;r[2]=1;}
 else if(r[0]==SM8750_SCM_WAITQ_RESUME){r[0]=r[1]=0;}
 else if(!round++&&behavior==1){r[0]=1;r[6]=0x12345;}
 else if(round==1&&behavior==2){r[0]=2;r[1]=7;r[2]=9;}
 else if(round==1&&behavior==3){r[0]=(uint64_t)(int64_t)Sm8750ScmX0Busy;}
 else {r[0]=0;r[1]=behavior==4?1:0;}
 Ace6ZapPasObserve(&gate,r);return 0;
}
static uint64_t now(void *p){(void)p;return us;}
static void sleep_us(void *p,uint32_t n){(void)p;us+=n;}
static void lock(void *p){(void)p;assert(!held);held=1;}
static void unlock(void *p){(void)p;assert(held);held=0;}
static const Sm8750ScmOps ops={0,smc,now,sleep_us,lock,unlock,0,0};
static void setup(unsigned mode)
{memset(&gate,0,sizeof gate);us=held=calls=round=denied=0;behavior=mode;Sm8750ScmInit(&scm,&ops);assert(Ace6ZapPasBegin(&gate,0x940000000ull,1,1));}
static int call(unsigned n,Sm8750SmcResult *out)
{
 if(n==1)return Sm8750ScmPasInitImage(&scm,13,0x940000000ull,out);
 if(n==2)return Sm8750ScmPasMemSetup(&scm,13,0x9b09a000,4096,out);
 if(n==3)return Sm8750ScmPasAuthAndReset(&scm,13,out);
 const uint64_t args[4]={13,0,0,0};return Sm8750ScmCall(&scm,ACE6_ZAP_PAS_SHUTDOWN,1,args,out);
}
int main(void)
{
 for(unsigned mode=0;mode<=3;++mode){setup(mode);for(unsigned n=1;n<=4;++n){round=0;Sm8750SmcResult r;int rc=call(n,&r);assert(!rc&&!(uint32_t)r.x1&&Ace6ZapPasComplete(&gate,&r));}assert(!denied&&!held&&gate.completed==15&&gate.stage==5&&Ace6ZapPasCanReturn(&gate)&&Ace6ZapPasPrepareReturn(&gate));assert(!Ace6ZapPasBegin(&gate,0x940000000ull,1,1));}
 unsigned mutants=0;
 for(unsigned stage=1;stage<=4;++stage)for(unsigned index=0;index<8;++index){
  setup(0);gate.stage=stage;uint64_t r[8];request(r,stage);r[index]^=1;
  assert(!Ace6ZapPasAuthorize(&gate,r)&&gate.transport.denied==1);mutants++;
 }
 for(unsigned stage=1;stage<=4;++stage)for(unsigned bad=0;bad<5;++bad){
  setup(0);gate.stage=stage;uint64_t r[8];request(r,stage);assert(Ace6ZapPasAuthorize(&gate,r));r[0]=r[1]=0;Ace6ZapPasObserve(&gate,r);
  Sm8750SmcResult out={0};out.fid=Ace6ZapPasFid(stage);
  if(bad==0)out.x0=-1;else if(bad==1)out.x1=1;else if(bad==2)out.status=Sm8750ScmTimeout;else if(bad==3)out.fid++;else gate.transport.pending_wait=1;
  assert(!Ace6ZapPasComplete(&gate,&out)&&gate.quarantined&&!Ace6ZapPasCanReturn(&gate)&&!Ace6ZapPasPrepareReturn(&gate));
 }
 setup(4);Sm8750SmcResult failed;assert(call(1,&failed)!=0&&!Ace6ZapPasComplete(&gate,&failed)&&gate.quarantined);
 setup(0);uint64_t r[8];request(r,1);r[0]=SM8750_SCM_CP_SMMU_APERTURE;assert(!Ace6ZapPasAuthorize(&gate,r));
 setup(0);request(r,1);r[2]=12;assert(!Ace6ZapPasAuthorize(&gate,r));
 setup(0);assert(!Ace6ZapPasPrepareReturn(&gate));assert(!Ace6ZapPasBegin(&gate,0x940000000ull,1,1));
 memset(&gate,0,sizeof gate);assert(!Ace6ZapPasBegin(&gate,0x940001000ull,1,1)&&!Ace6ZapPasBegin(&gate,UINT64_C(1)<<36,1,1)&&!Ace6ZapPasBegin(&gate,0x940000000ull,0,1)&&!Ace6ZapPasBegin(&gate,0x940000000ull,1,0));
 assert(Ace6ZapPasPrepareReturn(&gate)&&!Ace6ZapPasBegin(&gate,0x940000000ull,1,1));
 printf("PASS: PAS13 private gate with actual pinned SCM engine; success/INTERRUPTED/WAITQ/EBUSY sequences, %u mutated request registers, 20 invalid completions, PAS13-only exact metadata/region/span, no aperture grant; failed sessions retain ownership; unbound model only\n",mutants);return 0;
}
