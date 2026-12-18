// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
// Checked PM4 copy encoder. Offsets and pitches are bytes within owned BOs;
// ownership and relocation are independently checked by RuntimeSubmissionPlan.
namespace Ace6BufferRectangle {
struct Region { uint32_t source, destination, width, rows, source_pitch, destination_pitch; };
inline bool valid(const Region &r,uint32_t source_bytes,uint32_t destination_bytes){
 if(!r.width||!r.rows||((r.source|r.destination|r.width|r.source_pitch|r.destination_pitch)&3)||
    r.source_pitch<r.width||r.destination_pitch<r.width)return false;
 const uint64_t se=uint64_t(r.source)+uint64_t(r.rows-1)*r.source_pitch+r.width;
 const uint64_t de=uint64_t(r.destination)+uint64_t(r.rows-1)*r.destination_pitch+r.width;
 return se<=source_bytes&&de<=destination_bytes;
}
// Same-buffer overlap is rejected conservatively, including row padding.
inline bool disjoint(const Region &r){
 const uint64_t se=uint64_t(r.source)+uint64_t(r.rows-1)*r.source_pitch+r.width;
 const uint64_t de=uint64_t(r.destination)+uint64_t(r.rows-1)*r.destination_pitch+r.width;
 return se<=r.destination||de<=r.source;
}
inline unsigned rowPackets(uint32_t source,uint32_t destination,uint32_t width){
 if((source^destination)&7)return width/4;
 const unsigned head=(source&7)?4:0;
 if(width<head)return width/4;
 return head/4+(width-head)/8+((width-head)&7)/4;
}
inline bool encode(volatile uint32_t *out,unsigned capacity_words,uint32_t source_base,
                   uint32_t destination_base,uint32_t source_bytes,uint32_t destination_bytes,
                   bool same_buffer,const Region &r,unsigned &written){
 written=0;
 if(!out||!valid(r,source_bytes,destination_bytes)||(same_buffer&&!disjoint(r))||
    (source_base&3)||(destination_base&3)||
    uint64_t(source_base)+source_bytes>0x100000000ull||
    uint64_t(destination_base)+destination_bytes>0x100000000ull)return false;
 uint64_t packets=0;
 for(unsigned row=0;row<r.rows;++row){
  packets+=rowPackets(source_base+r.source+row*r.source_pitch,
                      destination_base+r.destination+row*r.destination_pitch,r.width);
  if(packets>capacity_words/6)return false;
 }
 for(unsigned row=0;row<r.rows;++row){
  uint32_t src=source_base+r.source+row*r.source_pitch;
  uint32_t dst=destination_base+r.destination+row*r.destination_pitch;
  unsigned left=r.width;
  while(left){
   const unsigned bytes=((src|dst)&7)||left<8?4:8;
   out[written++]=0x70738005;out[written++]=bytes==8?0x60000000:0x40000000;
   out[written++]=dst;out[written++]=0;out[written++]=src;out[written++]=0;
   src+=bytes;dst+=bytes;left-=bytes;
  }
 }
 return true;
}
// Validate the entire batch before touching the output. Destination extents
// must be disjoint; same-BO batches also reject any source/destination alias.
inline bool encodeBatch(volatile uint32_t *out,unsigned capacity_words,uint32_t source_base,
                        uint32_t destination_base,uint32_t source_bytes,uint32_t destination_bytes,
                        bool same_buffer,const Region *regions,unsigned count,unsigned &written){
 written=0;
 if(!out||!regions||!count||count>32||(source_base&3)||(destination_base&3)||
    uint64_t(source_base)+source_bytes>0x100000000ull||
    uint64_t(destination_base)+destination_bytes>0x100000000ull)return false;
 uint64_t packets=0;
 for(unsigned i=0;i<count;++i){const auto &r=regions[i];
  if(!valid(r,source_bytes,destination_bytes))return false;
  const uint64_t de=uint64_t(r.destination)+uint64_t(r.rows-1)*r.destination_pitch+r.width;
  for(unsigned j=0;j<count;++j){const auto &other=regions[j];
   if(!valid(other,source_bytes,destination_bytes))return false;
   const uint64_t se=uint64_t(other.source)+uint64_t(other.rows-1)*other.source_pitch+other.width;
   const uint64_t oe=uint64_t(other.destination)+uint64_t(other.rows-1)*other.destination_pitch+other.width;
   if(same_buffer&&!(se<=r.destination||de<=other.source))return false;
   if(j<i&&!(oe<=r.destination||de<=other.destination))return false;
  }
  for(unsigned row=0;row<r.rows;++row){
   packets+=rowPackets(source_base+r.source+row*r.source_pitch,
                       destination_base+r.destination+row*r.destination_pitch,r.width);
   if(packets>capacity_words/6)return false;
  }
 }
 for(unsigned i=0;i<count;++i){unsigned words=0;
  if(!encode(out+written,capacity_words-written,source_base,destination_base,
             source_bytes,destination_bytes,same_buffer,regions[i],words))return false;
  written+=words;
 }
 return true;
}
}
