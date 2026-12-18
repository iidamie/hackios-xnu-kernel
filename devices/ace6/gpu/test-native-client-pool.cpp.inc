#include "NativeAdrenoCpuView.h"
static void pool_view(NativeAdrenoMemory &bo,size_t logical){
 const NativeAdrenoPhysicalSpan *v=nullptr;size_t n=0,bytes=0;
 assert(bo.bytes()==logical&&bo.backingBytes()==((logical+16383)&~size_t(16383)));
 assert(!Ace6NativeAdrenoCpuView(&bo,&v,&n,&bytes)&&n==1&&bytes==bo.backingBytes());
 assert(v[0].offset==0&&v[0].bytes==bytes&&!(v[0].physical&16383));
 assert(bo.spanCount()==1&&bo.spans()[0].bytes==logical&&bo.spans()[0].physical==v[0].physical);
}
int main(){
 legacyNativeMemoryMain();fixture={};attributes.clear();attr_calls=0;
 assert(!NativeAdrenoMemory::reservePool(36,1u<<20));
 const size_t free0=NativeAdrenoMemory::poolFreeBytes();
 std::vector<NativeAdrenoMemory *> objects;size_t used=0;
 const size_t sizes[]={4096,8192,12288,16384,20480,65536};
 for(size_t size:sizes){
  auto *bo=new NativeAdrenoMemory;assert(!bo->allocatePooled(size,36));
  const size_t backing=(size+16383)&~size_t(16383);used+=backing;
  assert(NativeAdrenoMemory::poolFreeBytes()==free0-used);
  // Allocation is not visible until the complete private native page is zero.
  assert(bo->holdForDevice()!=kIOReturnSuccess);
  assert(!bo->finishPooled());pool_view(*bo,size);
  const auto *p=static_cast<const unsigned char *>(bo->mapping());
  for(size_t k=0;k<backing;++k)assert(p[k]==0);
  for(auto *other:objects){
   const uint64_t a=other->cpuSpans()[0].physical,b=bo->cpuSpans()[0].physical;
   assert(a+other->backingBytes()<=b||b+backing<=a);
  }
  objects.push_back(bo);
 }
 // Changing one object's cache attribute never changes a neighbour's page.
 assert(!objects[0]->makeWriteCombined());
 const uint64_t first=objects[0]->spans()[0].physical>>14;
 assert(attributes[first]);
 for(size_t i=1;i<objects.size();++i)assert(!attributes[objects[i]->spans()[0].physical>>14]);
 assert(!objects[0]->holdForDevice()&&objects[0]->release()==kIOReturnBusy);
 assert(!objects[0]->retireAfterQuiescence());
 for(auto *bo:objects){assert(!bo->release());delete bo;}
 objects.clear();assert(NativeAdrenoMemory::poolFreeBytes()==free0&&!attributes[first]);
 // Reuse must erase all 16 KiB, including padding outside the 4 KiB GPU BO.
 NativeAdrenoMemory old,reused,neighbour;
 assert(!old.allocatePooled(4096,36)&&!old.finishPooled());
 const uint64_t pa=old.spans()[0].physical;memset(old.mapping(),0xd7,old.backingBytes());
 assert(!old.release());
 assert(!reused.allocatePooled(4096,36)&&reused.spans()[0].physical==pa&&!reused.finishPooled());
 assert(!neighbour.allocatePooled(4096,36)&&!neighbour.finishPooled());
 const auto *p=static_cast<const unsigned char *>(reused.mapping());
 for(size_t i=0;i<16384;++i)assert(!p[i]);
 assert(neighbour.spans()[0].physical>=pa+16384);
 assert(!reused.release()&&!neighbour.release()&&NativeAdrenoMemory::poolFreeBytes()==free0);
 // The publishing helper refuses malformed CPU spans before descriptor creation.
 NativeAdrenoMemory viewFail;assert(!viewFail.allocatePooled(4096,36)&&!viewFail.finishPooled());
 auto *span=const_cast<NativeAdrenoPhysicalSpan *>(viewFail.cpuSpans());
 const auto original=*span;const NativeAdrenoPhysicalSpan *v=nullptr;size_t count=0,view_bytes=0;
 for(unsigned bad=0;bad<5;++bad){
  *span=original;
  if(bad==0)span->offset=4096;
  if(bad==1)span->bytes=4096;
  if(bad==2)span->physical+=4096;
  if(bad==3)span->physical=UINT64_MAX-16383;
  if(bad==4)span->bytes=32768;
  assert(Ace6NativeAdrenoCpuView(&viewFail,&v,&count,&view_bytes)&&!v&&!count&&!view_bytes);
 }
 *span=original;
 assert(Ace6NativeAdrenoCpuView(nullptr,&v,&count,&view_bytes));
 assert(Ace6NativeAdrenoCpuView(&viewFail,nullptr,&count,&view_bytes));
 assert(Ace6NativeAdrenoCpuView(&viewFail,&v,nullptr,&view_bytes));
 assert(Ace6NativeAdrenoCpuView(&viewFail,&v,&count,nullptr));
 assert(!viewFail.release());
 // Metadata failures unwind the complete reserved native extent.
 for(unsigned allocation=1;allocation<=2;++allocation){
  fixture.metadata_fail_call=fixture.metadata_calls+allocation;
  NativeAdrenoMemory fail;assert(fail.allocatePooled(4096,36)==kIOReturnNoMemory);
  fixture.metadata_fail_call=0;assert(!fail.backed()&&!fail.release());
  assert(NativeAdrenoMemory::poolFreeBytes()==free0);
 }
 NativeAdrenoMemory zeroFail;assert(!zeroFail.allocatePooled(4096,36));
 fixture.cache_fail_call=fixture.cache_calls+1;
 assert(zeroFail.finishPooled()==kIOReturnIOError&&zeroFail.holdForDevice()!=kIOReturnSuccess);
 fixture.cache_fail_call=0;assert(!zeroFail.release()&&NativeAdrenoMemory::poolFreeBytes()==free0);
 // Same whole-page isolation remains after one global pool WC conversion.
 assert(!NativeAdrenoMemory::writeCombinePool());
 const unsigned calls=fixture.cache_calls;
 NativeAdrenoMemory wcA,wcB;assert(!wcA.allocatePooled(4096,36)&&!wcA.finishPooled());
 assert(!wcB.allocatePooled(4096,36)&&!wcB.finishPooled());
 assert(!wcA.makeWriteCombined()&&!wcB.makeWriteCombined());
 pool_view(wcA,4096);pool_view(wcB,4096);
 assert(wcA.spans()[0].physical/16384!=wcB.spans()[0].physical/16384&&fixture.cache_calls==calls);
 assert(!wcA.release()&&!wcB.release()&&NativeAdrenoMemory::poolFreeBytes()==free0);
 puts("PASS: native16 pool: six 4KiB-granular BO sizes, exclusive whole-page CPU views, full padding zero on reuse, neighbour cache isolation, nine malformed/null CPU view refusals, both metadata allocation failures, zero-publication failure and WC pool; logical GPU spans unchanged; no hardware");
 return 0;
}
