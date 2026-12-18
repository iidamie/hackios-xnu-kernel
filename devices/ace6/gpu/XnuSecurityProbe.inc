/* SPDX-License-Identifier: MIT */
#include <kern/locks.h>
#include <kern/sched_prim.h>
static LCK_GRP_DECLARE(a6sec_group,"ace6-gpu-scm");
static LCK_MTX_DECLARE(a6sec_lock,&a6sec_group);
static Sm8750Scm a6sec_scm;
static Sm8750SmcResult a6sec_info,a6sec_pas,a6sec_init;
static uint32_t a6sec_queues,a6sec_intid,a6sec_available,a6sec_pass,a6sec_finished;
static unsigned a6sec_depth,a6sec_init_completed,a6sec_supported;
static Ace6IoWindow a6sec_smmu;
static Ace6SmmuReadReport a6sec_survey;
static unsigned a6sec_smmu_denied;
static int a6sec_smc(void *p,uint64_t regs[8])
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_depth||!Ace6ScmAuthorize(&ace6_scm_gate,regs))return -1;
 __asm__ volatile("dsb sy":::"memory");
 int rc=Sm8750ScmSmcInstruction(NULL,regs);
 __asm__ volatile("dsb sy":::"memory");
 if(!rc)Ace6ScmObserve(&ace6_scm_gate,regs);
 return rc;
}
static uint64_t a6sec_now(void *p){(void)p;uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
static void a6sec_sleep(void *p,uint32_t us)
{
 (void)p;assert_wait_timeout((event_t)&a6sec_scm,THREAD_UNINT,us,NSEC_PER_USEC);thread_block(THREAD_CONTINUE_NULL);
}
static void a6sec_take(void *p){(void)p;lck_mtx_lock(&a6sec_lock);a6sec_depth++;}
static void a6sec_drop(void *p){(void)p;a6sec_depth--;lck_mtx_unlock(&a6sec_lock);}
/* Poll WAITQ for this isolated profile. No handler races another SCM client.
 * ADSP boot/auth profiles are required off and the GPU gate has one owner. */
static const Sm8750ScmOps a6sec_ops={NULL,a6sec_smc,a6sec_now,a6sec_sleep,a6sec_take,a6sec_drop,NULL,NULL};
static int a6sec_smmu_read(void *p,uint32_t off,uint32_t *out)
{
 (void)p;
 if(!out||!a6sec_smmu.active||!Ace6SmmuReadAllowed(&a6sec_survey,off)||off>=0x40000){a6sec_smmu_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 /* Keep a general register destination for the emulated MMIO space. */
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*out) : "r"(a6sec_smmu.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int ace6_gpu_security_work(void)
{
 uint32_t adsp=0,metadata=0,auth=0,main=0;
 PE_parse_boot_argn("ace6_adsp_observe",&adsp,sizeof adsp);
 PE_parse_boot_argn("ace6_adsp_metadata",&metadata,sizeof metadata);
 PE_parse_boot_argn("ace6_adsp_dtb_auth",&auth,sizeof auth);
 PE_parse_boot_argn("ace6_adsp_main",&main,sizeof main);
 if(adsp||metadata||auth||main||!Ace6ScmBegin(&ace6_scm_gate,ace6_tree_lease.on_status==0&&ace6_tree_lease.phase==1,a6gc_thread(NULL))){
  hakios_tl("ACE6 GPU SECURITY BLOCKED; isolated SCM ownership or clocks unavailable.\n");return 0;
 }
 Sm8750ScmInit(&a6sec_scm,&a6sec_ops);
 /* Fast info is still serialized by the outer owner; the transport checks it. */
 a6sec_take(NULL);
 const Sm8750ScmStatus info=Sm8750ScmWaitqInfo(&a6sec_scm,&a6sec_queues,&a6sec_intid,&a6sec_info);
 a6sec_drop(NULL);
 const Sm8750ScmStatus probe=Sm8750ScmProbeGpu(&a6sec_scm,&a6sec_available);
 int supported=0;
 const Sm8750ScmStatus pas=Sm8750ScmPasIsSupported(&a6sec_scm,13,&supported,&a6sec_pas);
 a6sec_supported=(unsigned)supported;
 Sm8750ScmStatus init=Sm8750ScmArgument;
 /* Availability is an observation. The documented GPU_INIT_REGS policy
  * also accepts unsupported; only an unfinished session blocks a new call. */
 if(!ace6_scm_gate.pending_wait&&!ace6_scm_gate.interrupted)
  init=Sm8750ScmGpuInitRegs(&a6sec_scm,9,&a6sec_init);
 a6sec_init_completed=!init;
 const int retain=ace6_scm_gate.pending_wait||ace6_scm_gate.interrupted||
  (ace6_scm_gate.init_issued&&(init==Sm8750ScmTimeout||init==Sm8750ScmWaitqError||init==Sm8750ScmIoError));
 a6sec_finished=Ace6ScmFinish(&ace6_scm_gate,retain);
 int survey=Ace6SmmuReadArgument;
 if(a6sec_init_completed&&a6sec_finished&&Ace6IoWindowOpen(&a6sec_smmu,&a6gc_map_ops,0x3da0000,0x40000,PAGE_SIZE)){
  const Ace6SmmuReadOps io={NULL,0x40000,a6sec_smmu_read};
  survey=Ace6SmmuReadRun(&io,&a6sec_survey);
  (void)Ace6IoWindowClose(&a6sec_smmu,&a6gc_map_ops,a6sec_smmu.address,0x40000);
 }
 a6sec_pass=a6sec_init_completed&&a6sec_finished&&!survey&&!ace6_scm_gate.denied&&
  !a6sec_smmu_denied&&!a6sec_smmu.active&&!a6sec_smmu.errors&&
  a6sec_survey.groups_read==a6sec_survey.groups&&a6sec_survey.banks_read==a6sec_survey.banks;
 hakios_tl("ace6-gpu-sec: info=%u queues=%u intid=%u probe=%u available=%x pas=%u supported=%u\n",info,a6sec_queues,a6sec_intid,probe,a6sec_available,pas,a6sec_supported);
 hakios_tl("ace6-gpu-sec: GPU_INIT_REGS request=9 status=%u x0=%lld x1=%llx calls=%u interrupted=%u waitq=%u busy=%u elapsed-us=%u\n",init,(long long)a6sec_init.x0,(unsigned long long)a6sec_init.x1,a6sec_init.calls,a6sec_init.interrupted,a6sec_init.waitq,a6sec_init.busy,a6sec_init.elapsed_us);
 hakios_tl("ace6-gpu-sec: gate-phase=%u calls=%u denied=%u pending=%u interrupted=%u finished=%u scm-polls=%u\n",__atomic_load_n(&ace6_scm_gate.phase,__ATOMIC_ACQUIRE),ace6_scm_gate.calls,ace6_scm_gate.denied,ace6_scm_gate.pending_wait,ace6_scm_gate.interrupted,a6sec_finished,a6sec_scm.polls);
 const Ace6SmmuReadReport *r=&a6sec_survey;
 hakios_tl("ace6-gpu-smmu: code=%d IDR0=%x IDR1=%x IDR2=%x SCR0=%x SACR=%x GFSR=%x\n",survey,r->idr0,r->idr1,r->idr2,r->scr0,r->sacr,r->gfsr);
 hakios_tl("ace6-gpu-smmu: groups=%u scanned=%u banks=%u captured=%u global-pages=%u output-bits=%u valid=%u SID0=%u SID1=%u SID5=%u CB0=%u CB2=%u\n",r->groups,r->groups_read,r->banks,r->banks_read,r->global_pages,r->output_bits,r->valid_streams,r->sid_matches[0],r->sid_matches[1],r->sid_matches[2],r->bank_matches[0],r->bank_matches[1]);
 for(unsigned n=0;n<r->groups_read;++n)hakios_tl("ace6-gpu-smmu: STREAM slot=%u SMR=%x S2CR=%x\n",n,r->smr[n],r->s2cr[n]);
 for(unsigned n=0;n<r->banks_read;++n){const Ace6SmmuBankRead *b=&r->cb[n];
  hakios_tl("ace6-gpu-smmu: CB=%u SCTLR=%x ACTLR=%x TCR2=%x TTBR0=%x:%x TTBR1=%x:%x TCR=%x MAIR=%x:%x FSR=%x CBAR=%x CBA2R=%x\n",n,b->words[0],b->words[1],b->words[2],b->words[4],b->words[3],b->words[6],b->words[5],b->words[7],b->words[9],b->words[8],b->words[10],b->cbar,b->cba2r);
 }
 hakios_tl("ace6-gpu-smmu: reads=%u denied=%u maps=%u releases=%u active=%u errors=%u register-writes=0 last=%x\n",r->reads,a6sec_smmu_denied,a6sec_smmu.maps,a6sec_smmu.releases,a6sec_smmu.active,a6sec_smmu.errors,r->last_offset);
 hakios_tl("ACE6 GPU SECURITY %s; SCM completed and SMMU observed; no context writes or GPU submission.\n",a6sec_pass?"PASS":"BLOCKED");
 return a6sec_finished&&!a6sec_smmu.active;
}
