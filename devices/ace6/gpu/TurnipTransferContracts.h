/* SPDX-License-Identifier: MIT */
#ifndef ACE6_TURNIP_TRANSFER_CONTRACTS_H
#define ACE6_TURNIP_TRANSFER_CONTRACTS_H
#include "generated/TurnipFillGolden.h"
#include "generated/TurnipCopyGolden.h"
#include "generated/TurnipRenderGolden.h"
struct Ace6TransferContract {
 bool copy;unsigned bo_count,output_index,input_index,root_bytes,target_offset,input_offset,transfer_bytes;
 const uint32_t *bo_va,*bo_bytes,*original,*private_words,*code_offsets,*code_bytes;size_t private_count;
 bool render=false;uint64_t private_iova=0xff0000;uint32_t private_bytes=4096,root_offset=0,writable_mask=0;
 const uint32_t *bo_offsets=nullptr;const Ace6RenderSparseWord *sparse_input=nullptr;size_t sparse_count=0;
 const Ace6RenderSparseWord *relocations=nullptr;size_t relocation_count=0;
 unsigned root_index=UINT32_MAX;
};
static inline const Ace6TransferContract &Ace6TransferContractFor(bool copy,bool render=false){
 static const Ace6TransferContract fill={false,5,3,0,812,4096,0,16384,Ace6FillBoVa,Ace6FillBoBytes,Ace6FillOriginal,Ace6FillPrivate,Ace6FillCodeOffsets,Ace6FillCodeBytes,sizeof(Ace6FillPrivate)/4};
 static const Ace6TransferContract copied={true,6,4,3,836,8192,4096,16384,Ace6CopyBoVa,Ace6CopyBoBytes,Ace6CopyOriginal,Ace6CopyPrivate,Ace6CopyCodeOffsets,Ace6CopyCodeBytes,sizeof(Ace6CopyPrivate)/4};
 static const Ace6TransferContract rendered={false,8,4,0,1348,4096,0,16384,Ace6RenderBoVa,Ace6RenderBoBytes,nullptr,nullptr,nullptr,nullptr,0,true,0xc00000,327680,0x44000,(1u<<3)|(1u<<4),Ace6RenderBoOffsets,Ace6RenderInput,sizeof(Ace6RenderInput)/sizeof(Ace6RenderInput[0]),Ace6RenderRelocations,sizeof(Ace6RenderRelocations)/sizeof(Ace6RenderRelocations[0]),5};
 return render?rendered:copy?copied:fill;
}
static inline uint32_t Ace6TransferCopyPattern(unsigned word){return 0xa6c00000u^(word*0x9e3779b9u);}
#endif
