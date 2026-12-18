// SPDX-License-Identifier: MIT
#ifndef ACE6_LEASED_BULK_COPY_H
#define ACE6_LEASED_BULK_COPY_H
#include <stdint.h>
#include "BufferRectangleCopy.h"
#include "BufferMemoryArithmetic.h"
#include "BufferReduction.h"
namespace Ace6LeasedBulk {
constexpr unsigned Bytes=262144, Source=0xc000, Destination=0x50000;
constexpr unsigned DataBytes=0x94000, CommandBytes=0xc8000, CodeOffset=4096;
constexpr unsigned Width=1024, Rows=256, SourcePitch=1032, DestinationPitch=1040;
constexpr Ace6BufferRectangle::Region Rectangle{Source+4,Destination+4,Width,Rows,SourcePitch,DestinationPitch};
constexpr Ace6BufferRectangle::Region Regions[]={
 {Source+4+192*SourcePitch,Destination+4,Width,64,SourcePitch,DestinationPitch},
 {Source+4+64*SourcePitch,Destination+4+64*DestinationPitch,Width,128,SourcePitch,DestinationPitch},
 {Source+4,Destination+4+192*DestinationPitch,Width,64,SourcePitch,DestinationPitch}
};
constexpr unsigned ArithmeticElements=64, ArithmeticWords=ArithmeticElements*(8+10)*2;
constexpr unsigned ReductionStages=6, ReductionPackets=2*(ArithmeticElements-1), ReductionWords=ReductionPackets*8;
constexpr unsigned Packets=Rows*(Width/8+1), CopyWords=Packets*6, StreamWords=CopyWords+ArithmeticWords+ReductionWords;
static_assert(Destination+Bytes<DataBytes && Source+Bytes<Destination,"guarded data regions");
static_assert(CodeOffset+StreamWords*4<=CommandBytes && DataBytes+CommandBytes<=0x400000,"lease bounds");
inline uint32_t initial(unsigned child,unsigned word){return (0x16800000u+child*0x10000u)^word;}
inline bool encode(volatile uint32_t *code,uint32_t base,uint32_t destination_base=0){
 unsigned written=0;
 if(!destination_base)destination_base=base;
 if(!Ace6BufferRectangle::encodeBatch(code+CodeOffset/4,(CommandBytes-CodeOffset)/4,
  base,destination_base,DataBytes,DataBytes,destination_base==base,Regions,3,written)||written!=CopyWords)return false;
 for(unsigned bytes=4;bytes<=8;bytes*=2){
  const unsigned first=bytes==4?0x4000:0x6000,second=first+0x1000;
  const Ace6BufferArithmetic::Operand result{destination_base,DataBytes,first,bytes};
  const Ace6BufferArithmetic::Operand inputs[]={
   {destination_base,DataBytes,Rectangle.destination+4,bytes},
   {base,DataBytes,0x20000,bytes}
  };
  unsigned words=0;
  if(!Ace6BufferArithmetic::encode(code+CodeOffset/4+written,(CommandBytes-CodeOffset)/4-written,
      result,inputs,2,ArithmeticElements,bytes,2,words))return false;
  written+=words;
  const Ace6BufferArithmetic::Operand final{destination_base,DataBytes,second,bytes};
  const Ace6BufferArithmetic::Operand accumulated[]={
   result,{base,DataBytes,0x30000,bytes},{base,DataBytes,0x38000,bytes}
  };
  if(!Ace6BufferArithmetic::encode(code+CodeOffset/4+written,(CommandBytes-CodeOffset)/4-written,
      final,accumulated,3,ArithmeticElements,bytes,4,words))return false;
  written+=words;
  // A disjoint tree of pairwise sums consumes the final arithmetic output.
  // Each level reads the preceding GPU-written level without CPU intervention.
  const Ace6BufferArithmetic::Operand scratch{destination_base,DataBytes,bytes==4?0x8000u:0xe000u,bytes};
  if(!Ace6BufferReduction::encode(code+CodeOffset/4+written,(CommandBytes-CodeOffset)/4-written,
      final,scratch,0x1000,ArithmeticElements,bytes,words))return false;
  written+=words;
 }
 return written==StreamWords;
}
inline uint64_t initialValue(unsigned child,unsigned offset,unsigned bytes){
 const uint64_t low=initial(child,offset/4);
 return bytes==4?low:low|(uint64_t(initial(child,offset/4+1))<<32);
}
inline bool arithmeticExpected(unsigned child,unsigned word,uint32_t &value){
 for(unsigned bytes=4;bytes<=8;bytes*=2)for(unsigned stage=0;stage<2;++stage){
  const unsigned offset=(bytes==4?0x4000:0x6000)+stage*0x1000;
  if(word*4<offset||word*4>=offset+ArithmeticElements*bytes)continue;
  const unsigned element=(word*4-offset)/bytes,half=(word*4-offset)%bytes;
  // Row zero of the preceding GPU copy comes from source row 192.
  uint64_t expected=initialValue(child,Rectangle.source+192*SourcePitch+4+element*bytes,bytes)-
   initialValue(child,0x20000+element*bytes,bytes);
  if(stage)expected+=initialValue(child,0x30000+element*bytes,bytes)-
   initialValue(child,0x38000+element*bytes,bytes);
  value=uint32_t(expected>>(half*8));return true;
 }
 return false;
}
inline bool reductionExpected(unsigned child,unsigned word,uint32_t &value){
 for(unsigned bytes=4;bytes<=8;bytes*=2)for(unsigned stage=0;stage<ReductionStages;++stage){
  const unsigned offset=(bytes==4?0x8000:0xe000)+stage*0x1000;
  const unsigned count=ArithmeticElements>>(stage+1);
  if(word*4<offset||word*4>=offset+count*bytes)continue;
  const unsigned element=(word*4-offset)/bytes,half=(word*4-offset)%bytes;
  uint64_t sum=0;
  for(unsigned n=element*(2u<<stage);n<(element+1)*(2u<<stage);++n){
   sum+=initialValue(child,Rectangle.source+192*SourcePitch+4+n*bytes,bytes)-
    initialValue(child,0x20000+n*bytes,bytes)+initialValue(child,0x30000+n*bytes,bytes)-
    initialValue(child,0x38000+n*bytes,bytes);
  }
  value=uint32_t(sum>>(half*8));return true;
 }
 return false;
}
inline bool verify(volatile const uint32_t *data,unsigned child,bool copied){
 for(unsigned n=8192;n<DataBytes/4;++n){
  unsigned origin=n;
  const unsigned offset=n*4;
  if(copied && offset>=Rectangle.destination){
   const unsigned relative=offset-Rectangle.destination,row=relative/DestinationPitch,column=relative%DestinationPitch;
   const unsigned source_row=row<64?row+192:row>=192?row-192:row;
   if(row<Rows && column<Width)origin=(Rectangle.source+source_row*SourcePitch+column)/4;
  }
  if(data[n]!=initial(child,origin))return false;
 }return true;
}
inline bool verifySeparateDestination(volatile const uint32_t *data,unsigned child,bool copied){
 for(unsigned n=0;n<DataBytes/4;++n){
  unsigned origin=n,seed=child+2;
  if(copied&&n*4>=Rectangle.destination){
   const unsigned relative=n*4-Rectangle.destination,row=relative/DestinationPitch,column=relative%DestinationPitch;
   const unsigned source_row=row<64?row+192:row>=192?row-192:row;
   if(row<Rows&&column<Width){origin=(Rectangle.source+source_row*SourcePitch+column)/4;seed=child;}
  }
  uint32_t expected=initial(seed,origin);
  if(copied){(void)arithmeticExpected(child,n,expected);(void)reductionExpected(child,n,expected);}
  if(data[n]!=expected)return false;
 }
 return true;
}
}
#endif
