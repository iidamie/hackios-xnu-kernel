/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FROZEN_NOP_IB_H
#define ACE6_FROZEN_NOP_IB_H
#include "NativeAdrenoVm.h"
#include "A830Regs.h"
#include "AdrenoPM4.h"
#include "FixedWriteContract.h"
#include "FrozenTurnipFill.h"
struct Ace6FrozenNopProofs {void *cookie;int (*owner)(void *);int (*stopped)(void *);};
/* Private kernel allocation, never handed to clientMemoryForType or imported
 * from a task. One bounded first-command profile, not a general IB validator. */
class Ace6FrozenNopIb final {
 NativeAdrenoMemory memory_;NativeAdrenoVm *vm_=nullptr;Ace6FrozenNopProofs proofs_{};
 uint64_t handle_=0;unsigned phase_=0,code_=0;
 bool write_mode_=false,cross_page_=false,repeat_=false,fill_mode_=false;
 Ace6FrozenTurnipFill fill_;
 int bad(){code_=1;if(memory_.backed())memory_.quarantine();return -1;}
 bool owner()const{return proofs_.owner&&proofs_.owner(proofs_.cookie)==1;}
public:
 enum:uint64_t {Iova=0xff0000,Bytes=8};
 static uint32_t header(){uint32_t h=0;if(AdrenoPM4Type7(A8XX_PM4_CP_NOP,1,&h)!=AdrenoPM4Success)return 0;return h;}
 bool automaticMode()const{return fill_mode_&&fill_.automaticMode();}
 bool renderMode()const{return fill_mode_&&fill_.renderMode();}
 bool copyMode()const{return fill_mode_&&fill_.copyMode();}
 bool fillMode()const{return fill_mode_;}
 Ace6FrozenTurnipFill *fill(){return fill_mode_?&fill_:nullptr;}
 bool ready(NativeAdrenoVm *vm)const{return fill_mode_?fill_.ready(vm):matches(vm,Iova,commandBytes());}
 bool canReturn()const{if(fill_mode_)return fill_.canReturn();return !code_&&(phase_==0||phase_==3)&&!memory_.backed();}
 bool writeMode()const{return write_mode_;}
 bool crossPage()const{return cross_page_;}
 bool repeatMode()const{return repeat_;}
 unsigned rounds()const{if(automaticMode())return UINT32_MAX;return repeat_?Ace6FixedRepeatRounds:1u;}
 unsigned boBytes()const{return Ace6FixedWriteBoBytes(cross_page_);}
 unsigned guardBytes()const{return Ace6FixedWriteGuardBytes(cross_page_);}
 unsigned targetOffset()const{return Ace6FixedWriteTargetOffset(cross_page_);}
 size_t commandBytes()const{if(fill_mode_)return fill_.commandBytes();return write_mode_?(size_t)Ace6FixedWriteIbBytes:(size_t)Bytes;}
 static uint32_t writeHeader(){uint32_t h=0;if(AdrenoPM4Type7(A8XX_PM4_CP_MEM_WRITE,18,&h)!=AdrenoPM4Success)return 0;return h;}
 int prepare(NativeAdrenoVm *vm,const Ace6FrozenNopProofs &proofs,bool write_mode=false,bool cross_page=false,bool repeat=false,bool fill_mode=false,bool copy_mode=false,bool render_mode=false,bool automatic_mode=false,bool wide_mode=false){
  if((copy_mode||render_mode||automatic_mode)&&!fill_mode)return -1;
  if(fill_mode){if(phase_||fill_mode_||write_mode||cross_page||repeat)return -1;fill_mode_=true;return fill_.prepare(vm,{proofs.cookie,proofs.owner,proofs.stopped},copy_mode,render_mode,automatic_mode,wide_mode);}
  if(phase_||!vm||vm->poisoned()||!proofs.owner||!proofs.stopped||
   proofs.owner(proofs.cookie)!=1||proofs.stopped(proofs.cookie)!=1)return -1;
  if((cross_page&&!write_mode)||(repeat&&(!write_mode||!cross_page)))return -1;
  vm_=vm;proofs_=proofs;phase_=1;write_mode_=write_mode;cross_page_=cross_page;repeat_=repeat;
  if(memory_.allocate(4096,36,true,4096)||memory_.makeWriteCombined()||!memory_.mapping())return bad();
  auto *p=static_cast<uint32_t *>(memory_.mapping());p[0]=write_mode_?writeHeader():header();p[1]=write_mode_?0x800000+targetOffset():0;if(!p[0])return bad();
  if(write_mode_){p[2]=0;for(unsigned n=0;n<Ace6FixedWriteWords;++n)p[n+3]=Ace6FixedWritePattern(n);}
  if(vm_->mapClient(&memory_,Iova,1,0,2,&handle_)||!handle_)return bad();
  phase_=2;return 0;
 }
 bool matches(NativeAdrenoVm *vm,uint64_t iova,size_t bytes)const{
  if(fill_mode_)return fill_.matches(vm,iova,bytes);
  if(phase_!=2||code_||!owner()||vm!=vm_||vm_->poisoned()||iova!=Iova||bytes!=commandBytes()||
   !handle_||!memory_.backed()||memory_.imported()||!memory_.writeCombined()||!memory_.mapping())return false;
  const auto *p=static_cast<const volatile uint32_t *>(memory_.mapping());
  if(write_mode_){if(p[0]!=writeHeader()||p[1]!=0x800000+targetOffset()||p[2])return false;
   for(unsigned n=0;n<Ace6FixedWriteWords;++n)if(p[n+3]!=Ace6FixedWritePattern(n))return false;
  }else if(p[0]!=header()||p[1])return false;
  const auto *b=static_cast<const volatile unsigned char *>(memory_.mapping());
  for(size_t i=commandBytes();i<memory_.backingBytes();++i)if(b[i])return false;
  uint64_t address=0;size_t size=0;unsigned permissions=0;
  return !vm_->describe(handle_,&address,&size,&permissions)&&address==Iova&&size==4096&&permissions==1;
 }
 uint64_t handle()const{if(fill_mode_)return fill_.handle();return phase_==2&&!code_?handle_:0;}
 int retire(){
  if(fill_mode_)return fill_.retire();
  if(phase_!=2||code_||!owner()||proofs_.stopped(proofs_.cookie)!=1||!matches(vm_,Iova,commandBytes())||!vm_->idle(handle_))return -1;
  if(vm_->unmap(handle_))return bad();handle_=0;
  if(memory_.deviceReferences()||memory_.release())return bad();phase_=3;return 0;
 }
};
#endif
