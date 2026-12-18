/* SPDX-License-Identifier: MIT */
#ifndef ACE6_TURNIP_SUBMIT_CAPTURE_H
#define ACE6_TURNIP_SUBMIT_CAPTURE_H
#include "NativeAdrenoUserClient.h"
#include <string.h>

/* Observation only. This object has no ring, doorbell, MMIO or fence source.
 * The publishing worker serializes it with its own session/VM. Captured words
 * are not executable authority. Two equal reads are an observation of stability,
 * not a guarantee that the user mapping can never change. */
struct Ace6CaptureMapping {uint64_t handle=0,iova=0,bytes=0;};
class Ace6TurnipSubmitCapture final {
public:
 enum : unsigned {MaxIbs=8,MaxBytes=65536,MaxBos=NativeAdrenoClientMinObjects,MaxBacking=2097152,MaxExportLog=61440};
 struct Ib {uint64_t handle=0,iova=0,bytes=0;uint32_t offset=0;};
 unsigned attempts=0,valid=0,code=0,ib_count=0,byte_count=0,bo_count=0;
 Ib ibs[MaxIbs]{};
 Ace6CaptureMapping bos[MaxBos]{};
 uint32_t words[MaxBytes/4]{};
 bool backing_enabled=false;
 unsigned backing_limit=262144,backing_valid=0,backing_bytes=0,backing_offsets[MaxBos]{};
 uint64_t backing_fnv=0;
 unsigned char backing[MaxBacking]{};
 bool enableBacking(unsigned limit=262144){if(attempts||limit<4096||limit>MaxBacking||(limit&4095))return false;backing_limit=limit;backing_enabled=true;return true;}
 unsigned zeroRunBytes(unsigned offset)const{
  if(!backing_valid||(offset&63)||offset>=backing_bytes||(backing_bytes&63))return 0;
  unsigned end=offset;
  while(end<backing_bytes){bool zero=true;for(unsigned j=0;j<64;++j)if(backing[end+j]){zero=false;break;}
   if(!zero)break;end+=64;}
  return end-offset;
 }
 /* Reserve the existing log's preserved head. Oversized exports are refused
  * rather than extending the log/ring or silently omitting snapshot bytes. */
 unsigned exportLogBytes()const{
  if(!backing_valid||(backing_bytes&63))return UINT32_MAX;
  unsigned total=0;for(unsigned at=0;at<backing_bytes;){const unsigned zero=zeroRunBytes(at);
   if(zero){total+=40;at+=zero;}else{total+=110;at+=64;}}
  return total;
 }
 /* Fixed 64-byte chunks fit in a single bounded kernel-log line. */
 bool encodeChunk(unsigned offset,char out[89])const{
  static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if(!backing_valid||!out||(offset&63)||offset>=backing_bytes)return false;
  const unsigned count=backing_bytes-offset<64?backing_bytes-offset:64;unsigned at=0;
  for(unsigned n=0;n<count;n+=3){const unsigned remain=count-n;
   const uint32_t v=(uint32_t(backing[offset+n])<<16)|(remain>1?uint32_t(backing[offset+n+1])<<8:0)|(remain>2?backing[offset+n+2]:0);
   out[at++]=alphabet[(v>>18)&63];out[at++]=alphabet[(v>>12)&63];
   out[at++]=remain>1?alphabet[(v>>6)&63]:'=';out[at++]=remain>2?alphabet[v&63]:'=';
  }
  out[at]=0;return true;
 }
 /* One capture per publication. No fence reply is produced, even on success. */
 IOReturn observe(NativeAdrenoUserClient &core,NativeAdrenoVm &vm,
  const NativeAdrenoAbiSubmit &in,const Ace6CaptureMapping *maps,
  void (*between_reads)(void *)=nullptr,void *test_cookie=nullptr){
  if(attempts++)return kIOReturnUnsupported;
  if(!maps||!in.buffer_count||in.buffer_count>MaxIbs||in.reserved||in.queue||in.wait_fence||in.wait_timeout_ns){code=1;return kIOReturnBadArgument;}
  for(unsigned n=0;n<MaxBos;++n){const auto &b=maps[n];if(!b.handle)continue;
   const auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned permissions=0;
   if(core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle)||!m||m->imported()||!m->mapping()||
    m->bytes()!=b.bytes||vm.describe(vm.handleAt(b.iova),&va,&bytes,&permissions)||
    va!=b.iova||bytes!=b.bytes||!(permissions&1)){code=2;return kIOReturnBadArgument;}
   bos[bo_count++]=b;
  }
  if(backing_enabled){
   /* Bound the complete allocation set before reading any payload. Device
    * execution is absent and the session worker prevents map/free races. */
   for(unsigned n=0;n<bo_count;++n){if(bos[n].bytes>backing_limit-backing_bytes){code=6;return kIOReturnNoResources;}
    backing_offsets[n]=backing_bytes;backing_bytes+=(unsigned)bos[n].bytes;}
   for(unsigned n=0;n<bo_count;++n){const auto *m=core.memoryOf(bos[n].handle);
    const auto *p=static_cast<const volatile unsigned char *>(m->mapping());
    for(unsigned j=0;j<bos[n].bytes;++j)backing[backing_offsets[n]+j]=p[j];}
  }
  for(unsigned n=0;n<in.buffer_count;++n){const auto &b=in.buffers[n];const unsigned token=core.tokenOf(b.handle);
   if(!token||token>MaxBos||!b.bytes||((b.iova|b.bytes)&3)||b.bytes>MaxBytes-byte_count){code=3;return kIOReturnBadArgument;}
   const auto &map=maps[token-1];const auto *m=core.memoryOf(b.handle);
   if(map.handle!=b.handle||!m||m->imported()||!m->mapping()||!core.mapped(b.handle)||
    b.iova<map.iova||b.iova-map.iova>=map.bytes||b.bytes>map.bytes-(b.iova-map.iova)){code=4;return kIOReturnBadArgument;}
   ibs[n]={b.handle,b.iova,b.bytes,byte_count};
   if(backing_enabled){unsigned index=0;while(index<bo_count&&bos[index].handle!=b.handle)++index;
    if(index==bo_count){code=4;return kIOReturnBadArgument;}
    memcpy(words+byte_count/4,backing+backing_offsets[index]+(b.iova-map.iova),(size_t)b.bytes);
   }else{const auto *p=reinterpret_cast<const volatile uint32_t *>(static_cast<const unsigned char *>(m->mapping())+(b.iova-map.iova));
    for(unsigned j=0;j<b.bytes/4;++j)words[byte_count/4+j]=p[j];}
   byte_count+=(unsigned)b.bytes;++ib_count;
  }
  if(between_reads)between_reads(test_cookie);
  if(backing_enabled){
   for(unsigned n=0;n<bo_count;++n){const auto *p=static_cast<const volatile unsigned char *>(core.memoryOf(bos[n].handle)->mapping());
    for(unsigned j=0;j<bos[n].bytes;++j)if(backing[backing_offsets[n]+j]!=p[j]){code=7;return kIOReturnBadArgument;}}
   backing_fnv=UINT64_C(0xcbf29ce484222325);for(unsigned n=0;n<backing_bytes;++n)backing_fnv=(backing_fnv^backing[n])*UINT64_C(0x100000001b3);
   backing_valid=1;
  }
  for(unsigned n=0;n<ib_count;++n){const auto &b=ibs[n];const auto &map=maps[core.tokenOf(b.handle)-1];
   const auto *m=core.memoryOf(b.handle);
   const auto *p=reinterpret_cast<const volatile uint32_t *>(static_cast<const unsigned char *>(m->mapping())+(b.iova-map.iova));
   for(unsigned j=0;j<b.bytes/4;++j)if(words[b.offset/4+j]!=p[j]){code=5;return kIOReturnBadArgument;}
  }
  valid=1;return kIOReturnUnsupported;
 }
};
#endif
