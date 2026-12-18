#include "Ace6DeviceInfo.h"
static void leased_publication(bool fault=false){
 PublishedPeer p;const auto facts=Ace6WideDeviceInfo();p.facts=&facts;p.leased_clients=true;p.start();
 IOUserClient *a=nullptr,*b=nullptr,*extra=nullptr;
 host_task=reinterpret_cast<void *>(2);
 CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,&a)&&a);
 NativeAdrenoAbiDeviceInfo ia{},ib{};CHECK(!invoke(a,15,nullptr,0,&ia,sizeof ia)&&ia.va_size==0x400000);
 uint64_t ha=0;auto ca=ownBo(a,&ha); // CPU lease and descriptor belong to task 2.
 NativeAdrenoAbiBoMap wrong{ha,ia.va_start+ia.va_size,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};
 CHECK(invoke(a,3,wrong,mapped)==kIOReturnBadArgument);wrong.iova=ia.va_start;CHECK(!invoke(a,3,wrong,mapped));
 auto *ma=a->mapClientMemory64(ca.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(ma);
 host_task=reinterpret_cast<void *>(3);
 CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,&b)&&b);
 CHECK(!invoke(b,15,nullptr,0,&ib,sizeof ib)&&ib.va_start!=ia.va_start&&ib.va_size==ia.va_size);
 CHECK(invoke(a,15,nullptr,0,&ia,sizeof ia)==kIOReturnNotPermitted);
 CHECK(g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,&extra)==kIOReturnBusy&&!extra);
 uint64_t hb=0;auto cb=ownBo(b,&hb);wrong={hb,ia.va_start,3,0,2,0};
 CHECK(invoke(b,3,wrong,mapped)==kIOReturnBadArgument);wrong.iova=ib.va_start;CHECK(!invoke(b,3,wrong,mapped));
 auto *mb=b->mapClientMemory64(cb.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mb);
 // The old diagnostic port can coexist, without consuming either lease slot.
 IOUserClient *normal=openClient();CHECK(leasedCount()==2&&g.active&&g.leased_peak==2);
 NativeAdrenoAbiSubmit request{};NativeAdrenoAbiSubmitReply reply{};CHECK(invoke(b,5,request,reply)==kIOReturnUnsupported);
 if(fault){
  host_unmap_fail=true;host_task=reinterpret_cast<void *>(2);CHECK(a->clientClose()!=0&&get(&g.lost));
  CHECK(g.leased_pool.live()==2&&leasedCount()==2&&host_maps.load()==2&&host_task_refs.load()>0);
  p.stop(false);_exit(0); // Both complete sessions and all views remain owned.
 }
 host_task=reinterpret_cast<void *>(2);CHECK(!a->clientClose());CHECK(leasedCount()==1&&g.leased_pool.live()==1);
 CHECK(invoke(a,15,nullptr,0,&ia,sizeof ia)==kIOReturnNotReady);a->release();ma->release();
 host_task=reinterpret_cast<void *>(3);CHECK(!invoke(b,15,nullptr,0,&ib,sizeof ib)&&mb->getAddress());
 CHECK(!b->clientDied());b->release();mb->release();CHECK(!normal->clientClose());normal->release();
 p.stop();CHECK(g.leased_pool.canReturn()&&g.leased_opens==2&&g.leased_closes==2&&g.leased_deaths==1&&host_maps.load()==0&&host_task_refs.load()==0);
 puts("PASS: two leased IOKit ports with distinct authenticated tasks/windows, independent close, task mismatch refusal, bounded capacity, stale ports, legacy coexistence, client death and complete retirement; software peers only");
}
