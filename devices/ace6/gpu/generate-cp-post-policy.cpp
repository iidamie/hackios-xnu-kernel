/* SPDX-License-Identifier: MIT */
/* Derive read/write/barrier and CPU image contracts by running the exact
 * pinned methods over RAM. Per-read sentinels identify data provenance. */
#include "A830Cp.h"
#include "A830Regs.h"
#include "A830Profile.h"
#include "CpPostVerify.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
#include <vector>
struct Event {uint32_t kind,reg,value,aperture,capture;};
static std::vector<Event> events;
static std::map<uint64_t,uint32_t> regs;
static uint32_t aperture,depth,samples;static bool capture;
static uint64_t key(uint32_t reg){return (uint64_t(aperture)<<32)|reg;}
static int wr(void *,uint32_t reg,uint32_t value){
 assert(depth==1);events.push_back({1,reg,value,aperture,0});
 if(reg==A8XX_CP_APERTURE_CNTL_HOST)aperture=value;else regs[key(reg)]=value;return 0;
}
static int rd(void *,uint32_t reg,uint32_t *value){
 uint32_t sample=0;
 if(reg==A8XX_CP_APERTURE_CNTL_HOST)*value=aperture;
 else if(capture){sample=++samples;*value=0xa6000000|sample;}
 else *value=regs[key(reg)];
 events.push_back({2,reg,0,aperture,sample});return 0;
}
static int barrier(void *){events.push_back({3,0,0,aperture,0});return 0;}
static void delay(void *,uint32_t){}
static uint64_t now(void *){return 0;}
static void take(void *){assert(!depth);depth=1;}
static void drop(void *){assert(depth==1);depth=0;}
int main(int argc,char **argv){
 assert(argc==2);adreno830_profile_value=A830ProfileAnnibale;
 const A830CpIo io={nullptr,wr,rd,barrier,delay,delay,now,take,drop};A830Cp cp;NativeAdrenoRing ring;
 assert(!cp.attach(&io,&ring)&&!cp.programGmemProtect());
 uint32_t seen=0;take(nullptr);assert(!Ace6CpPostVerifyGmem(&io,&seen)&&seen==A830_HWINIT_GMEM_PROTECT_VALUE);drop(nullptr);
 const unsigned verify_end=(unsigned)events.size();capture=true;
 alignas(16) uint32_t page[1024]={};assert(!cp.patchPwrup(page)&&!depth&&!aperture);
 const uint32_t bytes=16+(A830_HWINIT_IFPC_COUNT+A830_HWINIT_PWRUP_COUNT)*8+A830_HWINIT_DYN_TRIPLETS*12;
 assert(samples==A830_HWINIT_IFPC_COUNT+A830_HWINIT_PWRUP_COUNT+A830_HWINIT_DYN_TRIPLETS&&bytes==1744);
 std::vector<unsigned> used(samples);std::ofstream out(argv[1]);assert(out.good());
 out<<"/* SPDX-License-Identifier: MIT */\n/* Generated from pinned programGmemProtect/patchPwrup and explicit readback. */\n#ifndef ACE6_CP_POST_WORDS_H\n#define ACE6_CP_POST_WORDS_H\n#include <stdint.h>\n";
 out<<"typedef struct {uint32_t kind,reg,value,aperture,capture;} Ace6CpPostOp;\nstatic const Ace6CpPostOp Ace6CpPostOps[]={\n";
 for(const auto &e:events){char s[140];std::snprintf(s,sizeof s," {%u,0x%xu,0x%xu,0x%xu,%u},\n",e.kind,e.reg,e.value,e.aperture,e.capture);out<<s;}
 out<<"};\ntypedef struct {uint32_t value,capture;} Ace6CpPostImageWord;\nstatic const Ace6CpPostImageWord Ace6CpPostImage[]={\n";
 for(unsigned n=0;n<bytes/4;++n){uint32_t value=page[n],sample=0;if((value&0xffff0000)==0xa6000000){sample=value&0xffff;assert(sample&&sample<=samples);used[sample-1]++;value=0;}
  char s[70];std::snprintf(s,sizeof s," {0x%xu,%u},\n",value,sample);out<<s;
 }
 for(unsigned n:used)assert(n==1);
 out<<"};\nenum {Ace6CpPostOpCount="<<events.size()<<",Ace6CpPostVerifyEnd="<<verify_end<<",Ace6CpPostSampleCount="<<samples<<",Ace6CpPostImageBytes="<<bytes<<",Ace6CpPostPageBytes=4096};\n#endif\n";
 printf("PASS: generated pinned GMEM/power-up policy; %zu ordered operations, %u read-derived values, %u image bytes and %u padding; explicit GMEM readback, no hardware\n",events.size(),samples,bytes,4096-bytes);return 0;
}
