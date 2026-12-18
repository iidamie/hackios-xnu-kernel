#include "LiveV4Leaf.h"
#include "CpBufferLayout.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
alignas(16384) static uint64_t tables[4096];
static struct {
 Ace6LiveLeaf lease;unsigned op,fail,effective,stores,cleans,mmio,busy,stuck,all_ones,clock_stalled,not_ready;
 uint64_t us;
} m;
static int fault(){return ++m.op==m.fail;}
static int ready(void *){return !fault()&&!m.not_ready;}
static int readPte(void *,unsigned index,uint64_t *v){assert(index<4096);if(fault())return -1;*v=tables[index];return 0;}
static int casPte(void *,unsigned index,uint64_t before,uint64_t after){
 assert(Ace6LiveLeafWriteAllowed(&m.lease,index,before,after)&&tables[index]==before);
 const int fail=fault();if(!fail||m.effective){tables[index]=after;m.stores++;}return fail?-1:0;
}
static int barrier(void *,unsigned type){
 if(m.lease.phase==1)assert(type==(m.lease.step==11?Ace6LeafStoreBarrier:Ace6LeafCompletionBarrier));
 else assert(m.lease.phase==3&&type==Ace6LeafCompletionBarrier);
 return fault()?-1:0;
}
static int clean(void *,unsigned offset,unsigned bytes){
 assert(m.lease.phase==3&&m.lease.step==21&&offset==(m.lease.index/512)*4096&&bytes==4096&&tables[m.lease.index]==0);
 const int fail=fault();if(!fail||m.effective)m.cleans++;return fail?-1:0;
}
static int write32(void *,uint32_t off,uint32_t value){
 assert(value==1&&(off==0x20610||off==0x207f0));
 assert(m.lease.phase==1||m.lease.phase==3);
 assert((off==0x20610&&(m.lease.step==12||m.lease.step==23))||(off==0x207f0&&(m.lease.step==13||m.lease.step==24)));
 const int fail=fault();if(!fail||m.effective){m.mmio++;if(off==0x207f0)m.busy=3;}return fail?-1:0;
}
static int read32(void *,uint32_t off,uint32_t *value){
 assert(off==0x207f4);if(fault())return -1;
 *value=m.all_ones?UINT32_MAX:m.stuck?1:m.busy?1:0;if(m.busy)m.busy--;return 0;
}
static uint64_t now(void *){return m.us;}
static int delay(void *,unsigned us){if(!m.clock_stalled)m.us+=us;return fault()?-1:0;}
static const Ace6LiveLeafOps ops={nullptr,ready,readPte,casPte,barrier,clean,write32,read32,now,delay};
static void setup(){
 m={};memset(tables,0,sizeof tables);ArmSmmu4KRange ranges[7]={};
 for(unsigned n=0;n<6;++n){const auto &r=Ace6CpRanges[n];ranges[n]={r.iova,0x940100000ull+r.offset,r.bytes,r.permissions,0,2};}
 ranges[6]=Ace6CoherenceRange(1,0x941004000ull);
 const ArmSmmu4KConfig config={39,36,0x940000000ull,64};ArmSmmu4KResult result={};
 assert(!ArmSmmu4KBuild(&config,ranges,7,tables,8,&result)&&result.table_pages==5&&result.leaf_pages==47);
}
static int insert(){return Ace6LiveLeafBegin(&ops,&m.lease,0x940000000ull,0x941000000ull,0x941004000ull);}
static int run(){if(insert())return -1;assert(!m.cleans&&!Ace6LiveLeafCanReturn(&m.lease));return Ace6LiveLeafRemove(&ops,&m.lease,1);}
int main(){
 setup();uint64_t original[4096];memcpy(original,tables,sizeof tables);
 assert(!run()&&m.lease.phase==4&&m.lease.stores==2&&m.lease.cleans==1&&m.lease.syncs==2&&m.mmio==4&&
  Ace6LiveLeafCanReturn(&m.lease)&&!memcmp(tables,original,sizeof tables));
 const unsigned operations=m.op;unsigned failures=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned n=1;n<=operations;++n){
  setup();m.fail=n;m.effective=effective;assert(run()&&m.lease.phase==5&&!Ace6LiveLeafCanReturn(&m.lease));
  unsigned count=m.op;assert(insert()&&Ace6LiveLeafRemove(&ops,&m.lease,1)&&m.op==count);failures++;
 }
 for(unsigned removal=0;removal<2;++removal)for(unsigned mode=0;mode<3;++mode){
  setup();if(removal)assert(!insert());
  if(mode==0)m.stuck=1;else if(mode==1)m.all_ones=1;else {m.stuck=1;m.clock_stalled=1;}
  assert((removal?Ace6LiveLeafRemove(&ops,&m.lease,1):insert())&&m.lease.phase==5&&!Ace6LiveLeafCanReturn(&m.lease));
 }
 setup();assert(!insert());const unsigned index=m.lease.index;assert(Ace6LiveLeafRemove(&ops,&m.lease,0)&&m.lease.phase==5&&m.stores==1);
 for(unsigned which:{0u,1u,4u}){setup();assert(!insert());assert(!Ace6LiveLeafRemove(&ops,&m.lease,1));
  // Fresh one-shot lease over a foreign initial leaf/guard/V9a descriptor.
  m={};tables[index+which]^=which==4?4:1;assert(insert()&&m.lease.phase==5&&!m.stores);}
 setup();assert(Ace6LiveLeafBegin(&ops,&m.lease,0x940000001ull,0x941000000ull,0x941004000ull)&&!m.op&&Ace6LiveLeafCanReturn(&m.lease));
 setup();assert(Ace6LiveLeafBegin(&ops,&m.lease,0x940000000ull,0x940000000ull,0x941004000ull)&&!m.op);
 setup();m.not_ready=1;assert(insert()&&m.lease.phase==5&&!m.stores);
 printf("PASS: actual native4K initial tables and bounded one-leaf journal; insert has zero table cleans, removal clears/cleans/TLBI-syncs, exact CB0/ASID1 32-bit MMIO, both source guards unchanged; %u operation failures (before/after effective writes) retain without retry, six stuck/all-ones/stalled-clock states, foreign leaves and missing stop refuse; no hardware\n",failures);
 printf("Operations=%u normal-polls=8 table-bytes=32768\n",operations);return 0;
}
