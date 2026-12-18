/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "A830Regs.h"
/* Private Ace6 cold diagnostic. Constants are the pinned UniXNU register ABI.
 * Mode 9 additionally permits the bounded pinned HFI protocol.
 * Mode 11 adds one HFI initial vote. No OOB, direct GX rail/control write,
 * CP, sequencer or PDC programming. */
#define A6GB_REG(dw) (0x3d00000u+4u*(uint32_t)(dw))
typedef struct {uint32_t at,value;} Ace6GmuBootWord;
static const Ace6GmuBootWord Ace6GmuBootConfig[]={
 {A6GB_REG(A8XX_GMUCX_RPMH_POWER_STATE),A830_GMU_RPMH_POWER_STATE_SLUMBER},
 {A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF),A830_GMU_CX_FAL_VETO},
 {A6GB_REG(A8XX_GMUCX_CX_FAL_INTF),A830_GMU_CX_FAL_VETO},
 {A6GB_REG(A8XX_GMUCX_CM3_FW_INIT_RESULT),0},
 {A6GB_REG(A8XX_GMUCX_CM3_BOOT_CONFIG),A830_GMU_CM3_BOOT_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_HFI_QTBL_ADDR),A830_GMU_VA_HFI},
 {A6GB_REG(A8XX_GMUCX_HFI_QTBL_INFO),A830_GMU_HFI_QTBL_INFO_VALUE},
 {A6GB_REG(A8XX_GMUAO_AHB_FENCE_RANGE_0),A830_AHB_FENCE_RANGE_LINUX},
 {A6GB_REG(A8XX_GMUCX_CM3_CFG),A830_GMU_CM3_CFG_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(0)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(1)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(2)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(3)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_CX_CONFIG),A830_GBIF_CX_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_MRC_GBIF_QOS_CTRL),A830_GMU_MRC_GBIF_QOS_VALUE},
 {A6GB_REG(A8XX_GBIF_HALT),A830_GBIF_HALT_BOOT_VALUE},
 {A6GB_REG(A8XX_GMUCX_GENERAL_9),0},
 {A6GB_REG(A8XX_GMUCX_GENERAL_10),A830_GMU_CHIPID},
 {A6GB_REG(A8XX_GMUCX_GENERAL_8),A830_GMU_LOG_CFG(A830_GMU_VA_LOG,A830_GMU_LOG_BYTES)},
 {A6GB_REG(A8XX_GMUCX_SYS_BUS_CONFIG),A830_GMU_CACHE_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_ICACHE_CONFIG),A830_GMU_CACHE_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_DCACHE_CONFIG),A830_GMU_CACHE_CONFIG_VALUE}
};
enum {Ace6GmuBootConfigCount=sizeof Ace6GmuBootConfig/sizeof Ace6GmuBootConfig[0]};
typedef struct {
 uint32_t phase,step,code,stop_code,armed,offset,value,denied,quarantines,reads,writes;
 uint32_t configs,release_attempted,init_done,hfi_done,stopped,memory_armed,memory_quiesced,completed;
 uint32_t init_result,init_us,hfi_status,hfi_us,info,ao,reset,gx,halt_ack;
 uint32_t rsc_before,rsc_after,request_before,request_sleep,tcs_idle,seq_busy,polls;
 uint32_t last_offset,last_value,expected;
 uint32_t request_echo,ack_echo,request_after,ack_after,seq_after,gx_after,rscc_us,rscc_diag_valid;
 uint32_t platform_after[16],platform_valid,tcs_after_idle;
 uint32_t protocol_enabled,protocol_done;
 uint32_t cycle_enabled,cycle_phase,cycle_request_before,cycle_sleep_before;
 uint32_t cycle_first_seq,cycle_wake_ack,cycle_awake_seq,cycle_wake_status;
 uint32_t cycle_resleep_status,cycle_final_seq,cycle_final_status,cycle_reset;
 uint32_t cycle_wake_us,cycle_resleep_us,cycle_completed,cycle_denied;
 uint32_t gx_enabled,gx_attempted,gx_done,gx_stopped;
} Ace6GmuBootLease;
typedef struct {
 void *cookie;int (*cold)(void *);int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);
 int (*delay)(void *,uint32_t);int (*memory)(void *,unsigned);
} Ace6GmuBootOps;
static inline int Ace6GmuBootCanReturn(const Ace6GmuBootLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static inline int Ace6GmuBootPrepareReturn(Ace6GmuBootLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static inline int Ace6GmuBootStopped(const Ace6GmuBootLease *s)
{return s->phase==3&&s->stopped&&s->memory_quiesced&&!s->armed&&(!s->cycle_enabled||s->cycle_completed);}
static inline int Ace6GmuBootReadAllowed(uint32_t at)
{
 if(at&3)return 0;
 /* Pinned SM8750 GPUCC offsets: RSCC XO/HUB, CX request/HW/config, AHB. */
 const uint32_t clock_status[]={0x3d99004,0x3d993a8,0x3d99080,0x3d99084,0x3d99094,0x3d990bc};
 for(unsigned n=0;n<6;++n)if(at==clock_status[n])return 1;
 for(unsigned n=0;n<Ace6GmuBootConfigCount;++n)if(Ace6GmuBootConfig[n].at==at)return 1;
 const uint32_t regs[]={A8XX_GMUCX_CM3_SYSRESET,A8XX_GMUCX_CM3_FW_INIT_RESULT,A8XX_GMUCX_HFI_CTRL_STATUS,
  A8XX_GMUCX_GMU2HOST_INTR_INFO,A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS,A8XX_GMUCX_GFX_PWR_CLK_STATUS,
  A8XX_GMUAO_RSCC_CONTROL_REQ,A8XX_GMUAO_RSCC_CONTROL_ACK,A8XX_GBIF_HALT_ACK};
 for(unsigned n=0;n<sizeof regs/sizeof regs[0];++n)if(at==A6GB_REG(regs[n]))return 1;
 if(at==0x3d68024||at==0x3d50010||at==0x3d50404)return 1;
 for(unsigned n=0;n<10;++n)if(at==0x3d50000u+4*A8XX_RSCC_TCS_DRV0_STATUS(n))return 1;return 0;
}
static inline int Ace6GmuBootWriteAllowed(const Ace6GmuBootLease *s,uint32_t at,uint32_t value)
{
 if((s->phase!=1&&s->phase!=3)||!s->armed||at!=s->offset||value!=s->value)return 0;
 if(s->step==10)for(unsigned n=0;n<Ace6GmuBootConfigCount;++n)
  if(at==Ace6GmuBootConfig[n].at&&value==Ace6GmuBootConfig[n].value)return 1;
 if(at==A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))
  return (value==1&&(s->step==1||s->step==43))||(value==0&&s->step==20&&s->memory_armed&&s->configs==Ace6GmuBootConfigCount);
 if(s->step==2||s->step==40){
  if(value==UINT32_MAX&&(at==A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_MASK)||at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_MASK)||
   at==A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_CLR)||at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_CLR)))return 1;
 }
 if(s->step==41)return (at==A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF)&&value==1)||(at==A6GB_REG(A8XX_GMUCX_PWR_COL_KEEPALIVE)&&value==0);
 if(s->step==42)return (at==A6GB_REG(A8XX_GMUAO_AHB_FENCE_CTRL)&&value==0)||(at==A6GB_REG(A8XX_GMUAO_AHB_FENCE_STATUS_CLR)&&value==7);
 if(at==A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ)){
  if(s->step==5)return value==(s->request_before|2u)||value==s->request_before;
  if(s->step==46)return value==(s->request_sleep|1u)||value==s->request_sleep;
  if(s->cycle_enabled&&s->step==48)return value==(s->cycle_request_before|2u)||value==s->cycle_request_before;
  if(s->cycle_enabled&&s->step==49)return value==(s->cycle_sleep_before|1u)||value==s->cycle_sleep_before;
 }
 if(s->step==25&&at==A6GB_REG(A8XX_GMUCX_HFI_CTRL_INIT)&&value==1)return 1;
 if(s->protocol_enabled&&s->step==26)return (at==A6GB_REG(A8XX_GMUCX_HOST2GMU_INTR_SET)&&value==1)||(at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_CLR)&&!(value&~5u));
 if(at==A6GB_REG(A8XX_GBIF_HALT))return (s->step==44&&value==2)||(s->step==60&&value==0&&s->stopped)||
  (s->gx_enabled&&s->step==52&&value==0);
 return 0;
}
static inline int Ace6GmuBootRead(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t *v)
{s->last_offset=at;if(!Ace6GmuBootReadAllowed(at)){s->denied++;return -1;}s->reads++;int rc=o->read(o->cookie,at,v);s->last_value=*v;return rc;}
static inline int Ace6GmuBootPut(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t v)
{s->offset=at;s->value=v;s->armed=1;s->last_offset=at;s->expected=v;int rc=-1;
 if(!Ace6GmuBootWriteAllowed(s,at,v))s->denied++;else{s->writes++;rc=o->write(o->cookie,at,v);}s->armed=0;return rc;}
