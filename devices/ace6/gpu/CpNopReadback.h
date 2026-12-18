/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_NOP_READBACK_H
#define ACE6_CP_NOP_READBACK_H
#include "CpCommandDoorbell.h"
struct Ace6CpNopProofs {void *cookie;int (*owner)(void *);int (*masters_stopped)(void *);
 int (*initial_image)(void *,const volatile void *,size_t);};
/* Persistent/heap only. Capture after post-config and the fixed fence-1 test,
 * before the first private NOP IB. Before verify, the platform must acquire
 * device writes over its still-pinned native backing after master quiescence.
 * No CPU mapping/descriptor, physical address or stop bit comes from user ABI. */
class Ace6CpNopReadback final {
 uint8_t saved_[0x38000]{};const volatile uint8_t *data_=nullptr;
 Ace6CpInitLease *lease_=nullptr;Ace6CpNopProofs proofs_{};unsigned phase_=0;
 int bad(){phase_=3;return -1;}
 uint32_t word(unsigned at)const{return *reinterpret_cast<const volatile uint32_t *>(data_+at);}
public:
 enum {Fence=2,Wptr=97,BackingBytes=0x38000,VerifiedBytes=0x38000-16};
 bool verified()const{return phase_==2;}
 int capture(Ace6CpInitLease *s,const volatile void *data,size_t bytes,const Ace6CpNopProofs &proofs){
  if(phase_||!s||!data||((uintptr_t)data&16383)||bytes!=BackingBytes||!proofs.owner||!proofs.masters_stopped||!proofs.initial_image||
   proofs.owner(proofs.cookie)!=1||s->phase!=1||s->step!=25||s->command_phase!=1||
   !s->post.done||!s->memwrite.completed||s->coherence.phase||s->code)return -1;
  /* Independently prove the pinned firmware and committed power-up image;
   * a snapshot by itself must never bless pre-existing corruption. */
  if(proofs.initial_image(proofs.cookie,data,bytes)!=1)return -1;
  data_=static_cast<const volatile uint8_t *>(data);lease_=s;proofs_=proofs;
  if(word(0x2c000)!=23||word(0x2c004)!=1||word(0x2c008)>=8192||word(0x2c00c)||
   word(0x34000)!=Ace6MemWriteValue||Ace6MemWriteCheckRing(reinterpret_cast<const volatile uint32_t *>(data_+0x24000),8192))return bad();
  for(unsigned i=0;i<BackingBytes;++i)saved_[i]=data_[i];phase_=1;return 0;
 }
 int verify(const Ace6CpCommandDoorbell &gate,unsigned hardware_rptr,unsigned scratch_reg,unsigned mask,int idle){
  if(phase_!=1||proofs_.owner(proofs_.cookie)!=1||proofs_.masters_stopped(proofs_.cookie)!=1||
   !lease_->stop_done||lease_->command_phase!=2||(lease_->phase!=3&&lease_->phase!=2))return -1;
  auto *ring=reinterpret_cast<const volatile uint32_t *>(data_+0x24000);
  const unsigned fence=lease_->command_goal_fence?lease_->command_goal_fence:Fence;
  const unsigned wptr=Ace6CpStopWptr(lease_);
  if(!Ace6CpValidStopTarget(lease_->command_dynamic_goal,fence,wptr))return bad();
  if(hardware_rptr!=wptr||scratch_reg!=fence||mask||idle!=1||word(0x2c000)!=wptr||
   word(0x2c004)!=fence||word(0x2c008)>=8192||word(0x2c00c)!=Ace6CpCompletionShadow(fence)||
   word(0x34000)!=Ace6MemWriteValue||!gate.stoppedRing(ring,wptr,fence))return bad();
  for(unsigned i=0;i<BackingBytes;++i){
   if((i>=0x24000&&i<0x2c000)||(i>=0x2c000&&i<0x2c010))continue;
   if(data_[i]!=saved_[i])return bad();
  }
  if(!gate.stoppedRing(ring,wptr,fence))return bad();phase_=2;return 0;
 }
};
#endif
