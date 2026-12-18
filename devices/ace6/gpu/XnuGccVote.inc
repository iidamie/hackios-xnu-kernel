/* SPDX-License-Identifier: MIT */
#include <machine/machine_routines.h>
__attribute__((weak)) volatile uint32_t sm8750_gcc_vote_owner;
enum {Ace6GccLeaseOwner=0x41364347};
static Ace6GccVoteLease ace6_gcc_lease;
static Ace6CxLease ace6_cx_lease;
static Ace6TreeLease ace6_tree_lease;
static Ace6ScmGate ace6_scm_gate;
static Ace6SmmuContextLease ace6_context_lease;
static Ace6SmmuStreamLease ace6_stream_lease;
static Ace6GmuStageLease ace6_gmu_stage;
static Ace6GmuBootLease ace6_gmu_boot;
static Ace6GxLease ace6_gx_lease;
static Ace6CpInitLease ace6_cp_init;
typedef struct {const Sm8750GpuPowerIo *io;Sm8750GpuPowerTrace *trace;} Ace6GccBinding;
static int a6gc_thread(void *p){(void)p;return !ml_at_interrupt_context()&&ml_get_interrupts_enabled();}
static int a6gc_lock(void *p)
{
    (void)p;uint32_t expected=0;
    return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner,&expected,Ace6GccLeaseOwner,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
static int a6gc_unlock(void *p)
{
    (void)p;uint32_t expected=Ace6GccLeaseOwner;
    return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner,&expected,0,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static int a6gc_read(void *p,uint32_t *out)
{
    Ace6GccBinding *b=p;b->trace->block=Sm8750GpuGcc;b->trace->offset=0x52000;b->trace->reads++;
    if(b->io->read32(b->io->cookie,Sm8750GpuGcc,0x52000,out))return -1;
    b->trace->value=*out;return 0;
}
static int a6gc_write(void *p,uint32_t value)
{
    Ace6GccBinding *b=p;b->trace->block=Sm8750GpuGcc;b->trace->offset=0x52000;b->trace->value=value;b->trace->writes++;
    return b->io->write32(b->io->cookie,Sm8750GpuGcc,0x52000,value);
}
static int a6gc_wait(void *p,unsigned us){Ace6GccBinding *b=p;return b->io->delay_us(b->io->cookie,us);}
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *,uint32_t);
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *io,Sm8750GpuPowerTrace *trace,uint32_t requested)
{
    if(!io||!trace||!io->read32||!io->write32||!io->delay_us)return Sm8750GpuPowerArgument;
    Ace6GccBinding binding={io,trace};
    const Ace6GccVoteOps ops={&binding,(uintptr_t)io,a6gc_thread,a6gc_lock,a6gc_unlock,a6gc_read,a6gc_write,a6gc_wait};
    int rc=Ace6GccVote(&ace6_gcc_lease,&ops,requested);
    if(rc==Ace6GccOk)return Sm8750GpuPowerOk;
    if(rc==Ace6GccBusy)return Sm8750GpuPowerTimeout;
    if(rc==Ace6GccArgument||rc==Ace6GccContext)return Sm8750GpuPowerArgument;
    if(rc==Ace6GccIo)return Sm8750GpuPowerIoError;
    return Sm8750GpuPowerUnexpectedState;
}
int hakios_ace6_gpu_clock_prepare_return(void);
int hakios_ace6_gpu_clock_can_return(void);
int hakios_ace6_gpu_clock_diagnostics(unsigned,char *,unsigned);
static int a6_gpu_saved_diagnostics(unsigned,char *,unsigned);
int hakios_ace6_gpu_clock_prepare_return(void)
{
    int gcc=Ace6GccPrepareReturn(&ace6_gcc_lease);
    int cx=Ace6CxPrepareReturn(&ace6_cx_lease);
    int tree=Ace6TreePrepareReturn(&ace6_tree_lease);
    int scm=Ace6ScmPrepareReturn(&ace6_scm_gate);
    int context=Ace6ContextPrepareReturn(&ace6_context_lease);
    int stream=Ace6StreamPrepareReturn(&ace6_stream_lease);
    int gmu=Ace6GmuStagePrepareReturn(&ace6_gmu_stage);
    int boot=Ace6GmuBootPrepareReturn(&ace6_gmu_boot);
    int gx=Ace6GxPrepareReturn(&ace6_gx_lease);
    int hfi=hakios_ace6_gpu_hfi_prepare_return();
    int zap=hakios_ace6_gpu_zap_prepare_return();
    int cp=hakios_ace6_gpu_cp_memory_prepare_return();
    int ci=Ace6CpInitPrepareReturn(&ace6_cp_init);
    int native_vm=hakios_ace6_gpu_native_vm_prepare_return();
    return gcc&&cx&&tree&&scm&&context&&stream&&gmu&&boot&&gx&&hfi&&zap&&cp&&ci&&native_vm&&Ace6MemWriteCanReturn(&ace6_cp_init.memwrite)&&!hakios_ace6_gpu_smmu_memory_active();
}
int hakios_ace6_gpu_clock_can_return(void){return Ace6GccCanReturn(&ace6_gcc_lease)&&Ace6CxCanReturn(&ace6_cx_lease)&&Ace6TreeCanReturn(&ace6_tree_lease)&&Ace6ScmCanReturn(&ace6_scm_gate)&&Ace6ContextCanReturn(&ace6_context_lease)&&Ace6StreamCanReturn(&ace6_stream_lease)&&Ace6GmuStageCanReturn(&ace6_gmu_stage)&&Ace6GmuBootCanReturn(&ace6_gmu_boot)&&Ace6GxCanReturn(&ace6_gx_lease)&&hakios_ace6_gpu_hfi_can_return()&&hakios_ace6_gpu_zap_can_return()&&hakios_ace6_gpu_cp_memory_can_return()&&hakios_ace6_gpu_native_vm_can_return()&&Ace6CpInitCanReturn(&ace6_cp_init)&&Ace6MemWriteCanReturn(&ace6_cp_init.memwrite)&&!hakios_ace6_gpu_smmu_memory_active();}
int hakios_ace6_gpu_clock_diagnostics(unsigned page,char *out,unsigned bytes)
{
    if(page>=4)return a6_gpu_saved_diagnostics(page,out,bytes);
    uint32_t v[7];
    if(!Ace6GccSnapshot(&ace6_gcc_lease,page,v))return 0;
    if(page==3)v[4]=__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE);
    return Ace6GccQueryFormat(page,v,out,bytes);
}
