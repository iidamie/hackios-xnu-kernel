#include "Ace6DeviceInfo.h"
static void capture_copy_case(bool expanded){
 Ace6TurnipSubmitCapture capture;CHECK(!capture.enableBacking(Ace6TurnipSubmitCapture::MaxBacking+4096));CHECK(capture.enableBacking(expanded?524288:262144));
 auto facts=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.facts=&facts;p.capture=&capture;p.start();auto *client=openClient();
 const uint32_t sizes[]={32768,131072,16384,65536,65536,16384};NativeAdrenoAbiBoAllocReply bo[6]{};uint64_t va=0x800000;
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoAlloc a{sizes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));
  auto *data=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());if(n==3)for(unsigned j=0;j<4096;++j)data[1024+j]=0xa6c00000u^(j*0x9e3779b9u);
  if(n==5){data[0]=Ace6FrozenNopIb::header();data[1]=0;}
  NativeAdrenoAbiBoMap m{bo[n].handle,va,(n==1||n==2||n==5)?1u:3u,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,out));va+=sizes[n];}
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,0x84c000,8};NativeAdrenoAbiSubmitReply out{0xabcd};const auto status=invoke(client,NativeAdrenoMethodSubmit,in,out);CHECK(out.fence==0xabcd);
 if(expanded){CHECK(status==kIOReturnUnsupported&&capture.valid&&capture.backing_valid&&capture.backing_bytes==327680&&capture.bo_count==6&&capture.exportLogBytes()<=61440);
  const auto *p=capture.backing+capture.backing_offsets[3];for(unsigned j=0;j<65536/4;++j){uint32_t v=0;memcpy(&v,p+j*4,4);CHECK(v==(j>=1024&&j<5120?(0xa6c00000u^((j-1024)*0x9e3779b9u)):0u));}
 }else CHECK(status==kIOReturnNoResources&&capture.code==6&&!capture.valid&&!capture.backing_valid);
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}
 CHECK(!client->clientClose());client->release();p.stop();CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_maps.load()&&!host_task_refs.load());
}
int main(){for(bool expanded:{false,true}){pid_t child=fork();CHECK(child>=0);if(!child){capture_copy_case(expanded);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual native16/IOKit six-BO copy capture; old 256 KiB bound retained, explicit 512 KiB profile captures 320 KiB with read-only internals and 16 KiB patterned source; encoded export within 60 KiB; no GPU execution or fence success");}