static inline int Ace6GmuBootPoll(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t timeout,uint32_t *v)
{
 uint64_t start=o->now(o->cookie);for(unsigned n=0;n<10002;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,at,v)||*v==UINT32_MAX)return 1;if((*v&mask)==want)return 0;
  if(o->now(o->cookie)-start>=timeout||o->delay(o->cookie,100))return 2;
 }return 2;
}
static inline int Ace6GmuBootInterruptMask(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{const uint32_t dw[]={A8XX_GMUAO_AO_HOST_INTERRUPT_MASK,A8XX_GMUCX_GMU2HOST_INTR_MASK,A8XX_GMUAO_AO_HOST_INTERRUPT_CLR,A8XX_GMUCX_GMU2HOST_INTR_CLR};
 for(unsigned n=0;n<4;++n)if(Ace6GmuBootPut(o,s,A6GB_REG(dw[n]),UINT32_MAX))return 1;return 0;}
static inline int Ace6GmuBootTcsIdle(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 s->tcs_idle=0;for(unsigned n=0;n<10;++n){uint32_t v=0;
  if(Ace6GmuBootPoll(o,s,0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(n),1,1,2000,&v))return 1;s->tcs_idle|=1u<<n;
 }return 0;
}
/* Telemetry only: failed observations never change a handshake or cleanup gate. */
static inline void Ace6GmuBootObserve(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t *out,uint32_t bit)
{*out=UINT32_MAX;if(!Ace6GmuBootRead(o,s,at,out)&&*out!=UINT32_MAX)s->rscc_diag_valid|=bit;}
static inline void Ace6GmuBootRsccFailure(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 const uint32_t at=s->last_offset,value=s->last_value;
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_after,4);
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),&s->ack_after,8);
 Ace6GmuBootObserve(o,s,0x3d50404,&s->seq_after,16);
 Ace6GmuBootObserve(o,s,0x3d68024,&s->gx_after,32);
 s->platform_valid=s->tcs_after_idle=0;
 for(unsigned n=0;n<16;++n){
  const uint32_t clock_status[]={0x3d99004,0x3d993a8,0x3d99080,0x3d99084,0x3d99094,0x3d990bc};
  const uint32_t addr=n<10?0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(n):clock_status[n-10];
  uint32_t valid=0;s->platform_after[n]=UINT32_MAX;
  if(!Ace6GmuBootRead(o,s,addr,&s->platform_after[n])&&s->platform_after[n]!=UINT32_MAX)valid=1;
  if(valid){s->platform_valid|=1u<<n;if(n<10&&(s->platform_after[n]&1))s->tcs_after_idle|=1u<<n;}
 }
 s->last_offset=at;s->last_value=value;
}
/* State-specific RSCC audit. The pinned MIT A830Gmu::wakeRscc waits for
 * SEQ_BUSY=0 on wake; rsccSleep waits for SLEEP_DONE, not SEQ_BUSY=0.
 * CM3 remains reset throughout this additional sleep/wake/sleep cycle. */
