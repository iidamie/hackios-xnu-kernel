// SPDX-License-Identifier: MIT
#pragma once
#include "BufferMemoryArithmetic.h"
namespace Ace6BufferReduction {
// Pairwise modular sum. Input and every scratch level are disjoint owned
// ranges. Validate the entire tree before emitting the first packet.
inline bool encode(volatile uint32_t *out,unsigned capacity_words,
                   const Ace6BufferArithmetic::Operand &input,
                   const Ace6BufferArithmetic::Operand &scratch,unsigned stage_pitch,
                   unsigned elements,unsigned value_bytes,unsigned &written){
 written=0;
 if(!out||elements<2||elements>1024||(elements&(elements-1))||
    (value_bytes!=4&&value_bytes!=8)||stage_pitch<(elements/2)*value_bytes||
    (stage_pitch&(value_bytes-1))||input.stride>UINT32_MAX/2||
    uint64_t(elements-1)*8>capacity_words)return false;
 unsigned stages=0;for(unsigned n=elements;n>1;n>>=1)++stages;
 uint64_t ib=0,ie=0,sb=0,se=0;
 if(!Ace6BufferArithmetic::extent(input,elements,value_bytes,ib,ie))return false;
 const uint64_t span=uint64_t(stages-1)*stage_pitch+value_bytes;
 const Ace6BufferArithmetic::Operand all{scratch.base,scratch.bytes,scratch.offset,value_bytes};
 if(span>UINT32_MAX||!Ace6BufferArithmetic::extent(all,1,value_bytes,sb,se)||
    span>scratch.bytes-scratch.offset)return false;
 se=sb+span;
 if(!(ie<=sb||se<=ib))return false;
 auto source=input;
 for(unsigned stage=0,count=elements/2;count;count>>=1,++stage){
  const Ace6BufferArithmetic::Operand destination{scratch.base,scratch.bytes,
      scratch.offset+stage*stage_pitch,value_bytes};
  const Ace6BufferArithmetic::Operand pair[]={
   {source.base,source.bytes,source.offset,source.stride*2},
   {source.base,source.bytes,source.offset+source.stride,source.stride*2}
  };
  unsigned words=0;
  if(!Ace6BufferArithmetic::encode(out+written,capacity_words-written,destination,
      pair,2,count,value_bytes,0,words))return false;
  written+=words;source=destination;
 }
 return true;
}
}
