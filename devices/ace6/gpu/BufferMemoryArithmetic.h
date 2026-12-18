// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
// Bounded CP memory arithmetic, using the same owned-BO references and private
// snapshots as copies. This is CP integer arithmetic, not a shader dispatch.
namespace Ace6BufferArithmetic {
struct Operand { uint32_t base, bytes, offset, stride; };
inline bool extent(const Operand &o,unsigned elements,unsigned value_bytes,uint64_t &begin,uint64_t &end){
 if(!elements||(value_bytes!=4&&value_bytes!=8)||o.stride<value_bytes||
    ((o.base|o.offset|o.stride)&(value_bytes-1))||
    uint64_t(o.base)+o.bytes>0x100000000ull)return false;
 begin=uint64_t(o.base)+o.offset;
 const uint64_t size=uint64_t(elements-1)*o.stride+value_bytes;
 if(o.offset>o.bytes||size>o.bytes-o.offset)return false;
 end=begin+size;return true;
}
inline bool encode(volatile uint32_t *out,unsigned capacity_words,const Operand &destination,
                   const Operand *sources,unsigned source_count,unsigned elements,
                   unsigned value_bytes,unsigned negate_mask,unsigned &written){
 written=0;
 if(!out||!sources||source_count<1||source_count>3||elements>1024||
    negate_mask>=(1u<<source_count))return false;
 const unsigned packet_words=4+source_count*2;
 if(uint64_t(elements)*packet_words>capacity_words)return false;
 uint64_t db=0,de=0;
 if(!extent(destination,elements,value_bytes,db,de))return false;
 for(unsigned s=0;s<source_count;++s){uint64_t sb=0,se=0;
  if(!extent(sources[s],elements,value_bytes,sb,se)||!(de<=sb||se<=db))return false;
 }
 for(unsigned n=0;n<elements;++n){
  // Canonical type-7 headers, checked independently against AdrenoPM4 in
  // the host suite. WAIT_FOR_MEM_WRITES orders preceding copy/arithmetic.
  out[written++]=source_count==1?0x70738005u:source_count==2?0x70730007u:0x70738009u;
  out[written++]=0x40000000u|(value_bytes==8?0x20000000u:0)|negate_mask;
  out[written++]=uint32_t(db+uint64_t(n)*destination.stride);out[written++]=0;
  for(unsigned s=0;s<source_count;++s){
   out[written++]=sources[s].base+sources[s].offset+n*sources[s].stride;out[written++]=0;
  }
 }
 return true;
}
}
