/* SPDX-License-Identifier: MIT */
#include <kern/thread.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
extern lck_mtx_t hakios_rsc_lock;
extern kern_return_t thread_terminate(thread_t);
extern void hakios_tl(const char *,...) __printflike(1,2);
extern void hakios_ace6_gpu_inputs_schedule_return(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void);
extern int hakios_ace6_gpu_rpmh_background_begin(void);
extern void hakios_ace6_gpu_rpmh_background_end(void);
static uint32_t ace6_rpmh_worker_stage,ace6_rpmh_worker_release;
static Ace6RpmhRam ace6_rpmh_ram;
static void ace6_rpmh_sleep(unsigned ms)
{
    assert_wait_timeout((event_t)&ace6_rpmh_worker_stage,THREAD_UNINT,ms,NSEC_PER_MSEC);
    thread_block(THREAD_CONTINUE_NULL);
}
static void ace6_rpmh_holder(void *p,wait_result_t r)
{
    (void)p;(void)r;
    lck_mtx_lock(&hakios_rsc_lock);
    __atomic_store_n(&ace6_rpmh_worker_stage,1,__ATOMIC_RELEASE);
    for(unsigned n=0;n<1000&&!__atomic_load_n(&ace6_rpmh_worker_release,__ATOMIC_ACQUIRE);++n)ace6_rpmh_sleep(1);
    lck_mtx_unlock(&hakios_rsc_lock);
    hakios_ace6_gpu_rpmh_background_end();
    __atomic_store_n(&ace6_rpmh_worker_stage,2,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
static int ace6_rpmh_owned(void *p)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);return 1;
}
void hakios_ace6_gpu_rpmh_init(void);
void hakios_ace6_gpu_rpmh_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_rpmh",&enabled,sizeof enabled);
    if(enabled==2){ace6_gpu_host_rail_probe();return;}
    if(enabled!=1)return;
    const Sm8750RpmhCmd cmd={0x5000c,0x60000001};
    Sm8750RpmhResult result;Ace6RpmhRamInit(&ace6_rpmh_ram,3,8);ace6_rpmh_ram.lock_owned=ace6_rpmh_owned;
    const Sm8750RpmhIo io={&ace6_rpmh_ram,Ace6RpmhRamRead,Ace6RpmhRamWrite,Ace6RpmhRamDelay};
    thread_t worker;bool launched=false;
    if(hakios_ace6_gpu_rpmh_background_begin()) {
        if(kernel_thread_start(ace6_rpmh_holder,NULL,&worker)==KERN_SUCCESS){launched=true;thread_deallocate(worker);}
        else hakios_ace6_gpu_rpmh_background_end();
    }
    for(unsigned n=0;launched&&n<1000&&!__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE);++n)ace6_rpmh_sleep(1);
    const bool held=__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE)==1;
    int busy=Sm8750RpmhBusy;
    if(held)busy=Sm8750RpmhWriteActive(&io,&cmd,1,1,&result);
    bool blocked=held&&busy==Sm8750RpmhBusy&&!ace6_rpmh_ram.reads&&!ace6_rpmh_ram.writes;
    __atomic_store_n(&ace6_rpmh_worker_release,1,__ATOMIC_RELEASE);
    for(unsigned n=0;launched&&n<1000&&__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE)!=2;++n)ace6_rpmh_sleep(1);
    const bool drained=hakios_ace6_gpu_rpmh_can_return();
    int status=Sm8750RpmhBusy;
    Sm8750RpmhRequest request={0};request.cmd[0]=cmd;request.count=1;request.wait_mask=1;
    if(blocked&&drained)status=Sm8750RpmhSend(&io,&request,&result);
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    const bool restored=Ace6RpmhRamRestored(&ace6_rpmh_ram,8);
    const bool pass=launched&&blocked&&drained&&!status&&restored&&s->locks==1&&s->busy==1&&s->transactions==1&&s->restores==1&&!s->quarantines&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-rpmh: common-held=%u busy=%d zero-io=%u worker=%u background=%u\n",held,busy,blocked,
              __atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE),__atomic_load_n(&s->background,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-rpmh: send=%d phase=%u locks=%u busy=%u transactions=%u restores=%u quarantines=%u\n",
              status,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->locks,s->busy,s->transactions,s->restores,s->quarantines);
    hakios_tl("ace6-gpu-rpmh: RAM reads=%u writes=%u triggers=%u assertions=%u bad=%u restored=%u can-return=%u\n",
              ace6_rpmh_ram.reads,ace6_rpmh_ram.writes,ace6_rpmh_ram.triggers,ace6_rpmh_ram.assertions,ace6_rpmh_ram.bad,restored,hakios_ace6_gpu_rpmh_can_return());
    hakios_tl("ACE6 GPU RPMH BRIDGE %s; common mutex and RAM model only, no hardware vote issued.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
