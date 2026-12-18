/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_EXECUTION_MEMORY_H
#define ACE6_CP_EXECUTION_MEMORY_H
#include "A830Regs.h"
#include "AdrenoPM4.h"
/* This one-shot experiment has exactly THREAD_CONTROL + CP_ME_INIT.
 * Compare CPU-produced ring words independently of the ring implementation.
 * Only two pointer shadows and the mapped 4 KiB pwrup page may be written
 * by the device. Every firmware byte, gap, scratch byte and other ring word
 * remains immutable. Acceptance is meaningful only after true DMA halt. */
static inline int Ace6CpExecutionPacket(uint32_t words[10])
{
 if(!words||AdrenoPM4Type7(A8XX_PM4_CP_THREAD_CONTROL,1,&words[0])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_ME_INIT,A830_CP_ME_INIT_DWORDS,&words[2])!=AdrenoPM4Success)return -1;
 words[1]=A830_CP_THREAD_CONTROL_INIT;words[3]=A830_CP_ME_INIT_FEATURES;
 words[4]=A830_CP_ME_INIT_HW_CONTEXTS;words[5]=A830_CP_ME_INIT_ERROR_DETECT;
 words[6]=A830_CP_ME_INIT_OPERATION_MODE;words[7]=(uint32_t)A830_GPU_VA_PWRUP;
 words[8]=0;words[9]=A830_CP_ME_INIT_DYN_TRIPLETS;return 0;
}
static inline int Ace6CpExecutionMutable(uint32_t offset)
{
 return (offset>=0x30000&&offset<0x31000)||
  (offset>=0x2c000&&offset<0x2c004)||(offset>=0x2c008&&offset<0x2c00c);
}
static inline int Ace6CpSecurePacket(uint32_t words[12])
{
 if(!words||Ace6CpExecutionPacket(words)||
  AdrenoPM4Type7(A8XX_PM4_CP_SET_SECURE_MODE,1,&words[10])!=AdrenoPM4Success)return -1;
 words[11]=0;return 0;
}
#endif
