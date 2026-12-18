/* SPDX-License-Identifier: MIT */
#include "NativeClientBoot.h"
#include "NativeClientBootLease.h"
#include "NativeClientIokit.h"
#include <kern/thread.h>
#include <pexpert/pexpert.h>
extern "C" void hakios_tl(const char *,...);
extern "C" void hakios_ace6_gpu_clock_init(void);
extern "C" int hakios_ace6_gpu_clock_can_return(void);
extern "C" void hakios_ace6_gpu_inputs_schedule_return(void);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" void hakios_ace6_gpu_desktop_pool_reserve(void);
extern "C" IOReturn hakios_ace6_gpu_desktop_pool_retire(void);
#endif
static Ace6NativeClientBootLease a6client_boot;
static unsigned a6client_kind;
extern "C" int hakios_ace6_gpu_client_prepare_return(void){return Ace6ClientBootPrepareReturn(&a6client_boot);}
extern "C" int hakios_ace6_gpu_client_can_return(void){return Ace6ClientBootCanReturn(&a6client_boot);}
extern "C" int hakios_ace6_gpu_client_timed_return_ready(void){return Ace6ClientBootTimerReady(&a6client_boot);}
extern "C" int hakios_ace6_gpu_client_profile(void){return (Ace6ClientBootWord(&a6client_boot)&127)==Ace6ClientBootRunning;}
extern "C" int hakios_ace6_gpu_client_enum_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==6||kind==7||kind==8||kind==9||kind==12||kind==13||kind==16)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_device_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==7||kind==8||kind==9||kind==12||kind==13||kind==16)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_wide_profile(void){return (__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==16||__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==17||__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==18)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_exit_profile(void){return __atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==18&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_capture_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==8||kind==9||kind==12||kind==13)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_backing_profile(void){const unsigned k=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (k==9||k==12||k==13)&&hakios_ace6_gpu_client_profile();}
extern "C" unsigned hakios_ace6_gpu_client_capture_limit(void){const unsigned k=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return k==13?2097152:k==12?524288:262144;}
extern "C" int hakios_ace6_gpu_client_fixed_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==2||kind==3||kind==4||kind==5||kind==10||kind==11||kind==14||kind==15||kind==17||kind==18)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_fill_profile(void){const unsigned k=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (k==10||k==11||k==14||k==15||k==17||k==18)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_automatic_profile(void){return (__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==15||__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==17||__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==18)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_render_profile(void){return __atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==14&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_copy_profile(void){return __atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==11&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_write_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==3||kind==4||kind==5)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_stop_requested(void){return Ace6ClientBootStopRequested(&a6client_boot);}
extern "C" int hakios_ace6_gpu_client_cross_profile(void){const unsigned kind=__atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE);return (kind==4||kind==5)&&hakios_ace6_gpu_client_profile();}
extern "C" int hakios_ace6_gpu_client_repeat_profile(void){return __atomic_load_n(&a6client_kind,__ATOMIC_ACQUIRE)==5&&hakios_ace6_gpu_client_profile();}
static void a6client_worker(void *,wait_result_t){
 if(Ace6ClientBootBegin(&a6client_boot)){
  hakios_tl("ace6-client-worker: owner=%llx started; platform startup continues.\n",(unsigned long long)(uintptr_t)current_thread());
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  unsigned desktop = 0;
  const bool use_pool = hakios_ace6_gpu_client_exit_profile() &&
   PE_parse_boot_argn("ace6_desktop_metal", &desktop, sizeof(desktop)) && desktop == 1;
  if (use_pool) {
   hakios_ace6_gpu_desktop_pool_reserve();
  }
#endif
  hakios_ace6_gpu_clock_init();
  int safe=hakios_ace6_gpu_clock_can_return()&&ace6_native_client_iokit_can_return();
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if (safe && use_pool) {
   safe = hakios_ace6_gpu_desktop_pool_retire() == kIOReturnSuccess;
  }
#endif
  const int finished=Ace6ClientBootFinish(&a6client_boot,safe);
  hakios_tl("ace6-client-worker: state=%u safe=%u finished=%u\n",Ace6ClientBootWord(&a6client_boot),safe,finished);
  if(finished)hakios_ace6_gpu_inputs_schedule_return();
 }else hakios_tl("ace6-client-worker: cancelled before hardware acquisition state=%u\n",Ace6ClientBootWord(&a6client_boot));
 thread_terminate(current_thread());
}
extern "C" int hakios_ace6_gpu_client_bootstrap(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_client",&enabled,sizeof(enabled));if(!enabled)return 0;
 uint32_t mode=0,vm=0,coherence=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof(mode));PE_parse_boot_argn("ace6_gpu_native_vm",&vm,sizeof(vm));PE_parse_boot_argn("ace6_gpu_coherence",&coherence,sizeof(coherence));
 if(!Ace6ClientBootProfileValid(enabled,mode,vm,coherence)){Ace6ClientBootFail(&a6client_boot);hakios_tl("ACE6 NATIVE CLIENT BLOCKED; incompatible boot profile.\n");return 1;}
 if(!Ace6ClientBootStart(&a6client_boot)){hakios_tl("ACE6 NATIVE CLIENT BLOCKED; start admission closed.\n");return 1;}
 __atomic_store_n(&a6client_kind,enabled,__ATOMIC_RELEASE);
 thread_t worker=THREAD_NULL;const kern_return_t status=kernel_thread_start(a6client_worker,nullptr,&worker);
 if(status!=KERN_SUCCESS){Ace6ClientBootFail(&a6client_boot);hakios_tl("ACE6 NATIVE CLIENT BLOCKED; worker start=%d.\n",status);}else thread_deallocate(worker);return 1;
}
