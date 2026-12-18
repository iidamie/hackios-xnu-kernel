// SPDX-License-Identifier: MIT
// One authenticated task, two ports and one replacement; the preceding probe
// separately exercises independent processes. No host command replay.
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <unistd.h>
#include <cstdio>
#include <cstdint>
#include "NativeAdrenoABI.h"
#include "LeasedClientWire.h"
static kern_return_t call(io_connect_t c,unsigned method,const void *in,size_t ni,void *out,size_t no){
 size_t bytes=no;const auto s=IOConnectCallStructMethod(c,method,in,ni,out,&bytes);
 return !s&&bytes!=no?kIOReturnBadArgument:s;
}
struct Port {
 io_connect_t c=0;NativeAdrenoAbiDeviceInfo info{};
 NativeAdrenoAbiBoAllocReply bo[2]{};NativeAdrenoAbiBoCpuMapReply view[2]{};
 mach_vm_address_t address[2]{};mach_vm_size_t bytes[2]{};
 bool open(bool existing=false){
  if(!existing){
  auto s=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(!s)return false;
  const auto result=IOServiceOpen(s,mach_task_self(),ACE6_LEASED_CLIENT_TYPE,&c);IOObjectRelease(s);
  if(result||!c)return false;
  }
  if(call(c,15,nullptr,0,&info,sizeof info)||info.va_size!=0x400000)return false;
  for(unsigned n=0;n<2;++n){
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoMapReply mapped{};
   if(call(c,2,&alloc,sizeof alloc,bo+n,sizeof bo[n]))return false;
   NativeAdrenoAbiBoMap map{bo[n].handle,info.va_start+16384*n,n?3u:1u,0,2,0};
   if(call(c,3,&map,sizeof map,&mapped,sizeof mapped))return false;
   NativeAdrenoAbiBoCpuMap cpu{bo[n].handle};
   if(call(c,13,&cpu,sizeof cpu,view+n,sizeof view[n])||
    IOConnectMapMemory64(c,view[n].token,mach_task_self(),address+n,bytes+n,kIOMapAnywhere|kIOMapWriteCombineCache)||
    !address[n]||bytes[n]!=16384)return false;
   auto *p=reinterpret_cast<volatile uint32_t *>(address[n]);
   for(unsigned j=0;j<4096;++j)if(p[j])return false;
  }
  return true;
 }
 kern_return_t submit(uint32_t value,uint64_t *fence){
  auto *code=reinterpret_cast<volatile uint32_t *>(address[0]);
  code[0]=0x703d8003;code[1]=uint32_t(info.va_start+16384);code[2]=0;code[3]=value;__sync_synchronize();
  NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[0].handle,info.va_start,16};
  NativeAdrenoAbiSubmitReply out{};const auto result=call(c,5,&in,sizeof in,&out,sizeof out);
  if(!result)*fence=out.fence;return result;
 }
 bool wait(uint64_t fence,uint32_t value){
  NativeAdrenoAbiWaitFence in{fence,100000000};if(call(c,6,&in,sizeof in,nullptr,0))return false;
  __sync_synchronize();const auto *p=reinterpret_cast<volatile uint32_t *>(address[1]);
  for(unsigned n=0;n<4096;++n)if(p[n]!=(n?0:value))return false;
  return true;
 }
 bool close(){
  // IOServiceClose must revoke every live CPU map and descriptor by itself.
  return IOServiceClose(c)==0;
 }
};
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);
 auto fail=[](const char *where){std::printf("ACE6 LEASE TURNOVER FAILED stage=%s\n",where);return 1;};
 Port a,b,replacement;uint64_t fa=0,fb=0,unused=0;
 if(!a.open()||!b.open()||a.info.va_start==b.info.va_start)return fail("open");
 if(a.submit(0xa1700001,&fa)||fa!=37)return fail("owner-submit");
 if(b.submit(0xb1700002,&unused)!=kIOReturnBusy)return fail("waiter");
 const io_connect_t stale=b.c;const auto reused=b.info.va_start;
 // A is deliberately not acknowledged. B has never published a job.
 // Real idle is still required before the driver may retire B's resources.
 // Give the tiny write time to finish; the driver's real idle proof remains
 // authoritative. Never retry a close RPC whose Mach send right may be gone.
 usleep(20000);
 if(IOServiceClose(b.c))return fail("cancel-close");
 NativeAdrenoAbiDeviceInfo denied{};
 if(call(stale,15,nullptr,0,&denied,sizeof denied)==0)return fail("stale-port");
 if(!a.wait(fa,0xa1700001))return fail("owner-after-close");
 if(!replacement.open()||replacement.info.va_start!=reused)return fail("window-reuse");
 if(replacement.submit(0xb1700003,&fb)||fb!=38||!replacement.wait(fb,0xb1700003))return fail("replacement-submit");
 if(!a.close()||!replacement.close())return fail("final-close");
 std::printf("ACE6 LEASE TURNOVER PASS pid=%u ports=3 windows=%llx,%llx reused=%llx jobs=2 fences=37,38 cancelled=1 stale-denied=1 zero-words=24576 gpu-words=8192 forced-revoke=1\n",
  unsigned(getpid()),(unsigned long long)a.info.va_start,(unsigned long long)b.info.va_start,(unsigned long long)replacement.info.va_start);
 execl("/redwood/lib/ace6-leased-exit-probe","/redwood/lib/ace6-leased-exit-probe",static_cast<char *>(nullptr));
 return fail("exec");
}