static inline int Ace6GmuBootRsccCycle(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!s->cycle_enabled||s->cycle_phase)return 1;s->cycle_phase=1;s->step=48;
 if(Ace6GmuBootRead(o,s,0x3d50404,&s->cycle_first_seq)||s->cycle_first_seq==UINT32_MAX||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->cycle_request_before)||(s->cycle_request_before&3u))return 1;
 {const uint64_t begin=o->now(o->cookie);
  if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_request_before|2u))return 1;
  const int ack=Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),2,2,100000,&s->cycle_wake_ack);
  s->cycle_wake_us=(uint32_t)(o->now(o->cookie)-begin);if(ack)return 1;s->cycle_phase=2;
  const int idle=Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&s->cycle_awake_seq);
  s->cycle_wake_us=(uint32_t)(o->now(o->cookie)-begin);if(idle)return 1;
 }
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_request_before)||
  Ace6GmuBootRead(o,s,0x3d50010,&s->cycle_wake_status)||s->cycle_wake_status==UINT32_MAX)return 1;
 s->cycle_phase=3;s->step=49;
 if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->cycle_sleep_before)||(s->cycle_sleep_before&3u))return 1;
 {const uint64_t begin=o->now(o->cookie);
  if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_sleep_before|1u))return 1;
  const int sleep=Ace6GmuBootPoll(o,s,0x3d50010,0x10000,0x10000,100000,&s->cycle_resleep_status);
  s->cycle_resleep_us=(uint32_t)(o->now(o->cookie)-begin);if(sleep)return 1;
 }
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_sleep_before))return 1;
 s->cycle_phase=4;return 0;
}
static inline int Ace6GmuBootStop(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 int rc=1;s->step=40;if(Ace6GmuBootInterruptMask(o,s))goto bad;
 s->step=41;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF),1)||Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_PWR_COL_KEEPALIVE),0))goto bad;
 s->step=42;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_AHB_FENCE_STATUS_CLR),7)||Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_AHB_FENCE_CTRL),0))goto bad;
 s->step=43;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),1)||Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->reset)||s->reset!=1)goto bad;
 if(s->gx_attempted){s->step=51;if(o->memory(o->cookie,5))goto bad;s->gx_stopped=1;}
 s->step=45;if(Ace6GmuBootTcsIdle(o,s))goto bad;
 s->step=46;if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_sleep)||s->request_sleep&3u)goto bad;
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_sleep|1u))goto bad;
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_echo,1);
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),&s->ack_echo,2);
 {const uint64_t start=o->now(o->cookie);const int poll=Ace6GmuBootPoll(o,s,0x3d50010,0x10000,0x10000,100000,&s->rsc_after);
  s->rscc_us=(uint32_t)(o->now(o->cookie)-start);if(poll)goto bad;}
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_sleep))goto bad;
 if(s->cycle_enabled&&Ace6GmuBootRsccCycle(o,s))goto bad;
 /* Keep the fabric available for the sleep transaction. The normal slumber
  * path halts GBIF only after RSCC sleep; every quiescence gate remains. */
 s->step=44;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GBIF_HALT),2)||Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GBIF_HALT_ACK),2,2,100000,&s->halt_ack))goto bad;
 s->step=47;
 if(s->cycle_enabled){
  if(s->cycle_phase!=4||Ace6GmuBootRead(o,s,0x3d50404,&s->cycle_final_seq)||s->cycle_final_seq==UINT32_MAX||
   Ace6GmuBootRead(o,s,0x3d50010,&s->cycle_final_status)||s->cycle_final_status==UINT32_MAX||!(s->cycle_final_status&0x10000)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1)goto bad;
  s->seq_busy=s->cycle_final_seq;
 }else if(Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&s->seq_busy))goto bad;
 if(Ace6GmuBootTcsIdle(o,s)||
  Ace6GmuBootRead(o,s,0x3d68024,&s->gx)||s->gx==UINT32_MAX||(s->gx&0x80000000u))goto bad;
 if(s->cycle_enabled){s->cycle_phase=5;s->cycle_completed=1;}
 if(s->memory_armed&&o->memory(o->cookie,2))goto bad;s->memory_quiesced=1;s->stopped=1;
 s->step=50;s->stop_code=0;__atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);return 0;
