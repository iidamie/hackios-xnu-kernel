// SPDX-License-Identifier: MIT
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <unistd.h>
#include <dlfcn.h>
#include "NativeAdrenoABI.h"
#include "LeasedClientWire.h"
#include "MixedMetalLeaseRoundProbe.h"
static kern_return_t call(io_connect_t c,uint32_t method,const void *in,size_t ni,void *out,size_t no){
 size_t bytes=no;const auto status=IOConnectCallStructMethod(c,method,in,ni,out,&bytes);
 return !status&&bytes!=no?kIOReturnBadArgument:status;
}
int main(int argc,char **argv){
 if(argc!=4)return 1;
 const unsigned round=unsigned(std::atoi(argv[3]));if(round>=4)return 1;
 const int commands=std::atoi(argv[1]),replies=std::atoi(argv[2]);
 io_service_t service=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));
 if(!service)return 2;io_connect_t c=0;
 const auto opened=IOServiceOpen(service,mach_task_self(),ACE6_LEASED_CLIENT_TYPE,&c);IOObjectRelease(service);
 if(opened||!c)return 3;
 NativeAdrenoAbiDeviceInfo info{};
 if(call(c,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof info)||info.va_start!=0x54000000||info.va_size!=0x400000)return 4;
 uint64_t handles[2]{},addresses[2]{};uint32_t tokens[2]{};
 for(unsigned n=0;n<2;++n){
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};
  if(call(c,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&bo,sizeof bo))return 5;
  handles[n]=bo.handle;
  NativeAdrenoAbiBoMap map{bo.handle,info.va_start+n*16384,n?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply mapped{};
  if(call(c,NativeAdrenoMethodBoMap,&map,sizeof map,&mapped,sizeof mapped))return 6;
  NativeAdrenoAbiBoCpuMap cpu{bo.handle};NativeAdrenoAbiBoCpuMapReply view{};
  if(call(c,NativeAdrenoMethodBoCpuMap,&cpu,sizeof cpu,&view,sizeof view))return 7;
  mach_vm_address_t address=0;mach_vm_size_t bytes=0;
  if(IOConnectMapMemory64(c,view.token,mach_task_self(),&address,&bytes,kIOMapAnywhere|kIOMapWriteCombineCache)||bytes!=16384||!address)return 8;
  tokens[n]=view.token;addresses[n]=address;
 }
 auto *code=reinterpret_cast<volatile uint32_t *>(addresses[0]);
 auto *words=reinterpret_cast<volatile uint32_t *>(addresses[1]);
 for(unsigned n=0;n<4096;++n){code[n]=0;words[n]=0;}
 code[0]=0x703d8003;code[1]=uint32_t(info.va_start+16384+4096);code[2]=0;code[3]=(0xa1790001u+round);
 __sync_synchronize();
 NativeAdrenoAbiSubmit submit{};submit.buffer_count=1;submit.buffers[0]={handles[0],info.va_start,16};
 NativeAdrenoAbiSubmitReply submitted{};
 if(call(c,NativeAdrenoMethodSubmit,&submit,sizeof submit,&submitted,sizeof submitted)||submitted.fence!=54+3*round)return 9;
 Ace6MixedMessage message{uint32_t(getpid()),1,uint32_t(submitted.fence),0},go{};
 if(!ace6_mixed_transfer(replies,&message,sizeof message,true)||
  !ace6_mixed_transfer(commands,&go,sizeof go,false)||go.stage!=2)return 10;
 // Retain ownership after the hardware write until Metal attempts admission.
 // The parent accepts the test only with a measured nonzero Turnip Busy trace.
 if(usleep(500000))return 11;
 NativeAdrenoAbiWaitFence wait{submitted.fence,100000000};
 if(call(c,NativeAdrenoMethodWaitFence,&wait,sizeof wait,nullptr,0))return 12;
 __sync_synchronize();
 for(unsigned n=0;n<4096;++n)if(words[n]!=(n==1024?(0xa1790001u+round):0u))return 13;
 for(unsigned n=0;n<2;++n){
  if(IOConnectUnmapMemory64(c,tokens[n],mach_task_self(),addresses[n]))return 14;
  NativeAdrenoAbiBoCpuUnmap unmap{handles[n],tokens[n],0};NativeAdrenoAbiBoFree drop{handles[n]};
  if(call(c,NativeAdrenoMethodBoCpuUnmap,&unmap,sizeof unmap,nullptr,0)||
   call(c,NativeAdrenoMethodBoFree,&drop,sizeof drop,nullptr,0))return 15;
 }
 if(IOServiceClose(c))return 16;
 message.stage=3;message.words=4096;
 return ace6_mixed_transfer(replies,&message,sizeof message,true)?0:17;
}
