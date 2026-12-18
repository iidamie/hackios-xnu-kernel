/* SPDX-License-Identifier: MIT */
static Ace6RpmhBridge ace6_rpmh_bridge;
#ifndef ACE6_GPU_RPMH_HOST
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <machine/machine_routines.h>
extern lck_mtx_t hakios_rsc_lock;
static int ace6_rpmh_thread(void *p){(void)p;return !ml_at_interrupt_context()&&ml_get_interrupts_enabled();}
static int ace6_rpmh_try(void *p){(void)p;return lck_mtx_try_lock(&hakios_rsc_lock);}
static void ace6_rpmh_unlock(void *p){(void)p;lck_mtx_unlock(&hakios_rsc_lock);}
static void ace6_rpmh_wait(void *p,unsigned us){
    (void)p;assert_wait_timeout((event_t)&ace6_rpmh_bridge,THREAD_UNINT,us,NSEC_PER_USEC);thread_block(THREAD_CONTINUE_NULL);
}
static const Ace6RpmhLockOps ace6_rpmh_ops={NULL,ace6_rpmh_thread,ace6_rpmh_try,ace6_rpmh_unlock,ace6_rpmh_wait};
#else
extern const Ace6RpmhLockOps ace6_rpmh_ops;
#endif
int Sm8750RpmhWriteActive(const Sm8750RpmhIo *io,const Sm8750RpmhCmd *cmd,unsigned n,uint32_t wait,Sm8750RpmhResult *out)
{
    return Ace6RpmhRun(&ace6_rpmh_bridge,&ace6_rpmh_ops,ace6_rpmh_raw_write,io,cmd,n,wait,out);
}
int hakios_ace6_gpu_rpmh_prepare_return(void);
int hakios_ace6_gpu_rpmh_can_return(void);
const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void);
int hakios_ace6_gpu_rpmh_background_begin(void);
void hakios_ace6_gpu_rpmh_background_end(void);
int hakios_ace6_gpu_rpmh_prepare_return(void){return Ace6RpmhPrepareReturn(&ace6_rpmh_bridge);}
int hakios_ace6_gpu_rpmh_can_return(void){return Ace6RpmhCanReturn(&ace6_rpmh_bridge);}
const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void){return &ace6_rpmh_bridge;}
int hakios_ace6_gpu_rpmh_background_begin(void){return Ace6RpmhBackgroundBegin(&ace6_rpmh_bridge);}
void hakios_ace6_gpu_rpmh_background_end(void){Ace6RpmhBackgroundEnd(&ace6_rpmh_bridge);}
