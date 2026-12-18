#include "CoherenceSourcePages.h"
static void clearRetainedFixture(){for(auto *d:std::vector<IOBufferMemoryDescriptor *>(fixture.live))d->release();for(void *p:std::vector<void *>(fixture.metadata))fixtureMetadataFree(p);fixture={};attributes.clear();attr_calls=0;}
int main(){
 {fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;assert(!p.prepare()&&!p.canReturn());
  assert(!p.memory(0).writeCombined()&&!p.memory(1).writeCombined()&&p.memory(0).deviceReferences()==1);
  assert(!p.cancelBeforeMap()&&p.canReturn());no_live();}
 {fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;assert(!p.prepare()&&!p.markMapAttempt()&&p.cancelBeforeMap());
  assert(!p.fillAndCleanV4());const unsigned calls=fixture.cache_calls;
  for(unsigned round=0;round<8;++round){assert(!p.dirtyV9(round));assert(fixture.cache_calls==calls);}
  assert(p.dirtyV9(8)&&!p.finish(1,1,1)&&p.canReturn()&&p.paddingChecked()==24576);no_live();}
 for(unsigned which=0;which<3;++which){fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;
  assert(!p.prepare()&&!p.markMapAttempt()&&!p.fillAndCleanV4());for(unsigned r=0;r<8;++r)assert(!p.dirtyV9(r));
  assert(p.finish(which!=0,which!=1,which!=2)&&p.phase()==5&&!p.canReturn());clearRetainedFixture();}
 for(unsigned which=0;which<2;++which){fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;
  assert(!p.prepare()&&!p.markMapAttempt()&&!p.fillAndCleanV4());for(unsigned r=0;r<8;++r)assert(!p.dirtyV9(r));
  static_cast<uint8_t *>(p.memory(which).mapping())[4096]^=1;assert(p.finish(1,1,1)&&!p.canReturn());clearRetainedFixture();}
 {fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;fixture.allocation_fail=true;
  assert(p.prepare()&&p.canReturn());no_live();}
 {fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;assert(!p.prepare()&&!p.markMapAttempt());
  fixture.cache_fail_call=fixture.cache_calls+1;assert(p.fillAndCleanV4()&&p.phase()==5&&!p.canReturn());clearRetainedFixture();}
 {fixture={};attributes.clear();attr_calls=0;Ace6CoherenceSourcePages p;assert(!p.prepare()&&!p.markMapAttempt()&&!p.fillAndCleanV4());
  for(unsigned r=0;r<8;++r)assert(!p.dirtyV9(r));fixture.cache_fail_call=fixture.cache_calls+1;
  assert(p.finish(1,1,1)&&p.phase()==5&&!p.canReturn());clearRetainedFixture();}
 puts("PASS: actual native16 cached source owner; two distinct 16KiB WB allocations, initial/V4 cleaning only, zero maintenance in eight dirty V9a rounds; 24KiB guards checked after stop/unmap/TLBI; premature cleanup and guard corruption retain; no hardware");return 0;
}
