/* SPDX-License-Identifier: MIT */
/* Includes the actual return callback and timer implementation. Each scenario
 * runs in a separate process so the kernel's one-shot state is untouched. */
#include "NativeClientBootLease.h"
#include "GpuInputReturn.h"
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
#define __unused __attribute__((unused))
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
#define HAKIOS_ACE6_GPU_CLOCK 1
#define HAKIOS_ACE6_GPU_RPMH 1
#define HAKIOS_ACE6_GPU_IRQ 1
using thread_call_param_t=void *;
using callback=void(*)(void*,void*);
struct Call{callback cb;};using thread_call_t=Call *;
static Ace6NativeClientBootLease lease;
static unsigned enabled=1,seconds=45,allocs,entries,returns,usb,buttons,touch,clock_calls;
static int allocation_failed,clock_safe=1;static uint64_t observed_deadline;static Call timer;
enum {NSEC_PER_SEC=1000000000};
int hakios_ace6_gpu_client_prepare_return(){return Ace6ClientBootPrepareReturn(&lease);}
int hakios_ace6_gpu_client_timed_return_ready(){return Ace6ClientBootTimerReady(&lease);}
int hakios_ace6_gpu_clock_prepare_return(){++clock_calls;return clock_safe;}
int hakios_ace6_gpu_rpmh_prepare_return(){return 1;}
int hakios_ace6_gpu_irq_can_return(){return 1;}
int hakios_ace6_adsp_can_return(){return 1;}
void hakios_ace6_usb_stop(){++usb;}void hakios_ace6_buttons_stop(){++buttons;}void hakios_ace6_s3910_stop(){++touch;}
void loader_return(){++returns;}
void hakios_tl(const char *,...){}
void PE_parse_boot_argn(const char *key,uint32_t *value,size_t){*value=!std::strcmp(key,"ace6_gpu_client")?enabled:seconds;}
thread_call_t thread_call_allocate(callback cb,void*){++allocs;timer.cb=cb;return allocation_failed?nullptr:&timer;}
void clock_interval_to_deadline(unsigned s,unsigned unit,uint64_t *deadline){*deadline=uint64_t(s)*unit;}
void thread_call_enter_delayed(thread_call_t c,uint64_t deadline){CHECK(c==&timer);++entries;observed_deadline=deadline;}
/* ACTUAL_RETURN_IMPLEMENTATION */
int main(int argc,char **argv){
 CHECK(argc==2);const int scenario=std::atoi(argv[1]);
 if(scenario==0){
  hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs&&!entries&&!Ace6ClientBootStopRequested(&lease));
  CHECK(Ace6ClientBootStart(&lease));hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs);
  CHECK(Ace6ClientBootBegin(&lease));hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs&&!Ace6ClientBootStopRequested(&lease));
  CHECK(Ace6ClientBootFinish(&lease,1));hakios_ace6_gpu_inputs_schedule_return();
  CHECK(allocs==1&&entries==1&&observed_deadline==45000000000ULL);
  hakios_ace6_gpu_inputs_schedule_return();CHECK(allocs==1&&entries==1);
  timer.cb(nullptr,nullptr);CHECK(returns==1&&usb==1&&buttons==1&&touch==1&&clock_calls==1);
 }else if(scenario==1){
  CHECK(Ace6ClientBootStart(&lease)&&Ace6ClientBootBegin(&lease));
  ace6_gpu_input_return(nullptr,nullptr);CHECK(!returns&&!usb&&!clock_calls&&Ace6ClientBootStopRequested(&lease));
  CHECK(Ace6ClientBootFinish(&lease,1));hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs);
  ace6_gpu_input_return(nullptr,nullptr);CHECK(returns==1&&clock_calls==1&&usb==1);
 }else if(scenario==2){
  Ace6ClientBootFail(&lease);hakios_ace6_gpu_inputs_schedule_return();ace6_gpu_input_return(nullptr,nullptr);CHECK(!allocs&&!returns&&!usb&&!clock_calls);
 }else if(scenario==3){
  enabled=0;allocation_failed=1;hakios_ace6_gpu_inputs_schedule_return();CHECK(allocs==1&&!entries);
  allocation_failed=0;hakios_ace6_gpu_inputs_schedule_return();CHECK(allocs==2&&entries==1);timer.cb(nullptr,nullptr);CHECK(returns==1);
 }else if(scenario==4){
  enabled=0;seconds=301;hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs);seconds=0;hakios_ace6_gpu_inputs_schedule_return();CHECK(!allocs);
 }else if(scenario==5){
  CHECK(Ace6ClientBootStart(&lease)&&Ace6ClientBootBegin(&lease)&&Ace6ClientBootFinish(&lease,1));clock_safe=0;
  hakios_ace6_gpu_inputs_schedule_return();CHECK(entries==1);timer.cb(nullptr,nullptr);CHECK(!returns&&!usb&&clock_calls==1);
 }else std::abort();
 std::puts("PASS: actual timer/return scenario");
}
