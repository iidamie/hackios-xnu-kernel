/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COMPLETED_SUBMIT_DEPENDENCY_H
#define ACE6_COMPLETED_SUBMIT_DEPENDENCY_H
/* Bounded ABI subset: only this queue's latest, explicitly retired fence.
 * Global fence ordering alone never proves ownership. Pending dependencies
 * must be retired through WaitFence before resubmission and FIFO admission. */
static inline bool Ace6CompletedSubmitDependency(uint64_t requested,uint64_t ns,
 uint32_t latest,uint32_t completed,bool outstanding){
 if(!requested)return ns==0;
 return ns<=100000000 && latest>=2 && requested==latest &&
  completed==latest && !outstanding;
}
#endif
