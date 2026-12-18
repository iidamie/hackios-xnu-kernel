#include "Ace6DeviceInfo.h"
static void query_device(IOUserClient *client,const NativeAdrenoAbiDeviceInfo &info){
 NativeAdrenoAbiParams params{};CHECK(!invoke(client,NativeAdrenoMethodQuery,nullptr,0,&params,sizeof(params))&&params.max_bo_bytes==0x800000);
 NativeAdrenoAbiDeviceInfo out{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&out,sizeof(out))&&!memcmp(&out,&info,sizeof(out)));
}
int main(){
 auto info=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.facts=&info;p.start();
 auto *client=openClient();query_device(client,info);CHECK(!client->clientClose());client->release();
 client=openClient();query_device(client,info);
 for(uint64_t bytes:{65536u,131072u,16384u}){
  NativeAdrenoAbiBoAlloc a{bytes,12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo));
  NativeAdrenoAbiBoMap map{bo.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,map,mapped));
  NativeAdrenoAbiMetadata meta{};meta.handle=bo.handle;meta.bytes=6;memcpy(meta.text,"global",6);CHECK(!invoke(client,NativeAdrenoMethodSetMetadata,meta));
  NativeAdrenoAbiMetadata fetched{};CHECK(!invoke(client,NativeAdrenoMethodGetMetadata,meta,fetched)&&fetched.bytes==6&&!memcmp(fetched.text,"global",6));
  NativeAdrenoAbiBoCpuMap cm{bo.handle};NativeAdrenoAbiBoCpuMapReply cpu{};CHECK(!invoke(client,NativeAdrenoMethodBoCpuMap,cm,cpu));
  auto *view=client->mapClientMemory64(cpu.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(view);
  IOMemoryDescriptor *d=nullptr;IOOptionBits options=0;CHECK(!client->clientMemoryForType(cpu.token,&options,&d));auto *lookup=d->createMappingInTask(current_task(),view->getAddress(),kIOMapAnywhere|kIOMapReference);CHECK(lookup==view);lookup->release();d->release();
  NativeAdrenoAbiBoCpuUnmap drop{bo.handle,cpu.token,0};CHECK(!invoke(client,NativeAdrenoMethodBoCpuUnmap,drop));view->release();
  NativeAdrenoAbiBoFree free{bo.handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));
 }
 CHECK(!client->clientClose());client->release();p.stop();
 Ace6NativeClientIokitReport r{};CHECK(ace6_native_client_iokit_report(&r)&&r.opens==2&&r.closes==2&&r.device_info_queries==2&&r.bo_allocs==3&&r.bo_maps==3&&r.bo_frees==3&&r.submit_attempts==0&&r.views_created==r.views_closed&&r.task_holds==r.task_drops&&!r.lost);
 CHECK(host_maps.load()==0&&host_task_refs.load()==0&&host_objects.load()==1);
 puts("PASS: actual IOKit/native16 lifecycle for enumeration then device reopen, scoped facts, 3 BO/map/metadata/CPU-view/unmap/free cycles and complete service/root cleanup; zero submit attempts; software framework peers only");
}
