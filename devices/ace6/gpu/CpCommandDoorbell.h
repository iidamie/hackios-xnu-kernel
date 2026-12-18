/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_COMMAND_DOORBELL_H
#define ACE6_CP_COMMAND_DOORBELL_H
#include "NativeAdrenoRing.h"
#include "CpInitLease.h"
/* Heap/persistent storage, never kernel stack. One owner, sequential bounded
 * ring submission only; no context switching, arbitrary register write or
 * force-free. validate_ib must prove a stable kernel-owned command snapshot,
 * not merely that an address lies in the client aperture. It is rechecked on
 * every fenced-write retry. CP idle/residency is a separate platform proof.
 * The RAM mirror executes the pinned ring encoder, never a hardware callback. */
struct Ace6CpCommandChecks {
 void *cookie;int (*owner)(void *);int (*resident)(void *);
 int (*validate_ib)(void *,uint64_t,uint32_t);
 int (*roots_retired)(void *);
 // Optional exact ordered root list + full immutable image check. Called
 // anew on every doorbell attempt, including fenced-write retries.
 int (*validate_batch)(void *,const uint32_t *,unsigned)=nullptr;
};
class Ace6CpCommandDoorbell final {
 NativeAdrenoRing mirror_;
 uint32_t words_[8192]{},fences_[16]{},payload_[512]{};
 const volatile uint32_t *actual_=nullptr,*memptrs_=nullptr;
 Ace6CpInitLease *lease_=nullptr;const Ace6CpControlOps *io_=nullptr;
 Ace6CpCommandChecks checks_{};
 uint32_t pending_=0,last_=23,sequence_=1,kicks_=0,wraps_=0;
 bool pending_valid_=false,first_=true,failed_=false;
 static int wr(void *,uint32_t,uint32_t){return 0;}
 static int rd(void *,uint32_t,uint32_t *v){*v=0;return 0;}
 static int barrier(void *){return 0;}
 int bad(){failed_=true;return lease_?Ace6CpInitBad(lease_,31):-1;}
 bool owner()const{return checks_.owner&&checks_.owner(checks_.cookie)==1;}
 bool same()const{for(unsigned i=0;i<8192;++i)if(actual_[i]!=words_[i])return false;return true;}
public:
 // Hardware can already be idle while its last frame still needs the exact
 // completion acknowledgement. Queue ownership must not change in that gap.
 bool available()const{
  return lease_&&!failed_&&owner()&&lease_->phase==1&&lease_->step==25&&
   lease_->command_phase==1&&!lease_->command_drained&&!pending_valid_&&
   memptrs_[0]==last_&&memptrs_[1]==sequence_;
 }
 bool retired()const{return lease_&&!failed_&&lease_->command_phase==3;}
 unsigned wraps()const{return wraps_;}
 unsigned completedFrames()const{return sequence_-1;}
 bool stoppedRing(const volatile uint32_t *ring,uint32_t wptr,uint32_t fence)const{
  return lease_&&!failed_&&owner()&&lease_->command_phase==2&&lease_->stop_done&&
   actual_==ring&&!pending_valid_&&last_==wptr&&sequence_==fence&&same();
 }
 Ace6CpCommandDoorbell()=default;
 Ace6CpCommandDoorbell(const Ace6CpCommandDoorbell&)=delete;
 Ace6CpCommandDoorbell&operator=(const Ace6CpCommandDoorbell&)=delete;
 int begin(Ace6CpInitLease *s,const Ace6CpControlOps *io,const Ace6CpCommandChecks &checks,
  const volatile uint32_t *ring,const volatile uint32_t *memptrs){
  if(lease_||!s||!io||!io->write||!io->barrier||!checks.owner||!checks.resident||!checks.validate_ib||!checks.roots_retired||
   checks.owner(checks.cookie)!=1||checks.resident(checks.cookie)!=1||!ring||!memptrs||
   s->phase!=1||s->step!=30||!s->exec_done||!s->secure_done||!s->post.done||!s->memwrite.completed||
   s->command_phase||s->coherence.phase||s->code||memptrs[0]!=23||memptrs[1]!=1||Ace6MemWriteCheckRing(ring,8192))return -1;
  lease_=s;io_=io;checks_=checks;actual_=ring;memptrs_=memptrs;
  NativeAdrenoRingIo mock{nullptr,wr,rd,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  if(mirror_.attach(&mock,&cache,words_,sizeof(words_),A830_GPU_VA_RING,fences_,sizeof(fences_),A830_GPU_VA_MEMPTRS))return bad();
  uint32_t seed[23]{},at=0;if(Ace6MemWriteExpected(seed)||mirror_.submitRaw(seed,10,&at)||at!=10||
   mirror_.submitRaw(seed+10,2,&at)||at!=12||mirror_.submit(seed+12,4,&at)||at!=1)return bad();
  fences_[0]=23;fences_[1]=1;uint32_t observed=0;
  if(mirror_.wait(1,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete||!same())return bad();
  s->command_phase=1;s->step=25;return 0;
 }
 int write(uint32_t reg,uint32_t target){
  if(!lease_||failed_||!owner())return bad();
  auto *s=lease_;
  if(s->phase!=1||s->step!=25||s->command_phase!=1||s->command_drained||
   reg!=A8XX_CP_RB_WPTR||target>=8192||checks_.resident(checks_.cookie)!=1)return bad();
  if(!pending_valid_){
   if(memptrs_[0]!=last_||memptrs_[1]!=sequence_||target==last_)return bad();
   const uint32_t extra=NativeAdrenoRingPrologueWords+NativeAdrenoRingFramedFenceWords+(first_?NativeAdrenoRingResetWords:0);
   const uint32_t delta=(target-last_)&8191u;
   if(delta<=extra||(delta-extra)%4)return bad();
   const uint32_t count=(delta-extra)/4;if(!count||count>128)return bad();
   uint32_t header=0;if(AdrenoPM4Type7(A8XX_PM4_CP_INDIRECT_BUFFER,3,&header)!=AdrenoPM4Success)return bad();
   const uint32_t start=last_+NativeAdrenoRingPrologueWords+(first_?NativeAdrenoRingResetWords:0);
   for(unsigned n=0;n<count;++n){
    for(unsigned j=0;j<4;++j)payload_[4*n+j]=actual_[(start+4*n+j)&8191u];
    const auto *p=payload_+4*n;const uint64_t iova=(uint64_t(p[2])<<32)|p[1];
    if(p[0]!=header||!p[3]||p[3]>0xfffff||(iova&3)||(!checks_.validate_batch&&checks_.validate_ib(checks_.cookie,iova,p[3]*4)!=1))return bad();
   }
   fences_[0]=last_;fences_[1]=sequence_;uint32_t observed=0,next=0;
   if(mirror_.wait(sequence_,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete||
    mirror_.submitFramed(payload_,count*4,&next)||next!=sequence_+1||mirror_.writeIndex()!=target||!same())return bad();
   pending_=target;pending_valid_=true;kicks_=0;
  }else if(target!=pending_||!same())return bad();
  // Also revalidate the stable IBs on retries; no user-writable IB is admitted.
  const unsigned extra=NativeAdrenoRingPrologueWords+NativeAdrenoRingFramedFenceWords+(first_?NativeAdrenoRingResetWords:0);
  const unsigned count=(((target-last_)&8191u)-extra)/4;
  if(checks_.validate_batch){if(checks_.validate_batch(checks_.cookie,payload_,count)!=1)return bad();}
  else for(unsigned n=0;n<count;++n){const auto *p=payload_+4*n;if(checks_.validate_ib(checks_.cookie,(uint64_t(p[2])<<32)|p[1],p[3]*4)!=1)return bad();}
  if(kicks_>=200)return bad();++kicks_;s->command_target=target;s->command_armed=1;
  const int result=Ace6CpControlWrite(io_,s,reg,target);s->command_armed=0;
  return result?bad():0;
 }
 int completed(){
  if(!lease_||failed_||!owner()||lease_->phase!=1||lease_->step!=25||!pending_valid_||!kicks_||memptrs_[0]!=pending_||memptrs_[1]!=sequence_+1)return bad();
  fences_[0]=pending_;fences_[1]=sequence_+1;uint32_t observed=0;
  if(mirror_.wait(sequence_+1,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete)return bad();
  if(pending_<last_)++wraps_;
  last_=pending_;pending_=0;pending_valid_=false;++sequence_;first_=false;return 0;
 }
 int drain(){
  if(!lease_||failed_||!owner()||lease_->phase!=1||lease_->step!=25||lease_->command_phase!=1||lease_->command_drained||pending_valid_||memptrs_[0]!=last_||memptrs_[1]!=sequence_)return -1;
  lease_->command_drained=1;lease_->step=30;return 0;
 }
 int stopped(){
  if(!lease_||failed_||!owner()||!lease_->command_drained||!lease_->stop_done||lease_->phase!=3)return -1;
  lease_->command_phase=2;return 0;
 }
 int retire(){
  if(!lease_||failed_||!owner()||lease_->command_phase!=2||checks_.roots_retired(checks_.cookie)!=1)return -1;
  if(mirror_.detach())return bad();lease_->command_phase=3;return 0;
 }
};
/* Bind only inside the live CP execution callback; storage outlives CP stop
 * and root retirement. Release the binding after gate.retire() succeeds. */
extern "C" int hakios_ace6_gpu_cp_bind_commands(Ace6CpCommandDoorbell *,const Ace6CpCommandChecks *,NativeAdrenoRing *);
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *);
#endif
