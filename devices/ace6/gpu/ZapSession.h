/* SPDX-License-Identifier: MIT */
#pragma once
#include "ZapMetadata.h"
#include "ZapPasGate.h"
#include "ZapService.h"
/* Bounded, one-shot PAS13 diagnostic. Region callbacks must map only the
 * board-validated reserved range as WC, keep its descriptor while active,
 * and unmap immediately after AUTH (including failed AUTH). No region or
 * metadata access follows handoff until TZ explicitly permits retirement.
 * SCM callbacks hold the isolated outer lock and call authorize/observe.
 * Authentication may remain resident across a caller-owned CP secure exit.
 * That profile refuses SHUTDOWN until the caller supplies a CP stop proof.
 * No CP register, command buffer, aperture grant or memory assignment exists.
 */
struct Ace6ZapRegionOps {
 void *cookie;
 IOReturn (*map)(void *,uint64_t,uint64_t,volatile uint8_t **);
 int (*unmap)(void *);
 void (*barrier)(void *);
};
template <typename Metadata>
class Ace6ZapSessionWithMetadata final {
 Metadata metadata_;
 Ace6ZapPasGate gate_{};
 Ace6ZapSessionReport report_{};
 void snapshot(){
  report_.metadata_phase=metadata_.phase();report_.gate_stage=gate_.stage;report_.gate_phase=gate_.transport.phase;
  report_.attempted=gate_.attempted;report_.completed=gate_.completed;report_.denied=gate_.transport.denied;
 }
 int failed(int code,bool handed){
  report_.code=(uint32_t)code;
  uint32_t phase=4;
  if(handed)(void)metadata_.failedPas();
  else if(metadata_.phase()==1){if(!metadata_.cancel())phase=2;}
  else phase=metadata_.canReturn()?2:4;
  snapshot();__atomic_store_n(&report_.phase,phase,__ATOMIC_RELEASE);return -1;
 }
 void account(const Sm8750SmcResult &r,unsigned n){
  report_.calls+=r.calls;report_.waitq+=r.waitq;report_.interrupted+=r.interrupted;
  report_.busy+=r.busy;report_.elapsed_us+=r.elapsed_us;
  report_.fid[n]=r.fid;report_.status[n]=(uint32_t)r.status;report_.n_calls[n]=r.calls;
  report_.x0_lo[n]=(uint32_t)r.x0;report_.x0_hi[n]=(uint32_t)((uint64_t)r.x0>>32);
  report_.x1_lo[n]=(uint32_t)r.x1;report_.x1_hi[n]=(uint32_t)(r.x1>>32);
 }
public:
 const Ace6ZapSessionReport *report()const{return &report_;}
 bool canReturn()const {
  const uint32_t phase=__atomic_load_n(&report_.phase,__ATOMIC_ACQUIRE);
  return (phase==0||phase==2)&&!report_.region_active&&metadata_.canReturn()&&Ace6ZapPasCanReturn(&gate_);
 }
 bool prepareReturn(){
  uint32_t p=0;(void)__atomic_compare_exchange_n(&report_.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
  (void)Ace6ZapPasPrepareReturn(&gate_);return canReturn();
 }
 int authorize(const uint64_t r[8]){return report_.phase==1&&Ace6ZapPasAuthorize(&gate_,r);}
 void observe(const uint64_t r[8]){Ace6ZapPasObserve(&gate_,r);}
 bool resident()const{
  return __atomic_load_n(&report_.phase,__ATOMIC_ACQUIRE)==3&&report_.step==7&&
   report_.authenticated&&!report_.region_active&&report_.mapped==1&&report_.unmapped==1&&
   metadata_.phase()==2&&gate_.stage==4&&gate_.completed==7&&!gate_.quarantined;
 }
 int authenticate(const uint8_t *fw,size_t bytes,const Sm8750ScmOps *ops,const Ace6ZapRegionOps *region,int ready,bool hold_for_cp=true){
  if(!ops||!ops->smc||!ops->now_us||!ops->sleep_us||!ops->lock||!ops->unlock||
   !region||!region->map||!region->unmap||!region->barrier||!ready)return -1;
  uint32_t p=0;if(!__atomic_compare_exchange_n(&report_.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  report_.hold_for_cp=hold_for_cp?1:0;
  report_.step=1;if(metadata_.prepare(fw,bytes))return failed(1,false);
  report_.metadata_phys=metadata_.physical();const A830ZapImage image=*metadata_.image();
  report_.meta_lo=(uint32_t)report_.metadata_phys;report_.meta_hi=(uint32_t)(report_.metadata_phys>>32);
  report_.metadata_bytes=image.metadata_bytes;report_.span=image.span;
  if(!Ace6ZapPasBegin(&gate_,metadata_.physical(),1,1))return failed(2,false);
  /* No operation may fail between sealing the page and its first PAS call
   * without retaining it: TZ can protect the whole native allocation. */
  if(metadata_.sealForPas())return failed(3,true);
  Sm8750Scm scm;Sm8750ScmInit(&scm,ops);
  report_.step=3;int rc=Sm8750ScmPasInitImage(&scm,13,report_.metadata_phys,&report_.result[0]);
  account(report_.result[0],0);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[0]))return failed(4,true);
  report_.step=4;rc=Sm8750ScmPasMemSetup(&scm,13,UINT64_C(0x9b09a000),image.span,&report_.result[1]);
  account(report_.result[1],1);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[1]))return failed(5,true);
  report_.step=5;volatile uint8_t *mapping=nullptr;
  report_.region_active=1;
  if(region->map(region->cookie,UINT64_C(0x9b09a000),image.span,&mapping)||!mapping)return failed(6,true);
  report_.mapped++;
  const IOReturn load=A830Zap::loadSegments(image,mapping,UINT64_C(0x9b09a000),image.span);
  region->barrier(region->cookie);
  if(load)return failed(7,true);
  report_.loaded_bytes=image.load.filesz;
  /* Bounded CPU readback, before AUTH can install an XPU. */
  for(uint32_t n=0;n<image.span;++n){
   const uint8_t expected=n<image.load.filesz?fw[image.load.offset+n]:0;
   if(mapping[n]!=expected)return failed(8,true);
   if(n>=image.load.filesz)report_.padding_checked++;
  }
  report_.step=6;rc=Sm8750ScmPasAuthAndReset(&scm,13,&report_.result[2]);
  account(report_.result[2],2);
  if(region->unmap(region->cookie))return failed(9,true);
  report_.region_active=0;report_.unmapped++;
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[2]))return failed(10,true);
  report_.authenticated=1;snapshot();report_.step=7;
  __atomic_store_n(&report_.phase,3,__ATOMIC_RELEASE);return resident()?0:failed(13,true);
 }
 int shutdown(const Sm8750ScmOps *ops,bool cp_stopped){
  if(!ops||!ops->smc||!ops->now_us||!ops->sleep_us||!ops->lock||!ops->unlock||
   !resident()||(report_.hold_for_cp&&!cp_stopped))return -1;
  uint32_t p=3;if(!__atomic_compare_exchange_n(&report_.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  report_.cp_stop_proven=cp_stopped?1:0;
  Sm8750Scm scm;Sm8750ScmInit(&scm,ops);
  report_.step=8;const uint64_t args[4]={13,0,0,0};
  int rc=Sm8750ScmCall(&scm,ACE6_ZAP_PAS_SHUTDOWN,1,args,&report_.result[3]);
  account(report_.result[3],3);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[3]))return failed(11,true);
  report_.shutdown_completed=1;
  report_.step=9;
  if(metadata_.releaseAfterPasShutdown(report_.result[2],report_.result[3]))return failed(12,true);
  snapshot();report_.step=10;__atomic_store_n(&report_.phase,2,__ATOMIC_RELEASE);return canReturn()?0:-1;
 }
 int run(const uint8_t *fw,size_t bytes,const Sm8750ScmOps *ops,const Ace6ZapRegionOps *region,int ready){
  if(authenticate(fw,bytes,ops,region,ready,false))return -1;
  return shutdown(ops,true);
 }
};
using Ace6ZapSession = Ace6ZapSessionWithMetadata<Ace6ZapMetadata>;
