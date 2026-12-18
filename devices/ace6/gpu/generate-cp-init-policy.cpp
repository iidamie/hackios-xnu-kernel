/* SPDX-License-Identifier: MIT */
/* Derive a fixed Annibale/no-LLCC hardware-init transcript by executing the
 * unchanged pinned method against a RAM register model. Never runs on device.
 * The one read-modify-write word is marked dynamic by the policy wrapper. */
#include "A830Cp.h"
#include "A830Regs.h"
#include "A830Profile.h"
#include <map>
#include <set>
#include <vector>
#include <fstream>
#include <cassert>
#include <cstdio>
static std::map<uint64_t,uint32_t> regs;
static std::vector<std::pair<uint32_t,uint32_t>> writes;
static std::set<uint32_t> reads;
static uint32_t aperture;
static unsigned depth;
static uint64_t key(uint32_t r){return r==A8XX_CP_APERTURE_CNTL_HOST?r:(uint64_t(aperture)<<32)|r;}
static int wr(void *,uint32_t r,uint32_t v){assert(depth);writes.push_back({r,v});if(r==A8XX_CP_APERTURE_CNTL_HOST)aperture=v;regs[key(r)]=v;return 0;}
static int rd(void *,uint32_t r,uint32_t *v){reads.insert(r);*v=regs[key(r)];return 0;}
static int barrier(void *){return 0;}
static void delay(void *,uint32_t){}
static uint64_t now(void *){return 0;}
static void take(void *){assert(!depth);depth=1;}
static void drop(void *){assert(depth==1);depth=0;}
int main(int argc,char **argv){
 assert(argc==2);adreno830_profile_value=A830ProfileAnnibale;
 A830Cp cp;NativeAdrenoRing ring;
 const A830CpIo io={nullptr,wr,rd,barrier,delay,delay,now,take,drop};
 assert(!cp.attach(&io,&ring));
 auto c=A830HwInitDefaults();c.ubwc_mode=5;c.highest_bank_bit=16;c.min_access_length=32;c.llcc_scid=0;
 assert(!cp.hwInit(c)&&!depth&&!aperture);
 std::ofstream f(argv[1]);assert(f.good());
 f<<"/* SPDX-License-Identifier: MIT */\n/* Generated from unchanged A830Cp::hwInit, Annibale 5/16/32, LLCC off. */\n#ifndef ACE6_CP_INIT_WORDS_H\n#define ACE6_CP_INIT_WORDS_H\n#include <stdint.h>\ntypedef struct {uint32_t reg,value;} Ace6CpInitWord;\nstatic const Ace6CpInitWord Ace6CpInitWords[]={\n";
 for(const auto &w:writes){char line[80];std::snprintf(line,sizeof line," {0x%xu,0x%xu},\n",w.first,w.second);f<<line;}
 f<<"};\nstatic const uint32_t Ace6CpInitReads[]={\n";
 for(auto r:reads){char line[40];std::snprintf(line,sizeof line," 0x%xu,\n",r);f<<line;}
 f<<"};\nenum {Ace6CpInitWordCount=sizeof Ace6CpInitWords/sizeof Ace6CpInitWords[0],Ace6CpInitReadCount=sizeof Ace6CpInitReads/sizeof Ace6CpInitReads[0]};\n#endif\n";f.close();
 std::printf("PASS: generated pinned Annibale CP init policy; %zu exact ordered writes, %zu read registers; UBWC=5 bank=16 access=32 LLCC=off; no SQE start or GPU data access\n",writes.size(),reads.size());return 0;
}
