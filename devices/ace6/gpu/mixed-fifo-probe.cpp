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
#include "MixedMetalFifoProbe.h"
static unsigned last_status;
static kern_return_t call(io_connect_t c,uint32_t method,const void *in,size_t ni,void *out,size_t no){
 size_t bytes=no;const auto status=IOConnectCallStructMethod(c,method,in,ni,out,&bytes);
 last_status=unsigned(!status&&bytes!=no?kIOReturnBadArgument:status);return last_status;
}
int main(int argc,char **argv){
 if(argc!=5)return 1;
 const unsigned role=unsigned(std::atoi(argv[4]));if(role>1)return 1;
 const auto fail=[&](unsigned stage,unsigned detail=0){ace6_fifo_parent_failure(stage,role,last_status,detail);return int(stage);};
 const unsigned round=unsigned(std::atoi(argv[3]));if(round>=4)return 1;
 const int commands=std::atoi(argv[1]),replies=std::atoi(argv[2]);
 io_service_t service=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));
 if(!service)return fail(2);io_connect_t c=0;
 const auto opened=IOServiceOpen(service,mach_task_self(),ACE6_LEASED_CLIENT_TYPE,&c);IOObjectRelease(service);
 if(opened||!c){last_status=unsigned(opened);return fail(3);}
 NativeAdrenoAbiDeviceInfo info{};
 if(call(c,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof info)||info.va_start!=(role?0x54800000u:0x54000000u)||info.va_size!=0x400000)return fail(4);
 uint64_t handles[2]{},addresses[2]{};uint32_t tokens[2]{};
 for(unsigned n=0;n<2;++n){
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};
  if(call(c,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&bo,sizeof bo))return fail(5);
  handles[n]=bo.handle;
  NativeAdrenoAbiBoMap map{bo.handle,info.va_start+n*16384,n?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply mapped{};
  if(call(c,NativeAdrenoMethodBoMap,&map,sizeof map,&mapped,sizeof mapped))return fail(6);
  NativeAdrenoAbiBoCpuMap cpu{bo.handle};NativeAdrenoAbiBoCpuMapReply view{};
  if(call(c,NativeAdrenoMethodBoCpuMap,&cpu,sizeof cpu,&view,sizeof view))return fail(7);
  mach_vm_address_t address=0;mach_vm_size_t bytes=0;
  last_status=unsigned(IOConnectMapMemory64(c,view.token,mach_task_self(),&address,&bytes,kIOMapAnywhere|kIOMapWriteCombineCache));
  if(last_status||bytes!=16384||!address)return fail(8,unsigned(bytes));
  tokens[n]=view.token;addresses[n]=address;
 }
 auto *code=reinterpret_cast<volatile uint32_t *>(addresses[0]);
 auto *words=reinterpret_cast<volatile uint32_t *>(addresses[1]);
 // Fresh allocations in the reused lease must be zero before this process
 // writes either buffer. This detects contents retained by earlier clients.
 for(unsigned n=0;n<4096;++n)if(code[n]||words[n])return fail(20,n);
 code[0]=0x703d8003;code[1]=uint32_t(info.va_start+16384+4096);code[2]=0;code[3]=(0xa1800001u+round+role*16);
 __sync_synchronize();
 NativeAdrenoAbiSubmit submit{};submit.buffer_count=1;submit.buffers[0]={handles[0],info.va_start,16};
 NativeAdrenoAbiSubmitReply submitted{};
 const unsigned expected=role?Ace6ComputeChain::waiterFence(round):Ace6ComputeChain::ownerFence(round);
 Ace6MixedMessage message{uint32_t(getpid()),0,0,0},go{};
 // Both peers must finish opening and mapping before either submits.
 if(!ace6_mixed_transfer(replies,&message,sizeof message,true)||
  !ace6_mixed_transfer(commands,&go,sizeof go,false)||go.stage!=1)return fail(19);
 message.stage=1;
 const bool cancel=role&&round>0;
 if(role){
  if(call(c,NativeAdrenoMethodSubmit,&submit,sizeof submit,&submitted,sizeof submitted)!=kIOReturnBusy)return fail(9,unsigned(submitted.fence));
  message.words=1;
 }else{
  if(call(c,NativeAdrenoMethodSubmit,&submit,sizeof submit,&submitted,sizeof submitted)||submitted.fence!=expected)return fail(9,unsigned(submitted.fence));
  message.fence=uint32_t(submitted.fence);
 }
 if(!ace6_mixed_transfer(replies,&message,sizeof message,true)||
  !ace6_mixed_transfer(commands,&go,sizeof go,false)||go.stage!=2)return fail(10);
 // Owner retains its acknowledged frame for 500ms. The waiter stays queued
 // until 650ms, creating a real idle interval where Metal must yield to FIFO.
 // Driver counters and exact fences independently qualify this interval.
 if(usleep(role?650000:500000))return fail(11);
 if(role&&!cancel){
  if(call(c,NativeAdrenoMethodSubmit,&submit,sizeof submit,&submitted,sizeof submitted)||submitted.fence!=expected)return fail(18,unsigned(submitted.fence));
  message.fence=uint32_t(submitted.fence);
 }
 if(!cancel){NativeAdrenoAbiWaitFence wait{submitted.fence,100000000};
  if(call(c,NativeAdrenoMethodWaitFence,&wait,sizeof wait,nullptr,0))return fail(12);}
 __sync_synchronize();
 for(unsigned n=0;n<4096;++n)if(words[n]!=(!cancel&&n==1024?(0xa1800001u+round+role*16):0u))return fail(13);
 for(unsigned n=0;n<2;++n){
  last_status=unsigned(IOConnectUnmapMemory64(c,tokens[n],mach_task_self(),addresses[n]));if(last_status)return fail(14,n);
  NativeAdrenoAbiBoCpuUnmap unmap{handles[n],tokens[n],0};NativeAdrenoAbiBoFree drop{handles[n]};
  if(call(c,NativeAdrenoMethodBoCpuUnmap,&unmap,sizeof unmap,nullptr,0)||
   call(c,NativeAdrenoMethodBoFree,&drop,sizeof drop,nullptr,0))return fail(15);
 }
 last_status=unsigned(IOServiceClose(c));if(last_status)return fail(16);
 message.stage=3;message.words=4096;
 return ace6_mixed_transfer(replies,&message,sizeof message,true)?0:fail(17);
}
