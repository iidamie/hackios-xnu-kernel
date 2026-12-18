#include "Ace6DeviceInfo.h"
int main(){
 auto info=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.facts=&info;p.start();IOUserClient *client=openClient();
 NativeAdrenoAbiParams params{};CHECK(!invoke(client,NativeAdrenoMethodQuery,nullptr,0,&params,sizeof(params))&&params.abi_version==2&&params.max_bo_bytes==0x800000);
 NativeAdrenoAbiDeviceInfo actual{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&actual,sizeof(actual))&&!memcmp(&actual,&info,sizeof(info)));
 CHECK(invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,1,&actual,sizeof(actual))==kIOReturnBadArgument);
 CHECK(invoke(client,NativeAdrenoMethodSubmit,nullptr,0,nullptr,0)==kIOReturnUnsupported);
 CHECK(!client->clientClose());client->release();p.stop();
 Ace6NativeClientIokitReport r{};CHECK(ace6_native_client_iokit_report(&r)&&r.device_info_queries==1&&r.opens==1&&r.closes==1&&!r.active&&!r.lost&&r.finished&&!r.map_calls&&!r.views_created&&r.task_holds==1&&r.task_drops==1);
 CHECK(host_task_refs.load()==0&&host_maps.load()==0&&host_objects.load()==1);
 puts("PASS: actual IOKit/worker/native16 core DeviceInfo, exact board facts/scoped VA and query count, wrong record refusal, no command admission, metadata-only close and full retirement; software framework peers only");
}