bad:if(s->step==46)Ace6GmuBootRsccFailure(o,s);s->stop_code=rc;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return rc;
}
static inline int Ace6GmuBootRun(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!o||!s||!o->cold||!o->read||!o->write||!o->now||!o->delay||!o->memory)return -1;
 if(s->cycle_enabled&&!s->protocol_enabled){s->cycle_denied++;return -1;}
 if(s->gx_enabled&&(!s->protocol_enabled||!s->cycle_enabled))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 if(o->cold(o->cookie)!=1){s->code=1;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return -1;}
 s->step=1;int rc=1;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),1))goto failed;
 s->step=2;if(Ace6GmuBootInterruptMask(o,s))goto failed;
 s->step=3;if(Ace6GmuBootRead(o,s,0x3d50010,&s->rsc_before))goto failed;
 if(s->rsc_before&0x10000){s->step=5;uint32_t v=0;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_before)||(s->request_before&3u)||
   Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_before|2u)||
   Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),2,2,100000,&v)||
   Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&v)||
   Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_before))goto failed;
 }
 s->step=6;s->memory_armed=1;if(o->memory(o->cookie,1))goto failed;
 s->step=10;for(unsigned n=0;n<Ace6GmuBootConfigCount;++n){
  if(Ace6GmuBootPut(o,s,Ace6GmuBootConfig[n].at,Ace6GmuBootConfig[n].value))goto failed;s->configs++;
 }
 s->step=20;s->release_attempted=1;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),0))goto failed;
 {uint64_t start=o->now(o->cookie);for(unsigned n=0;;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_FW_INIT_RESULT),&s->init_result)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->info)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS),&s->ao))goto failed;
  s->init_us=(uint32_t)(o->now(o->cookie)-start);
  if((s->init_result&0xe00)||(s->info&0x8000)||(s->ao&1))goto failed;
  if((s->init_result&0x1ff)==0x100){s->init_done=1;break;}
  if(s->init_us>=100000||n>=1002||o->delay(o->cookie,100))goto failed;
 }}
 s->step=25;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_HFI_CTRL_INIT),1))goto failed;
 {uint64_t start=o->now(o->cookie);for(unsigned n=0;;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_HFI_CTRL_STATUS),&s->hfi_status)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->info)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS),&s->ao))goto failed;
  s->hfi_us=(uint32_t)(o->now(o->cookie)-start);if((s->info&0x8000)||(s->ao&1))goto failed;
  if(s->hfi_status&1){s->hfi_done=1;break;}if(s->hfi_us>=500000||n>=5002||o->delay(o->cookie,100))goto failed;
 }}
 if(s->protocol_enabled){s->step=26;if(o->memory(o->cookie,3))goto failed;s->protocol_done=1;}
 if(s->gx_enabled){s->step=27;s->gx_attempted=1;if(o->memory(o->cookie,4))goto failed;s->gx_done=1;}
 s->code=0;return Ace6GmuBootStop(o,s);
failed:s->code=rc;(void)Ace6GmuBootStop(o,s);return -1;
}
static inline int Ace6GmuBootFinish(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!Ace6GmuBootStopped(s))return -1;s->step=60;
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GBIF_HALT),0)){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
 s->completed=1;return 0; /* caller closes maps before publishing phase zero */
}
