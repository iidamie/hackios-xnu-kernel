/* SPDX-License-Identifier: MIT */
#define main upstream_scm_tests
#include "Sm8750Scm.h"
#include "tests/test_sm8750_scm.c"
#undef main
#include "ScmGate.h"
static Ace6ScmGate gate;
static Model gate_model;
static int gated_smc(void *p,uint64_t r[8])
{
 if(!Ace6ScmAuthorize(&gate,r))return -1;
 int rc=model_smc(p,r);if(!rc)Ace6ScmObserve(&gate,r);return rc;
}
static Model *gate_reset(void)
{
 Model *m=reset(&gate_model);memset(&gate,0,sizeof gate);
 g_ops.smc=gated_smc;
 CHECK(Ace6ScmBegin(&gate,1,1),"gate begin");return m;
}
int main(void)
{
 CHECK(!upstream_scm_tests(),"original scripted SCM suite");
 Sm8750SmcResult r;Model *m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),0,0xdeadbeef,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&gate.init_issued==1&&gate.calls==1,"GPU init and x1 observation");
 CHECK(Ace6ScmFinish(&gate,0)&&Ace6ScmCanReturn(&gate),"terminal completion");done(m);
 m=gate_reset();Step *first=expect(m,0x42002801,1,9,0,0,0);answer(first,1,0,0,0);
 first->out[6]=0x1234;first->out_mask|=1u<<6;
 Step *cont=expect(m,1,1,9,0,0,0);cont->in[6]=0x1234;cont->in_mask|=1u<<6;answer(cont,0,0,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&r.interrupted==1&&gate.calls==2&&Ace6ScmFinish(&gate,0),"A6 interrupted binding");done(m);
 m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),2,1,0x77,0);
 answer(expect(m,0xc2002403,0,0,0,0,0),0,1,1,0);
 answer(expect(m,0x42002402,1,0x77,0,0,0),0,0,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&r.waitq==1&&gate.calls==3&&!gate.pending_wait&&Ace6ScmFinish(&gate,0),"actual WAITQ poll/resume through gate");done(m);
 m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),3,1,0x81,Sm8750ScmWakeOne);
 answer(expect(m,0x42002401,1,0x81,0,0,0),0,0,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&r.waitq==1&&g_scm.wakes[1]==1&&
     !gate.pending_wait&&Ace6ScmFinish(&gate,0),"WAITQ_WAKE signals and ACKs its call context");done(m);
 m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),2,1,0x88,0);
 Step *poll=expect(m,0xc2002403,0,0,0,0,0);answer(poll,-4,0,0,0);poll->repeat=1;
 g_scm.budget_us=2500;
 CHECK(Sm8750ScmGpuInitRegs(&g_scm,9,&r)==Sm8750ScmTimeout&&r.unfinished&&
     !Ace6ScmFinish(&gate,0)&&gate.phase==2&&!Ace6ScmPrepareReturn(&gate),"pending WAITQ retains ownership");
 unsigned smcs=m->smcs;
 CHECK(Sm8750ScmGpuInitRegs(&g_scm,9,&r)==Sm8750ScmStalled&&m->smcs==smcs,"stalled transport rejects another request");
 m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),2,1,0x83,0);
 answer(expect(m,0xc2002403,0,0,0,0,0),0,0,0,1);
 answer(expect(m,0xc2002403,0,0,0,0,0),0,1,Sm8750ScmWakeOne,0);
 answer(expect(m,0x42002402,1,0x83,0,0,0),0,0,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&g_scm.wq_bad_flags==1&&
     Ace6ScmFinish(&gate,0),"a pending context behind an empty WAITQ entry is drained");done(m);
 m=gate_reset();
 answer(expect(m,0x42002801,1,9,0,0,0),-4,0,0,0);
 CHECK(!Sm8750ScmGpuInitRegs(&g_scm,9,&r)&&r.x0==-4&&Ace6ScmFinish(&gate,0),"unsupported policy remains explicit");done(m);
 m=gate_reset();
 CHECK(Sm8750ScmPasAuthAndReset(&g_scm,13,&r)==Sm8750ScmIoError&&!m->smcs&&gate.denied==1,"PAS auth denied before instruction");
 const uint64_t bad[][8]={{SM8750_SCM_GPU_INIT_REGS,1,15},{SM8750_SCM_CP_SMMU_APERTURE,4,0xffff0000},
  {SM8750_SCM_PAS_IS_SUPPORTED,1,1},{SM8750_SCM_IS_CALL_AVAIL,1,0x02000205},
  {SM8750_SCM_WAITQ_RESUME,1,0},{1,1,9},{SM8750_SCM_GPU_INIT_REGS,1,9,1}};
 for(unsigned n=0;n<sizeof bad/sizeof bad[0];++n)CHECK(!Ace6ScmAuthorize(&gate,bad[n]),"foreign call refused %u",n);
 CHECK(Ace6ScmFinish(&gate,0)&&Ace6ScmPrepareReturn(&gate)&&!Ace6ScmBegin(&gate,1,1),"return closes admission");
 memset(&gate,0,sizeof gate);CHECK(!Ace6ScmBegin(&gate,0,1)&&!Ace6ScmBegin(&gate,1,0)&&!gate.calls,"prerequisite zero SMC");
 Model extended_model;
 m=reset(&extended_model);
 const uint64_t args[4]={0x1000,0x20,0x2000,0x3000};
 answer(expect(m,0x42000c16,0x1117,args[0],args[1],args[2],args[3]),0,0,0,0);
 CHECK(Sm8750ScmCall(&g_scm,0x42000c16,0x1117,args,&r)==Sm8750ScmArgument,"ordinary call rejects extended arginfo");
 CHECK(!Sm8750ScmCallExtended(&g_scm,0x42000c16,0x1117,args,&r),"extended arguments use physical buffer in x5");done(m);
 puts("PASS: actual SCM request engine through restricted gate; x1 observation, A6 session, WAITQ resume and timeout retention; unsupported status explicit; foreign PAS/aperture/argument refusal; return closure");
}
