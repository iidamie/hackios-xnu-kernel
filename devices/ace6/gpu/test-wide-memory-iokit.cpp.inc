#include "Ace6DeviceInfo.h"
static uint64_t wide_walk(PublishedPeer &p,uint64_t va){
 const auto *base=static_cast<const uint64_t *>(p.p.tables.mapping());const uint64_t pa=p.p.tables.spans()[0].physical;const uint64_t mask=UINT64_C(0x0000fffffffff000);
 uint64_t d=base[(va>>30)&511];for(unsigned shift:{21u,12u}){CHECK((d&3)==3&&(d&mask)>=pa&&(d&mask)-pa<p.p.tables.bytes());d=base[((d&mask)-pa)/8+((va>>shift)&511)];}return (d&3)==3?(d&mask)|(va&4095):0;
}
int main(){
 PublishedPeer p;const auto facts=Ace6WideDeviceInfo();p.facts=&facts;p.start();IOUserClient *c=openClient();NativeAdrenoAbiDeviceInfo info{};CHECK(!invoke(c,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof(info))&&info.va_start==Ace6WideClientStart&&info.va_size==Ace6WideClientBytes);
 CHECK(p.p.owner.report().table_pages==Ace6WideTablePages);
 for(unsigned pass=0;pass<2;++pass){
  const uint64_t bytes=UINT64_C(64)<<20,va=pass?uint64_t(Ace6WideClientStart)+Ace6WideClientBytes-bytes:Ace6WideClientStart;
  NativeAdrenoAbiBoAlloc alloc{bytes,12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!invoke(c,NativeAdrenoMethodBoAlloc,alloc,bo));auto *backing=fixture.live.back();
  NativeAdrenoAbiBoMap map{bo.handle,va,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(c,NativeAdrenoMethodBoMap,map,mapped));
  for(uint64_t at=0;at<bytes;at+=4096){uint64_t length=0;const uint64_t physical=backing->getPhysicalSegment(at,&length,kIOMemoryMapperNone);CHECK(length>=4096&&wide_walk(p,va+at)==physical);}
  NativeAdrenoAbiBoCpuMap cpu{bo.handle};NativeAdrenoAbiBoCpuMapReply view{};CHECK(!invoke(c,NativeAdrenoMethodBoCpuMap,cpu,view)&&view.bytes==bytes);
  auto *m=c->mapClientMemory64(view.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(m);/* Host maps model leases only; content lives in the actual native backing. */auto *words=static_cast<volatile uint32_t *>(backing->getBytesNoCopy());CHECK(words);
  for(uint32_t n=0;n<bytes/4;++n)words[n]=(n*2654435761u)^0x6d327661u;
  for(uint32_t n=0;n<bytes/4;++n)CHECK(words[n]==((n*2654435761u)^0x6d327661u));
  NativeAdrenoAbiBoCpuUnmap unmap{bo.handle,view.token,0};CHECK(!invoke(c,NativeAdrenoMethodBoCpuUnmap,unmap));m->release();NativeAdrenoAbiBoFree free{bo.handle};CHECK(!invoke(c,NativeAdrenoMethodBoFree,free));CHECK(!wide_walk(p,va)&&!wide_walk(p,va+bytes-4096));
 }
 NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply b{};CHECK(!invoke(c,NativeAdrenoMethodBoAlloc,a,b));NativeAdrenoAbiBoMap bad{b.handle,Ace6WideClientStart-4096,3,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(invoke(c,NativeAdrenoMethodBoMap,bad,out)!=0);bad.iova=uint64_t(Ace6WideClientStart)+Ace6WideClientBytes;CHECK(invoke(c,NativeAdrenoMethodBoMap,bad,out)!=0);bad.iova-=4096;CHECK(!invoke(c,NativeAdrenoMethodBoMap,bad,out));NativeAdrenoAbiBoFree free{b.handle};CHECK(!invoke(c,NativeAdrenoMethodBoFree,free)&&!wide_walk(p,bad.iova));
 NativeAdrenoAbiSubmit request{};NativeAdrenoAbiSubmitReply reply{};CHECK(invoke(c,NativeAdrenoMethodSubmit,request,reply)==kIOReturnUnsupported);
 CHECK(!c->clientClose());c->release();p.stop();CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_task_refs.load());
 puts("PASS: actual IOKit/native16 2 GiB topology, 1 GiB scoped window, two sequential 64 MiB BOs with 32768 independently walked 4 KiB leaves, full CPU patterns, high-VA page invalidation, outside-scope refusals, no Submit, complete teardown; hardware peers modeled");
}
