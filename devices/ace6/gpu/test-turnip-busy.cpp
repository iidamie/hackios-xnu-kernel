// SPDX-License-Identifier: MIT
// Executes the exact production darwin_submit_chunk with modeled IOKit/clock.
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <pthread.h>
#include <vector>
#include "NativeAdrenoABI.h"
#include "TurnipBusyBudget.h"
using VkResult=int;using kern_return_t=int;
constexpr int VK_SUCCESS=0,VK_TIMEOUT=2,VK_ERROR_DEVICE_LOST=-4;
constexpr int KERN_SUCCESS=0,kIOReturnBusy=1,kIOReturnNotReady=3;
#define MIN2(a,b) ((a)<(b)?(a):(b))
struct tu_device{int vk=0;};struct tu_queue{tu_device *device;};
struct tu_darwin_submit_rec{uint32_t call_us=0,space_wait_us=0;uint16_t busy=0;};
static struct {pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;uint32_t inflight_count=0,inflight[8]{};} dw;
static std::vector<int> statuses;
static uint64_t tick=100,step=0,reply_fence=17,wait_deadline=0,wait_jump=0;
static unsigned calls=0,sleeps=0,waits=0,lost=0,regress_at=0;
static int wait_result=0;
static NativeAdrenoAbiSubmitBuffer entry{7,0x800000,16};
static uint64_t os_time_get_nano(){return tick;}
static uint64_t tu_trace_clock_ns(){return tick;}
static int vk_device_set_lost(int *,const char *,...){++lost;return VK_ERROR_DEVICE_LOST;}
static int usleep(unsigned usec){assert(usec==1000);++sleeps;tick+=step;return 0;}
static int dw_wait_fence_locked_free(tu_device *,uint32_t fence,uint64_t deadline){
 assert(fence==9);++waits;wait_deadline=deadline;tick+=wait_jump;return wait_result;
}
static int dw_call(unsigned method,const void *in,size_t bytes,void *out,size_t out_bytes){
 assert(method==NativeAdrenoMethodSubmit&&bytes==sizeof(NativeAdrenoAbiSubmit)&&out_bytes==sizeof(NativeAdrenoAbiSubmitReply));
 const auto &req=*static_cast<const NativeAdrenoAbiSubmit *>(in);
 NativeAdrenoAbiSubmit expected{};expected.buffer_count=1;expected.buffers[0]=entry;
 assert(!std::memcmp(&req,&expected,sizeof req));
 const int result=calls<statuses.size()?statuses[calls]:kIOReturnBusy;++calls;
 if(calls==regress_at)tick=1;
 static_cast<NativeAdrenoAbiSubmitReply *>(out)->fence=reply_fence;
 return result;
}
#include "submit-under-test.inc"
static void reset(std::vector<int> results){
 statuses=results;tick=100;step=0;reply_fence=17;wait_deadline=wait_jump=0;
 calls=sleeps=waits=lost=regress_at=0;wait_result=0;dw.inflight_count=0;
}
static int submit(tu_darwin_submit_rec *rec=nullptr){
 tu_device dev;tu_queue queue{&dev};uint32_t fence=0xdeadbeef;tu_darwin_submit_rec local{};
 int status=darwin_submit_chunk(&queue,&entry,1,&fence,rec?rec:&local);
 assert(status==VK_SUCCESS?fence==17:fence==0xdeadbeef);return status;
}
int main(){
 reset({0});assert(submit()==0&&calls==1&&!sleeps&&!waits&&!lost);
 reset({1,1,0});tu_darwin_submit_rec rec{};step=1000000;
 assert(submit(&rec)==0&&calls==3&&sleeps==2&&rec.busy==2&&!lost);
 reset({1,0});dw.inflight_count=1;dw.inflight[0]=9;
 assert(submit()==0&&calls==2&&waits==1&&wait_deadline==100+Ace6TurnipBusyBudget::Nanoseconds);
 reset({1});step=1000000000;
 assert(submit()==VK_ERROR_DEVICE_LOST&&calls==5&&sleeps==5&&lost==1);
 reset({1});assert(submit()==VK_ERROR_DEVICE_LOST&&calls==8192&&sleeps==8192&&lost==1);
 reset({1,0});regress_at=1;
 assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&lost==1);
 reset({kIOReturnNotReady,0});assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&!sleeps);
 reset({0});reply_fence=0;assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&!sleeps);
 reset({0});reply_fence=uint64_t(UINT32_MAX)+1;assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1);
 reset({1,0});dw.inflight_count=1;dw.inflight[0]=9;wait_result=VK_TIMEOUT;
 assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&waits==1&&!sleeps);
 reset({1,0});dw.inflight_count=1;dw.inflight[0]=9;wait_result=VK_ERROR_DEVICE_LOST;
 assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&waits==1);
 reset({1,0});dw.inflight_count=1;dw.inflight[0]=9;wait_jump=Ace6TurnipBusyBudget::Nanoseconds;
 assert(submit()==VK_ERROR_DEVICE_LOST&&calls==1&&waits==1);
 reset({1,0});step=1000000;rec={UINT32_MAX,UINT32_MAX,UINT16_MAX};
 assert(submit(&rec)==0&&rec.call_us==UINT32_MAX&&rec.space_wait_us==UINT32_MAX&&rec.busy==UINT16_MAX);
 Ace6TurnipBusyBudget end(UINT64_MAX-2);
 assert(end.deadline()==UINT64_MAX&&end.attempt(UINT64_MAX-2)&&!end.attempt(UINT64_MAX));
 std::puts("PASS: 14 actual Turnip submission controls; bounded Busy, own-fence deadline, clock faults, malformed fences and saturated diagnostics");
}
