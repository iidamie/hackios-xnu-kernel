#include "Ace6DeviceInfo.h"
static void render_capacity(bool expanded){
 Ace6TurnipSubmitCapture capture;CHECK(capture.enableBacking(expanded?2097152:524288));
 auto facts=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.facts=&facts;p.capture=&capture;p.start();auto *client=openClient();
 NativeAdrenoAbiBoAlloc a{1048576,12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo));
 auto *data=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());data[0]=Ace6FrozenNopIb::header();data[1]=0;
 NativeAdrenoAbiBoMap m{bo.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,mapped));
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo.handle,0x800000,8};NativeAdrenoAbiSubmitReply out{0xabcd};const auto status=invoke(client,NativeAdrenoMethodSubmit,in,out);CHECK(out.fence==0xabcd);
 if(expanded){CHECK(status==kIOReturnUnsupported&&capture.valid&&capture.backing_valid&&capture.backing_bytes==1048576&&capture.bo_count==1&&capture.words[0]==data[0]&&capture.zeroRunBytes(64)==1048512&&capture.exportLogBytes()==150);}
 else CHECK(status==kIOReturnNoResources&&capture.code==6&&!capture.valid&&!capture.backing_valid);
 NativeAdrenoAbiBoFree free{bo.handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));CHECK(!client->clientClose());client->release();p.stop();CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_maps.load()&&!host_task_refs.load());
}
int main(){for(bool expanded:{false,true}){pid_t child=fork();CHECK(child>=0);if(!child){render_capacity(expanded);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual IOKit/native16 1 MiB complete immutable-observation capture in explicit 2 MiB profile; prior 512 KiB refusal retained, zero-run export 150-byte estimate, read-only BO accepted, unchanged fence output and balanced retirement; no GPU execution");}
