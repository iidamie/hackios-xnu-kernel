#include "NativeLiveV4Leaf.h"
static void clearRetainedFixture(){for(auto *d:std::vector<IOBufferMemoryDescriptor *>(fixture.live))d->release();for(void *p:std::vector<void *>(fixture.metadata))fixtureMetadataFree(p);fixture={};attributes.clear();attr_calls=0;}
static unsigned parent_writes;
static int parent_ready(void *){return 1;}
static int parent_write(void *,uint32_t off,uint32_t value){assert((off==0x20610||off==0x207f0)&&value==1);parent_writes++;return 0;}
static int parent_read(void *,uint32_t off,uint32_t *value){assert(off==0x207f4);*value=0;return 0;}
static uint64_t parent_now(void *){return 0;}
static int parent_delay(void *,unsigned){return 0;}
static void initial_tables(NativeAdrenoMemory &t,Ace6CoherenceSourcePages &p){
 assert(!t.allocate(32768,36,true,32768)&&!t.writeCombined());ArmSmmu4KRange r[7]={};
 for(unsigned n=0;n<6;++n){const auto &x=Ace6CpRanges[n];r[n]={x.iova,0x940100000ull+x.offset,x.bytes,x.permissions,0,2};}
 r[6]=Ace6CoherenceRange(1,p.memory(1).spans()[0].physical);
 const ArmSmmu4KConfig config={39,36,t.spans()[0].physical,64};ArmSmmu4KResult result={};
 assert(!ArmSmmu4KBuild(&config,r,7,static_cast<uint64_t *>(t.mapping()),8,&result)&&result.leaf_pages==47);
 assert(!t.publishForDevice(0,32768,false)&&!t.holdForDevice());
}
int main(){
 for(unsigned fail=0;fail<2;++fail){
  fixture={};attributes.clear();attr_calls=0;parent_writes=0;
  Ace6CoherenceSourcePages p;NativeAdrenoMemory t;assert(!p.prepare()&&!p.markMapAttempt()&&!p.fillAndCleanV4());initial_tables(t,p);
  Ace6LiveLeaf s={};Ace6LiveLeafOps parent={};parent.ready=parent_ready;parent.write32=parent_write;parent.read32=parent_read;parent.now_us=parent_now;parent.delay_us=parent_delay;
  Ace6NativeLiveV4Leaf binding={&t,&p,&s,parent};const auto ops=Ace6NativeLiveOps(&binding);
  const unsigned calls=fixture.cache_calls;
  assert(!Ace6LiveLeafBegin(&ops,&s,t.spans()[0].physical,p.memory(0).spans()[0].physical,p.memory(1).spans()[0].physical));
  assert(fixture.cache_calls==calls&&!s.cleans&&s.stores==1&&parent_writes==2);
  if(fail)fixture.cache_fail_call=fixture.cache_calls+1;
  const int rc=Ace6LiveLeafRemove(&ops,&s,1);
  if(fail){assert(rc&&s.phase==5&&!Ace6LiveLeafCanReturn(&s));p.quarantine();t.quarantine();clearRetainedFixture();continue;}
  assert(!rc&&s.phase==4&&s.stores==2&&s.cleans==1&&fixture.cache_calls>calls&&parent_writes==4);
  // Leaf journal retired, but V9a is still mapped and both owners stay held.
  assert(!p.canReturn()&&t.deviceReferences()==1);
  for(unsigned r=0;r<8;++r)assert(!p.dirtyV9(r));
  // Simulated surrounding context teardown, not a hardware/controller proof.
  memset(t.mapping(),0,32768);assert(!t.publishForDevice(0,32768,false));assert(!parent_write(nullptr,0x20610,1)&&!parent_write(nullptr,0x207f0,1));
  assert(!p.finish(1,1,1)&&!t.retireAfterQuiescence()&&!t.release()&&p.canReturn());no_live();
 }
 puts("PASS: native16 table/source owners with actual atomic leaf CAS and native cache helper; insert performs zero cache maintenance, removal cleans the exact table page; cleanup cache failure retains; V9a/source ownership remains after V4 leaf retirement; controller teardown simulated, no hardware");return 0;
}
