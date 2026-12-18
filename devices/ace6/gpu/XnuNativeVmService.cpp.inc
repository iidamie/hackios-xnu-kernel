/* SPDX-License-Identifier: MIT */
#include "NativeVmService.h"
#include "NativeVmGeometry.h"
#include "NativeClientBoot.h"
#include "NativeVmSmmuAdapter.h"
#include "NativeAdrenoCpuView.h"
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
#include "NativeClientBoot.h"
#include "NativeClientIokit.h"
#include "Ace6DeviceInfo.h"
#include "TurnipSubmitCapture.h"
static Ace6TurnipSubmitCapture a6capture;
#include <kern/thread.h>
#include <kern/clock.h>
extern "C" void hakios_tl(const char *,...);
#endif
static Ace6NativeVmBinding a6nv_cpp_owner;
static Ace6NativeVmSmmuAdapter a6nv_cpp_adapter;
static NativeAdrenoMemory a6nv_cpp_bo;
static Ace6NativeVmDeviceReport a6nv_cpp_report;
static Ace6NativeVmPlatform a6nv_cpp_platform;
static uint32_t a6nv_cpp_closing;
static int a6nv_cpp_read(void *,size_t off,uint32_t *v){return off>UINT32_MAX?-1:a6nv_cpp_platform.read32(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_write32(void *,size_t off,uint32_t v){return off>UINT32_MAX?-1:a6nv_cpp_platform.write32(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_write64(void *,size_t off,uint64_t v){return off>UINT32_MAX?-1:a6nv_cpp_platform.write64(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_barrier(void *){return a6nv_cpp_platform.barrier(a6nv_cpp_platform.cookie);}
static ArmSmmu4KIo a6nv_cpp_raw={nullptr,0x40000,a6nv_cpp_read,nullptr,a6nv_cpp_write32,a6nv_cpp_write64,a6nv_cpp_barrier};
static int a6nv_cpp_bad(unsigned code){
 if(!a6nv_cpp_report.code)a6nv_cpp_report.code=code;
 if(a6nv_cpp_bo.backed())a6nv_cpp_bo.quarantine();return -1;
}
static void a6nv_cpp_refresh(){
 auto &r=a6nv_cpp_report;const auto &b=a6nv_cpp_owner.report();const auto &a=a6nv_cpp_adapter.report();
 r.phase=b.phase;r.prepared=b.prepared;r.attached=b.attached;r.detached=b.detached;r.retired=b.retired;
 r.kernel_objects=b.kernel_objects;r.kernel_leaves=b.kernel_leaves;r.table_pages=b.table_pages;r.holds=b.holds;
 r.table_pa=b.table_pa;r.data_pa=b.data_pa;r.live_checks=a.live_checks;r.reads=a.reads;r.writes32=a.writes32;r.writes64=a.writes64;
 r.denied=a.denied;r.fault_calls=a.fault_calls;r.faulted=a.faulted;if(!r.code)r.code=b.code;
}
extern "C" int hakios_ace6_gpu_native_vm_enabled(void){return __atomic_load_n(&a6nv_cpp_report.enabled,__ATOMIC_ACQUIRE)!=0;}
extern "C" int hakios_ace6_gpu_native_vm_enable(void){
 if(a6nv_cpp_closing||a6nv_cpp_report.enabled||a6nv_cpp_report.code)return -1;
 __atomic_store_n(&a6nv_cpp_report.enabled,1,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_can_return(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(!ace6_native_client_iokit_can_return())return 0;
#endif
 return !a6nv_cpp_report.code&&a6nv_cpp_owner.canReturn()&&!a6nv_cpp_bo.backed();
}
extern "C" int hakios_ace6_gpu_native_vm_prepare_return(void){
 __atomic_store_n(&a6nv_cpp_closing,1,__ATOMIC_RELEASE);return hakios_ace6_gpu_native_vm_can_return();
}
extern "C" const Ace6NativeVmDeviceReport *hakios_ace6_gpu_native_vm_report(void){a6nv_cpp_refresh();return &a6nv_cpp_report;}
extern "C" int hakios_ace6_gpu_native_vm_prepare(const Ace6NativeVmPlatform *p,uint32_t id0,uint32_t id1,uint32_t id2,
 const Ace6SmmuBacking *backing,ArmSmmu4KConfig *config,ArmSmmu4KResult *tables){
 if(!p||!backing||!config||!tables||!p->thread||!p->owned||!p->inactive||!p->stopped||!p->retired||
  !p->read32||!p->write32||!p->write64||!p->barrier||!hakios_ace6_gpu_native_vm_enabled()||a6nv_cpp_closing||
  a6nv_cpp_report.prepared||a6nv_cpp_report.code)return a6nv_cpp_bad(101);
 auto *t=static_cast<NativeAdrenoMemory *>(hakios_ace6_gpu_cp_native_owner(0));
 auto *d=static_cast<NativeAdrenoMemory *>(hakios_ace6_gpu_cp_native_owner(1));
 if(!t||!d||t==d||!t->spanCount()||!d->spanCount()||
  reinterpret_cast<uintptr_t>(t->mapping())!=backing->tables||reinterpret_cast<uintptr_t>(d->mapping())!=backing->data||
  t->spans()[0].physical!=backing->table_physical||d->spans()[0].physical!=backing->data_physical||
  t->bytes()!=backing->table_bytes||d->bytes()!=backing->data_bytes)return a6nv_cpp_bad(102);
 a6nv_cpp_platform=*p;
 const Ace6NativeVmAccess access={p->cookie,&a6nv_cpp_raw,p->thread,p->owned,p->inactive,p->stopped,p->retired};
 size_t spans=128;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(hakios_ace6_gpu_client_capture_limit()>524288||hakios_ace6_gpu_client_render_profile()||hakios_ace6_gpu_client_automatic_profile())spans=0x1000000/4096;
#endif
 const bool wide=hakios_ace6_gpu_client_wide_profile()!=0;
 const Ace6NativeVmLayout layout={wide?uint64_t(Ace6WideVmAperture):0x1000000u,wide?uint64_t(Ace6WideClientStart):0x800000u,wide?uint64_t(Ace6WideClientBytes):0x800000u,wide?size_t(Ace6WideSpanCapacity):spans};
 if(a6nv_cpp_adapter.prepareAccess(access,backing->table_physical,backing->table_bytes,layout.aperture)||
  a6nv_cpp_owner.prepare(t,d,layout,id0,id2,a6nv_cpp_adapter.proofs())||
  a6nv_cpp_adapter.bind(access,a6nv_cpp_owner.context(),backing->table_physical,backing->table_bytes,layout.aperture,id1))return a6nv_cpp_bad(103);
 *config=*a6nv_cpp_owner.context()->lower;*tables=a6nv_cpp_owner.state().tables;a6nv_cpp_refresh();return 0;
}
extern "C" void *hakios_ace6_gpu_native_vm_live(void){
 if(a6nv_cpp_closing||a6nv_cpp_report.code)return nullptr;
 return a6nv_cpp_owner.vm();
}
extern "C" int hakios_ace6_gpu_native_vm_detach_stopped(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(!ace6_native_client_iokit_can_return())return -1;
#endif
 /* A missing stop proof is a refusal, not permission to fault/free roots. */
 if(a6nv_cpp_report.code||a6nv_cpp_owner.detachAfterStop())return -1;
 a6nv_cpp_refresh();return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_attach(void){
 if(!a6nv_cpp_report.prepared||a6nv_cpp_report.attached||a6nv_cpp_closing||a6nv_cpp_report.code)return a6nv_cpp_bad(104);
 if(a6nv_cpp_owner.attach(a6nv_cpp_adapter.programmer()))return a6nv_cpp_bad(105);
 a6nv_cpp_refresh();
 NativeAdrenoVm *vm=a6nv_cpp_owner.vm();if(!vm)return a6nv_cpp_bad(106);
 const size_t sizes[]={4096,20480,65536};
 for(unsigned n=0;n<3;++n){const size_t bytes=sizes[n];
  if(a6nv_cpp_bo.allocate(bytes,36,true,bytes)||a6nv_cpp_bo.makeWriteCombined())return a6nv_cpp_bad(107);
  const NativeAdrenoPhysicalSpan *spans=nullptr;size_t count=0,cpu_bytes=0;
  if(Ace6NativeAdrenoCpuView(&a6nv_cpp_bo,&spans,&count,&cpu_bytes)||
   cpu_bytes!=((bytes+16383)&~size_t(16383)))return a6nv_cpp_bad(108);
  auto *memory=static_cast<unsigned char *>(a6nv_cpp_bo.mapping());
  for(size_t at=0;at<cpu_bytes;++at)if(memory[at])return a6nv_cpp_bad(109);
  for(size_t at=0;at<bytes;++at)memory[at]=(unsigned char)(at*13+n+0x39);
  uint64_t handle=0;
  if(vm->mapClient(&a6nv_cpp_bo,0x800000,3,0,2,&handle)||!handle||
   vm->objectCount()!=7||vm->mappedBytes()!=46*4096+bytes||vm->unmap(handle))return a6nv_cpp_bad(110);
  for(size_t at=0;at<cpu_bytes;++at){const unsigned char want=at<bytes?(unsigned char)(at*13+n+0x39):0;
   if(memory[at]!=want)return a6nv_cpp_bad(111);}
  if(a6nv_cpp_bo.deviceReferences()||a6nv_cpp_bo.release())return a6nv_cpp_bad(112);
  a6nv_cpp_report.clients++;a6nv_cpp_report.client_bytes+=(uint32_t)bytes;a6nv_cpp_report.cpu_bytes+=(uint32_t)cpu_bytes;
 }
 a6nv_cpp_refresh();return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_run(void){
 if(hakios_ace6_gpu_native_vm_attach())return -1;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(hakios_ace6_gpu_client_profile()){
  const int enum_profile=hakios_ace6_gpu_client_enum_profile();
  const int device_profile=hakios_ace6_gpu_client_device_profile();
  const NativeAdrenoAbiDeviceInfo info=hakios_ace6_gpu_client_wide_profile()?Ace6WideDeviceInfo():Ace6DiagnosticDeviceInfo();
  const Ace6NativeClientIokitPlatform client={nullptr,[](void *){return a6nv_cpp_owner.vm();},enum_profile?&info:nullptr,hakios_ace6_gpu_client_capture_profile()?&a6capture:nullptr};
  if(hakios_ace6_gpu_client_backing_profile()&&!a6capture.enableBacking(hakios_ace6_gpu_client_capture_limit()))return a6nv_cpp_bad(119);
  const IOReturn started=ace6_native_client_iokit_start(&client);
  hakios_tl("ace6-native-client: start=%x owner=%llx\n",(unsigned)started,(unsigned long long)(uintptr_t)current_thread());
  if(started)return a6nv_cpp_bad(115);
  uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);const uint64_t until=ns/1000+90000000;
  Ace6NativeClientIokitReport report{};
  for(;;){
   if(ace6_native_client_iokit_pump(100000))return a6nv_cpp_bad(116);
   if(ace6_native_client_iokit_report(&report)&&report.opens>=(device_profile?2u:enum_profile?1u:3u)&&report.closes>=(device_profile?2u:enum_profile?1u:3u)&&!report.active)break;
   absolutetime_to_nanoseconds(mach_absolute_time(),&ns);if(ns/1000>=until||hakios_ace6_gpu_client_stop_requested())break;
  }
  IOReturn stopped=kIOReturnBusy;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);const uint64_t stop_until=ns/1000+3000000;
  while(stopped==kIOReturnBusy){stopped=ace6_native_client_iokit_stop();if(stopped==kIOReturnBusy){
   if(ace6_native_client_iokit_pump(1000))return a6nv_cpp_bad(117);absolutetime_to_nanoseconds(mach_absolute_time(),&ns);if(ns/1000>=stop_until)break;}}
  if(stopped||!ace6_native_client_iokit_report(&report)||!ace6_native_client_iokit_can_return())return a6nv_cpp_bad(118);
  hakios_tl("ace6-native-client: published=%u closing=%u finished=%u lost=%u active=%u channel=%u\n",report.published,report.closing,report.finished,report.lost,report.active,report.channel_state);
  hakios_tl("ace6-native-client: opens=%u closes=%u deaths=%u map-calls=%u map-denied=%u revoked=%u\n",report.opens,report.closes,report.deaths,report.map_calls,report.map_denied,report.maps_revoked);
  hakios_tl("ace6-native-client: views=%u/%u tasks=%u/%u\n",report.views_created,report.views_closed,report.task_holds,report.task_drops);
  if(enum_profile){
   hakios_tl("ace6-enum-client: queries=%u opens=%u closes=%u deaths=%u tasks=%u/%u views=%u/%u maps=%u\n",report.device_info_queries,report.opens,report.closes,report.deaths,report.task_holds,report.task_drops,report.views_created,report.views_closed,report.map_calls);
   if(hakios_ace6_gpu_client_capture_profile()){
    hakios_tl("ace6-capture: attempts=%u valid=%u code=%u ibs=%u bytes=%u bos=%u\n",a6capture.attempts,a6capture.valid,a6capture.code,a6capture.ib_count,a6capture.byte_count,a6capture.bo_count);
    hakios_tl("ace6-capture: allocs=%u maps=%u frees=%u submits=%u executed=0 fence=0\n",report.bo_allocs,report.bo_maps,report.bo_frees,report.submit_attempts);
    for(unsigned n=0;n<a6capture.bo_count;++n){const auto &b=a6capture.bos[n];hakios_tl("ace6-capture-bo: index=%u handle=%llx va=%llx bytes=%llx\n",n,b.handle,b.iova,b.bytes);}
    for(unsigned n=0;n<a6capture.ib_count;++n){const auto &b=a6capture.ibs[n];hakios_tl("ace6-capture-ib: index=%u handle=%llx va=%llx bytes=%llx offset=%x\n",n,b.handle,b.iova,b.bytes,b.offset);}
    for(unsigned at=0;at<a6capture.byte_count/4;at+=4){uint32_t v[4]{};for(unsigned j=0;j<4&&at+j<a6capture.byte_count/4;++j)v[j]=a6capture.words[at+j];
     hakios_tl("ace6-capture-data: %04x %08x %08x %08x %08x\n",at*4,v[0],v[1],v[2],v[3]);}
    if(a6capture.backing_enabled){
     const unsigned encoded=a6capture.exportLogBytes();const int ready=a6capture.valid&&a6capture.backing_valid&&encoded<=Ace6TurnipSubmitCapture::MaxExportLog;
     hakios_tl("ace6-backing: valid=%u bytes=%u bos=%u fnv=%llx encoding=rle64 estimated=%u\n",a6capture.backing_valid,a6capture.backing_bytes,a6capture.bo_count,a6capture.backing_fnv,encoded);
     for(unsigned n=0;n<a6capture.bo_count;++n)hakios_tl("ace6-backing-bo: index=%u offset=%x bytes=%llx\n",n,a6capture.backing_offsets[n],a6capture.bos[n].bytes);
     if(ready)for(unsigned at=0;at<a6capture.backing_bytes;){const unsigned zero=a6capture.zeroRunBytes(at);
      if(zero){hakios_tl("ace6-bozero: %05x %05x\n",at,zero);at+=zero;}
      else{char text[89]{};if(!a6capture.encodeChunk(at,text))return a6nv_cpp_bad(120);
       hakios_tl("ace6-bo64: %05x %s\n",at,text);at+=64;}}
     hakios_tl("ACE6 TURNIP BACKING CAPTURE %s; complete mapped BO contents saved; no GPU execution.\n",ready?"PASS":"NOT CONFIRMED");
    }
    const int pass=a6capture.attempts==1&&a6capture.valid&&!a6capture.code&&(!a6capture.backing_enabled||(a6capture.backing_valid&&a6capture.exportLogBytes()<=Ace6TurnipSubmitCapture::MaxExportLog))&&report.submit_attempts==1&&report.opens==2&&report.closes==2&&!report.deaths&&report.task_holds==report.task_drops&&report.views_created==report.views_closed&&!report.map_denied;
    hakios_tl("ACE6 TURNIP CAPTURE CLIENT %s; queue request observed; no GPU execution.\n",pass?"PASS":"NOT CONFIRMED");
   }else if(device_profile){
    hakios_tl("ace6-device-client: allocs=%u bo-maps=%u frees=%u submits=%u\n",report.bo_allocs,report.bo_maps,report.bo_frees,report.submit_attempts);
    const int pass=report.device_info_queries==2&&report.opens==2&&report.closes==2&&!report.deaths&&report.task_holds==report.task_drops&&report.task_holds>2&&report.views_created==report.views_closed&&report.views_created>0&&report.map_calls>0&&!report.map_denied&&report.bo_allocs>0&&report.bo_maps==report.bo_allocs&&!report.submit_attempts;
    hakios_tl("ACE6 TURNIP DEVICE CLIENT %s; device BOs and service drained; no GPU commands.\n",pass?"PASS":"NOT CONFIRMED");
   }else{const int pass=report.device_info_queries==1&&report.opens==1&&report.closes==1&&!report.deaths&&report.task_holds==1&&report.task_drops==1&&!report.views_created&&!report.views_closed&&!report.map_calls&&!report.map_denied;
    hakios_tl("ACE6 TURNIP ENUM CLIENT %s; metadata queried and service drained; no GPU commands.\n",pass?"PASS":"NOT CONFIRMED");}
  }else {const int qualified=report.opens==3&&report.closes==3&&report.deaths==1&&report.map_calls==13&&!report.map_denied&&
   report.maps_revoked==7&&report.views_created==7&&report.views_closed==7&&report.task_holds==10&&report.task_drops==10;
  hakios_tl("ACE6 NATIVE CLIENT LIFECYCLE %s; service drained; no GPU execution.\n",qualified?"PASS":"NOT CONFIRMED");
  }
 }
#endif
 if(hakios_ace6_gpu_native_vm_detach_stopped())return a6nv_cpp_bad(113);return 0;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern "C" IOReturn ace6_native_vm_start_commands(NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs){
 if(a6nv_cpp_closing||a6nv_cpp_report.code||a6nv_cpp_report.phase!=2||
  !a6nv_cpp_report.attached||a6nv_cpp_report.detached||a6nv_cpp_bo.backed())return kIOReturnNotReady;
 const Ace6NativeClientIokitPlatform platform={nullptr,[](void *){
  return static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());}};
 return ace6_native_client_iokit_start_commands(&platform,ring,proofs);
}
#endif
extern "C" int hakios_ace6_gpu_native_vm_retire(void){
 if(a6nv_cpp_report.code||a6nv_cpp_owner.retireAfterRootsCleared())return a6nv_cpp_bad(114);
 a6nv_cpp_refresh();return hakios_ace6_gpu_native_vm_can_return()?0:-1;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
#include "XnuFixedNopRuntime.cpp.inc"
#endif
