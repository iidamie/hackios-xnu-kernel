#include "Ace6DeviceInfo.h"
static void capture_case(unsigned kind){
 auto info=Ace6DiagnosticDeviceInfo();Ace6TurnipSubmitCapture capture;PublishedPeer p;p.facts=&info;p.capture=&capture;p.start();
 auto *client=openClient();NativeAdrenoAbiDeviceInfo facts{};
 CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
 NativeAdrenoAbiBoAlloc alloc{131072,12,0};NativeAdrenoAbiBoAllocReply bo{};
 CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,alloc,bo));
 auto *data=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 data[1]=0x70000000;data[2]=0x12345678;
 NativeAdrenoAbiBoMap map{bo.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};
 if(kind!=10)CHECK(!invoke(client,NativeAdrenoMethodBoMap,map,mapped));
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={bo.handle,0x800004,8};
 switch(kind){
  case 1:request.buffer_count=0;break;case 2:request.buffer_count=9;break;
  case 3:request.reserved=1;break;case 4:request.queue=1;break;
  case 5:request.wait_fence=1;break;case 6:request.wait_timeout_ns=1;break;
  case 7:request.buffers[0].handle++;break;case 8:request.buffers[0].iova=0x7ffffc;break;
  case 9:request.buffers[0].iova=0x81fffc;break;case 11:request.buffers[0].bytes=65540;break;
  case 12:request.buffers[0].bytes=0;break;case 13:request.buffers[0].iova++;break;
  case 14:request.buffer_count=2;request.buffers[1]={bo.handle,0x800004,8};break;
  default:break;
 }
 const auto writes=p.p.adapter.report().writes32+p.p.adapter.report().writes64;
 NativeAdrenoAbiSubmitReply reply{0xfeedface};const auto result=invoke(client,NativeAdrenoMethodSubmit,request,reply);
 CHECK(reply.fence==0xfeedface&&capture.attempts==1);
 CHECK(p.p.adapter.report().writes32+p.p.adapter.report().writes64==writes);
 if(kind==0||kind==14){CHECK(result==kIOReturnUnsupported&&capture.valid&&!capture.code&&capture.bo_count==1&&capture.ib_count==request.buffer_count);
  CHECK(capture.words[0]==data[1]&&capture.words[1]==data[2]);data[1]=0;CHECK(capture.words[0]!=data[1]);
 }else CHECK(result==kIOReturnBadArgument&&!capture.valid&&capture.code);
 CHECK(invoke(client,NativeAdrenoMethodSubmit,request,reply)==kIOReturnUnsupported&&capture.attempts==2&&reply.fence==0xfeedface);
 NativeAdrenoAbiWaitFence wait{1,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnUnsupported);
 NativeAdrenoAbiBoFree drop{bo.handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));
 CHECK(!client->clientClose());client->release();p.stop();
 CHECK(!host_maps.load()&&!host_task_refs.load()&&host_objects.load()==1);
}
static void mutation_case(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
 NativeAdrenoRing ring;NativeAdrenoSubmit submit;NativeAdrenoUserClient core;
 CHECK(!submit.attach(p.owner.vm(),&ring));CHECK(!core.open(2,p.owner.vm(),&submit,&ring,39,36,256));CHECK(!core.setScope(0,0x800000,0x800000));
 NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply b{};CHECK(!core.allocBo(&a,&b));
 NativeAdrenoAbiBoMap m{b.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!core.mapBo(&m,&out));
 auto *data=static_cast<uint32_t *>(core.memoryOf(b.handle)->mapping());data[0]=0x70000000;
 Ace6CaptureMapping maps[256]{};maps[core.tokenOf(b.handle)-1]={b.handle,0x800000,4096};
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={b.handle,0x800000,4};Ace6TurnipSubmitCapture capture;
 CHECK(capture.observe(core,*p.owner.vm(),in,maps,[](void *v){++*static_cast<uint32_t *>(v);},data)==kIOReturnBadArgument&&capture.code==5&&!capture.valid);
 NativeAdrenoAbiBoFree free{b.handle};CHECK(!core.freeBo(&free));CHECK(!core.close());CHECK(!submit.detach());
 p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();
}
int main(){
 for(unsigned n=0;n<16;++n){pid_t child=fork();CHECK(child>=0);if(!child){if(n==15)mutation_case();else capture_case(n);std::fflush(stdout);_exit(0);}
  int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: real IOKit/native16 capture path; single/multiple IB snapshots, 13 request refusals, changed second read, unchanged fence output, no submit-time MMIO, balanced service/task/BO retirement; no GPU execution");
}
