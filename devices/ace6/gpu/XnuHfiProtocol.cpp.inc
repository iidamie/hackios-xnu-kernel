/* SPDX-License-Identifier: MIT */
#include "HfiProtocol.h"
static A830Hfi a6hfi;
static Ace6HfiOps a6h_ops;
static Ace6HfiReport a6h_report;
extern "C" int hakios_ace6_gpu_hfi_initial_vote_enable(void)
{if(__atomic_load_n(&a6h_report.phase,__ATOMIC_ACQUIRE)!=0)return -1;a6h_report.vote_enabled=1;return 0;}
extern "C" const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void){return &a6h_report;}
extern "C" int hakios_ace6_gpu_hfi_can_return(void)
{const uint32_t p=__atomic_load_n(&a6h_report.phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!a6h_report.locks;}
extern "C" int hakios_ace6_gpu_hfi_prepare_return(void)
{uint32_t p=0;return (__atomic_compare_exchange_n(&a6h_report.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!a6h_report.locks;}
static uint32_t a6h_read(void *,uint32_t dw)
{
 uint32_t v=UINT32_MAX;if(a6h_report.io_failed)return v;
 if(a6h_ops.read(a6h_ops.cookie,0x3d00000u+4*dw,&v))a6h_report.io_failed=1;return v;
}
static void a6h_write(void *,uint32_t dw,uint32_t v)
{if(!a6h_report.io_failed&&a6h_ops.write(a6h_ops.cookie,0x3d00000u+4*dw,v))a6h_report.io_failed=1;}
static void a6h_sleep(void *,uint32_t us){if(a6h_ops.delay(a6h_ops.cookie,us))a6h_report.io_failed=1;}
static uint64_t a6h_now(void *){return a6h_ops.now(a6h_ops.cookie);}
/* This private object has exactly one owning diagnostic thread. These hooks
 * assert its non-reentrant discipline; they are not a shared-driver mutex. */
static void a6h_lock(void *){if(a6h_report.locks++)a6h_report.io_failed=1;}
static void a6h_unlock(void *){if(a6h_report.locks!=1)a6h_report.io_failed=1;else --a6h_report.locks;}
static bool a6h_faulted(void *){return a6h_report.io_failed!=0;}
extern "C" int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *o)
{
 if(!o||!o->read||!o->write||!o->now||!o->delay||!hakios_ace6_gpu_hfi_tables())return -1;
 uint32_t phase=0;if(!__atomic_compare_exchange_n(&a6h_report.phase,&phase,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 a6h_ops=*o;A830HfiIo io={nullptr,a6h_read,a6h_write,a6h_sleep,a6h_now,a6h_lock,a6h_unlock,a6h_faulted};a6hfi.setIo(io);return 0;
}
extern "C" int hakios_ace6_gpu_hfi_initialize(void *shared,uint32_t version)
{
 if(version!=0x20070001||a6h_report.phase!=1||!shared||((uintptr_t)shared&3))return -1;
 const IOReturn rc=a6hfi.init(static_cast<volatile uint32_t *>(shared),0x60008000,A830HfiLayoutLinux);
 a6h_report.rc=(uint32_t)rc;return rc? -1:0;
}
extern "C" int hakios_ace6_gpu_hfi_run(void)
{
 if(a6h_report.phase!=1)return -1;
 const auto *tables=static_cast<const A830VoteTables *>(hakios_ace6_gpu_hfi_tables());if(!tables)return -1;
 /* Modes 9/10 keep five ACKs. Mode 11 adds exactly one initial vote through
  * the unchanged pinned start() body; its indices come from the board table.
  * No OOB, direct GX rail/control write, CP command or publication occurs. */
 uint8_t level=A830HfiNoVote,bus=A830HfiNoVote;
 if(a6h_report.vote_enabled){
  level=tables->initial;
  if(tables->gx_count<2||tables->gx_count>A830VotesMaxGx||!tables->levels||tables->levels>Adreno830LevelMax||
     tables->ddr_levels<2||tables->ddr_levels>A830VotesMaxDdr||!level||level>=tables->gx_count||level>tables->levels||!tables->gx[level].khz||
     tables->gx[level].khz!=tables->level[level-1].khz||!tables->level[level-1].bus||
     tables->level[level-1].bus>=tables->ddr_levels){a6h_report.rc=(uint32_t)kIOReturnBadArgument;__atomic_store_n(&a6h_report.phase,4,__ATOMIC_RELEASE);return -1;}
  bus=tables->level[level-1].bus;a6h_report.vote_level=level;a6h_report.vote_bus=bus;
  a6h_report.vote_khz=tables->gx[level].khz;a6h_report.gx_vote=tables->gx[level].vote;a6h_report.dep_vote=tables->gx[level].dep;
 }
 const A830HfiStartOptions options={0,level,bus,0,0x20070001};
 const IOReturn rc=a6hfi.start(*tables,options);const auto &s=a6hfi.stats();const auto &f=a6hfi.failure();
 a6h_report.rc=(uint32_t)rc;a6h_report.sent=s.sent;a6h_report.raw_acks=s.acks;a6h_report.stale_acks=s.stale_acks;
 a6h_report.acks=s.acks>=s.stale_acks?s.acks-s.stale_acks:0;a6h_report.timeouts=s.timeouts;
 a6h_report.votes=s.votes;a6h_report.vote_header=a6hfi.header(A830HfiM9Vote);
 a6h_report.step=f.step;a6h_report.reason=f.reason;a6h_report.hdr=f.hdr;a6h_report.value=f.value;a6h_report.expected=f.expect;
 for(unsigned n=0;n<10;++n)a6h_report.status[n]=a6hfi.status(n);
 const unsigned messages[]={1,2,5,6,8};bool matched=true;for(unsigned n=0;n<5;++n)if(a6h_report.status[messages[n]])matched=false;
 const unsigned expected=a6h_report.vote_enabled?6:5;
 if(a6h_report.vote_enabled&&a6h_report.status[A830HfiM9Vote])matched=false;
 if(rc||a6h_report.io_failed||s.sent!=expected||a6h_report.acks!=expected||s.votes!=(a6h_report.vote_enabled?1u:0u)||!matched){__atomic_store_n(&a6h_report.phase,4,__ATOMIC_RELEASE);return -1;}
 __atomic_store_n(&a6h_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" void hakios_ace6_gpu_hfi_stop(void)
{if(a6h_report.phase==0)return;a6hfi.stop();__atomic_store_n(&a6h_report.phase,2,__ATOMIC_RELEASE);}
