/* SPDX-License-Identifier: MIT */
#include "A830Cp.h"
#include "A830Regs.h"
#include "A830Profile.h"
#include "CpInitLease.h"
#include <cassert>
#include <cstdio>
#include <map>
static struct {
 Ace6CpInitLease s;
 std::map<uint64_t,uint32_t> regs;
 unsigned op,fail,effective,depth,stuck;
 uint32_t aperture;
 uint64_t us;
} m;
static int tick(){return ++m.op==m.fail;}
static uint64_t key(uint32_t r){return r==A8XX_CP_APERTURE_CNTL_HOST?r:(uint64_t(m.aperture)<<32)|r;}
static int rawRead(void *,uint32_t r,uint32_t *v){
 if(tick())return -1;*v=m.regs[key(r)];return 0;
}
static int rawWrite(void *,uint32_t r,uint32_t v){
 int fail=tick();if(fail&&!m.effective)return -1;
 if(r==A8XX_CP_APERTURE_CNTL_HOST)m.aperture=v;m.regs[key(r)]=v;
 if(r==A8XX_RBBM_GBIF_HALT)m.regs[key(A8XX_RBBM_GBIF_HALT_ACK)]=m.stuck==1?0:(m.stuck==4?UINT32_MAX:v);
 if(r==A8XX_GBIF_HALT)m.regs[key(A8XX_GBIF_HALT_ACK)]=m.stuck==2&&v==1?0:(m.stuck==3&&v==2?0:(m.stuck==5?UINT32_MAX:v));
 return fail?-1:0;
}
static int rawBarrier(void *){return tick()?-1:0;}
static uint64_t now(void *){return m.us;}
static int delay(void *,uint32_t us){m.us+=us;return tick()?-1:0;}
static const Ace6CpControlOps ops={nullptr,rawRead,rawWrite,rawBarrier,now,delay};
static int wr(void *,uint32_t r,uint32_t v){assert(m.depth);return Ace6CpControlWrite(&ops,&m.s,r,v);}
static int rd(void *,uint32_t r,uint32_t *v){return Ace6CpControlRead(&ops,&m.s,r,v);}
static int barrier(void *){return Ace6CpControlBarrier(&ops,&m.s);}
static void sleep(void *,uint32_t us){m.us+=us;}
static void take(void *){assert(!m.depth);m.depth=1;}
static void drop(void *){assert(m.depth==1);m.depth=0;}
static void setup(unsigned upper){m={};m.regs[A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0]=upper;}
static int run(){
 if(Ace6CpInitBegin(&m.s,1))return -1;adreno830_profile_value=A830ProfileAnnibale;
 A830Cp cp;NativeAdrenoRing ring;A830CpIo io={nullptr,wr,rd,barrier,sleep,sleep,now,take,drop};
 assert(!cp.attach(&io,&ring));auto c=A830HwInitDefaults();c.ubwc_mode=5;c.highest_bank_bit=16;c.min_access_length=32;c.llcc_scid=0;
 int rc=cp.hwInit(c);if(Ace6CpInitComplete(&m.s,rc))return -1;return Ace6CpInitStop(&ops,&m.s);
}
int main(){
 unsigned total=0;
 for(uint32_t upper:{0u,0xa5a500c0u}){
  setup(upper);assert(!run()&&m.s.init_index==193&&m.s.init_done&&m.s.stop_done&&m.s.gx_ack==1&&m.s.client_ack==1&&m.s.arb_ack==2&&!m.aperture&&!m.depth);
  assert(m.regs[A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0]==((upper&~255u)|0x20));
  assert(!Ace6CpInitCanReturn(&m.s)&&Ace6CpInitFinish(&m.s,0,1)&&Ace6CpInitFinish(&m.s,1,0));
  assert(!Ace6CpInitFinish(&m.s,1,1)&&Ace6CpInitCanReturn(&m.s));unsigned count=m.op;
  for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
   setup(upper);m.fail=n;m.effective=effect;assert(run()&&m.s.phase==4&&!m.depth&&!m.s.armed&&!Ace6CpInitCanReturn(&m.s)&&!Ace6CpInitPrepareReturn(&m.s));
   unsigned ops=m.op;assert(Ace6CpInitBegin(&m.s,1)&&Ace6CpInitStop(&::ops,&m.s)&&m.op==ops);total++;
  }
 }
 for(unsigned stuck=1;stuck<=5;++stuck){setup(0);m.stuck=stuck;assert(run()&&m.s.phase==4&&!m.s.stop_done&&!Ace6CpInitCanReturn(&m.s));}
 setup(0);assert(Ace6CpInitBegin(&m.s,0)&&!m.op);assert(Ace6CpInitPrepareReturn(&m.s)&&Ace6CpInitBegin(&m.s,1));
 setup(0);assert(!Ace6CpInitBegin(&m.s,1));assert(Ace6CpControlWrite(&ops,&m.s,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_START)&&!m.op&&m.s.denied==1);
 setup(0);assert(!Ace6CpInitBegin(&m.s,1));assert(Ace6CpControlWrite(&ops,&m.s,A8XX_CP_APERTURE_CNTL_HOST,1)&&!m.op);
 printf("PASS: actual pinned A830Cp hwInit through exact 193-write policy; two inherited counter profiles, %u operation failures permanently retained; five GX/client/arbiter timeout/all-ones controls, strict SQE/GBIF stop and map/OOB finish prerequisites; SQE START and reordered/wrong writes refused before I/O; no hardware\n",total);return 0;
}
