/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_WRITE_CONTRACT_H
#define ACE6_FIXED_WRITE_CONTRACT_H
#include <stdint.h>
enum {Ace6FixedWriteOffset=0x100,Ace6FixedWriteWords=16,Ace6FixedWriteBytes=64,Ace6FixedWriteIbWords=19,Ace6FixedWriteIbBytes=76};
enum {Ace6FixedRepeatRounds=8};
static inline unsigned Ace6FixedFinalFence(unsigned rounds){return rounds+1;}
static inline unsigned Ace6FixedFinalWptr(unsigned rounds){return 97+46*(rounds-1);}
static inline uint32_t Ace6FixedWritePattern(unsigned n){return 0x83a50000u^(n*0x01010101u);}
static inline unsigned Ace6FixedWriteBoBytes(int cross){return cross?20480u:4096u;}
static inline unsigned Ace6FixedWriteGuardBytes(int cross){return cross?32768u:16384u;}
static inline unsigned Ace6FixedWriteTargetOffset(int cross){return cross?0x3ff0u:0x100u;}
#endif
