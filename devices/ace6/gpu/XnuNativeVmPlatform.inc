#include "NativeVmGeometry.h"
#include "NativeClientBoot.h"
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_NOP_RUNTIME_H
#include "FixedNopRuntime.h"
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
#ifndef ACE6_NATIVE_VM_HOST
#include <kern/thread.h>
static uintptr_t a6nv_current_thread(void){return (uintptr_t)current_thread();}
#endif
static size_t a6nv_table_bytes(void){return hakios_ace6_gpu_client_wide_profile()?Ace6WideTableBytes:49152;}
static uintptr_t a6nv_owner_thread;static unsigned a6nv_body_active,a6nv_denied;
static const Ace6SmmuContextOps a6ct_ops;
static int a6nv_thread(void *p){(void)p;return a6nv_owner_thread&&a6nv_current_thread()==a6nv_owner_thread&&a6gc_thread(NULL);}
static int a6nv_owner(void *p,uint64_t pa,size_t bytes){
 (void)p;const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 return a6nv_thread(NULL)&&a6ct_window.active&&a6ct_survey.layout&&a6ct_survey.global_pages==32&&
  ace6_context_lease.phase==1&&(ace6_context_lease.prepared&1)&&b->bank==0&&b->asid==1&&b->base==0x20000&&
  bytes==a6nv_table_bytes()&&b->backing.table_bytes==bytes&&b->backing.table_physical==pa;
}
static int a6nv_inactive(void *p,uint64_t pa,size_t bytes){
 if(!a6nv_owner(p,pa,bytes)||ace6_context_lease.step!=3||ace6_context_lease.mutated||ace6_context_lease.enabled||
  ace6_stream_lease.selected||!a6st_master_idle(NULL)||Ace6ContextRoutesFree(&a6ct_ops,&ace6_context_lease,&a6ct_survey))return 0;
 /* Freshly allocated pool must not be referenced by any live bank. */
 for(unsigned bank=0;bank<a6ct_survey.banks;++bank){uint32_t ctl=0,lo=0,hi=0;const uint32_t base=(32+bank)*4096;
  if(a6ct_read(NULL,base,&ctl))return 0;if(!(ctl&1))continue;
  for(unsigned off=0x20;off<=0x28;off+=8){
   if(a6ct_read(NULL,base+off,&lo)||a6ct_read(NULL,base+off+4,&hi))return 0;
   const uint64_t root=((uint64_t)hi<<32|lo)&UINT64_C(0x0000fffffffff000);
   if(root>=pa&&root-pa<bytes)return 0;
  }
 }return 1;
}
static int a6nv_stopped(void *p){(void)p;return a6nv_thread(NULL)&&a6st_master_idle(NULL);}
static int a6nv_retired(void *p,uint64_t pa){
 return a6nv_owner(p,pa,a6nv_table_bytes())&&ace6_context_lease.step==24&&!ace6_context_lease.enabled&&
  ace6_context_lease.bank[0].cleared&&ace6_context_lease.bank[1].cleared&&ace6_context_lease.syncs==4&&
  Ace6StreamCanReturn(&ace6_stream_lease)&&ace6_stream_lease.detached==7&&a6nv_stopped(NULL);
}
static int a6nv_live_access(void){
 const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 return hakios_ace6_gpu_native_vm_enabled()&&a6nv_body_active&&a6nv_owner(NULL,b->backing.table_physical,a6nv_table_bytes())&&
  b->native_live&&ace6_context_lease.step==19&&ace6_context_lease.enabled==3&&
  ace6_stream_lease.phase==1&&ace6_stream_lease.step==30&&ace6_stream_lease.routed==7;
}
static int a6nv_read(void *p,uint32_t off,uint32_t *v){(void)p;if(!a6nv_thread(NULL))return -1;return a6ct_read(NULL,off,v);}
static int a6nv_write32(void *p,uint32_t off,uint32_t value){
 (void)p;if(!a6nv_live_access()){a6nv_denied++;return -1;}
 int allowed=(off==0x20610&&value==1)||(off==0x207f0&&value==1);
 if((off==0xc00||off==0xc0c)&&value==0x20300){const unsigned n=off==0xc00?0:1;
  const Ace6SmmuStream *x=&ace6_stream_lease.stream[n];uint32_t smr=0;
  allowed=x->slot==(n?3u:0u)&&x->sid==n&&x->bank==0&&!a6ct_read(NULL,0x800+4*x->slot,&smr)&&smr==(0x80000000u|n);
 }
 if(!allowed){a6nv_denied++;return -1;}
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_store32(off,value);
#else
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(value) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w32++;return 0;
#endif
}
static int a6nv_write64(void *p,uint32_t off,uint64_t value){
 (void)p;if(!a6nv_live_access()||off!=0x20620||(value>>48)!=1||
  (value&UINT64_C(0x0000ffff00000000))||(value&UINT64_C(0xffffffff))>=(hakios_ace6_gpu_client_wide_profile()?Ace6WideVmAperture/4096:4096)){a6nv_denied++;return -1;}
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_store64(off,value);
#else
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %0, [%1]" : "+r"(value) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w64++;return 0;
#endif
}
static int a6nv_barrier(void *p){(void)p;if(!a6nv_live_access())return -1;
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_barrier();
#else
 __asm__ volatile("dsb sy":::"memory");return 0;
#endif
}
static const Ace6NativeVmPlatform a6nv_platform={NULL,a6nv_thread,a6nv_owner,a6nv_inactive,a6nv_stopped,a6nv_retired,a6nv_read,a6nv_write32,a6nv_write64,a6nv_barrier};
static int a6nv_begin(void){if(a6nv_owner_thread)return -1;a6nv_owner_thread=a6nv_current_thread();return hakios_ace6_gpu_native_vm_enable();}
static int a6nv_topology(void *p,unsigned n,Ace6SmmuContextBank *b,const Ace6SmmuReadReport *r){
 (void)p;if(n||!hakios_ace6_gpu_native_vm_enabled())return 0;
 if(hakios_ace6_gpu_native_vm_prepare(&a6nv_platform,r->idr0,r->idr1,r->idr2,&b->backing,&b->config,&b->tables))return -1;
 return 1;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
static int a6nv_fixed_roots(void *p){return a6nv_retired(p,ace6_context_lease.bank[0].backing.table_physical);}
static int a6nv_fixed_resident(void *p){
 (void)p;return a6nv_thread(NULL)&&ace6_context_lease.enabled==3&&ace6_stream_lease.routed==7&&
  ace6_gx_lease.held_oob&&hakios_ace6_gpu_zap_resident()&&ace6_cp_init.phase==1&&
  ace6_cp_init.secure_done&&ace6_cp_init.post.done&&ace6_cp_init.memwrite.completed&&!ace6_cp_init.stop_done;
}
static int a6nv_fixed_cp_stopped(void *p){
 (void)p;return a6nv_thread(NULL)&&ace6_cp_init.stop_done&&
  (ace6_cp_init.gx_ack&1)&&(ace6_cp_init.client_ack&1)&&(ace6_cp_init.arb_ack&2);
}
#endif
static int a6nv_body(void *p){
 (void)p;
 if(!a6nv_stopped(NULL)||a6nv_body_active)return -1;a6nv_body_active=1;
 int rc;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(Ace6FixedNopProfile()){
  static const Ace6FixedNopRuntimeOps ops={NULL,a6nv_thread,a6nv_stopped,a6nv_fixed_roots,a6nv_fixed_resident,a6nv_fixed_cp_stopped};
  rc=hakios_ace6_gpu_native_vm_attach();
  if(!rc)rc=hakios_ace6_gpu_fixed_prepare(&ops);
  if(!rc)rc=a6gb_body(p);
  if(!rc)rc=hakios_ace6_gpu_fixed_retire();
  if(!rc)rc=hakios_ace6_gpu_native_vm_detach_stopped();
 }else {
#endif
  rc=hakios_ace6_gpu_native_vm_run();
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 }
#endif
 a6nv_body_active=0;return rc;
}
static void a6nv_report(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 extern int hakios_ace6_gpu_client_profile(void);const int client_profile=hakios_ace6_gpu_client_profile();
 extern int hakios_ace6_gpu_client_enum_profile(void);const int enum_profile=hakios_ace6_gpu_client_enum_profile();
 extern int hakios_ace6_gpu_client_device_profile(void);const int device_profile=hakios_ace6_gpu_client_device_profile();
#else
 const int client_profile=0,enum_profile=0,device_profile=0;
#endif
 const Ace6NativeVmDeviceReport *r=hakios_ace6_gpu_native_vm_report();const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
 const int fixed=Ace6FixedNopProfile(),fill=Ace6TurnipFillProfile();
 hakios_tl("ace6-native-vm: phase=%u code=%u prepared=%u attached=%u detached=%u retired=%u holds=%u\n",r->phase,r->code,r->prepared,r->attached,r->detached,r->retired,r->holds);
 hakios_tl("ace6-native-vm: kernel=%u leaves=%u tables=%u clients=%u bytes=%u cpu-bytes=%u\n",r->kernel_objects,r->kernel_leaves,r->table_pages,r->clients,r->client_bytes,r->cpu_bytes);
 hakios_tl("ace6-native-vm: table-pa=%llx data-pa=%llx live-checks=%u reads=%u w32=%u w64=%u\n",(unsigned long long)r->table_pa,(unsigned long long)r->data_pa,r->live_checks,r->reads,r->writes32,r->writes64);
 hakios_tl("ace6-native-vm: denied=%u fault-calls=%u faulted=%u cp-released=%u immutable=%u active=%u\n",r->denied+a6nv_denied,r->fault_calls,r->faulted,c->released,c->immutable_checked,c->active);
 if(hakios_ace6_gpu_client_wide_profile())hakios_tl("ace6-wide-vm: aperture=%x client-start=%x client-bytes=%x table-bytes=%x table-pages=%u span-capacity=%u\n",Ace6WideVmAperture,Ace6WideClientStart,Ace6WideClientBytes,Ace6WideTableBytes,Ace6WideTablePages,Ace6WideSpanCapacity);
 const int pass=r->phase==4&&!r->code&&r->retired&&!r->holds&&r->kernel_objects==6&&r->kernel_leaves==46&&r->table_pages==(hakios_ace6_gpu_client_wide_profile()?Ace6WideTablePages:10)&&
  r->clients==3&&r->client_bytes==90112&&r->cpu_bytes==114688&&
  ((device_profile||fill)?(r->writes32>27&&r->writes64>68):(r->writes32==(fixed?33u:(client_profile&&!enum_profile)?57u:27u)&&r->writes64==(fixed?(Ace6FixedCrossProfile()?74u:70u):(client_profile&&!enum_profile)?112u:68u)))&&
  !r->denied&&!a6nv_denied&&!r->fault_calls&&c->released&&c->immutable_checked==(fixed?229360u:0x38000u)&&!c->active&&hakios_ace6_gpu_native_vm_can_return();
 if(fixed){if(Ace6AutomaticProfile())hakios_tl("ACE6 NATIVE VM AUTOMATIC %s; runtime jobs and snapshots retired.\n",pass?"PASS":"BLOCKED");else if(Ace6TurnipRenderProfile())hakios_tl("ACE6 NATIVE VM RENDER %s; task buffers and private graphics snapshot retired.\n",pass?"PASS":"BLOCKED");else if(Ace6TurnipCopyProfile())hakios_tl("ACE6 NATIVE VM COPY %s; task buffers and private streams retired.\n",pass?"PASS":"BLOCKED");else if(fill)hakios_tl("ACE6 NATIVE VM FILL %s; task buffers and private streams retired.\n",pass?"PASS":"BLOCKED");else if(Ace6FixedWriteProfile())hakios_tl("ACE6 NATIVE VM WRITE %s; task write mappings retired.\n",pass?"PASS":"BLOCKED");else hakios_tl("ACE6 NATIVE VM ACTIVE %s; fixed NOP mappings retired.\n",pass?"PASS":"BLOCKED");
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
  hakios_ace6_gpu_fixed_report();
#endif
 }else if(device_profile)hakios_tl("ACE6 NATIVE VM DEVICE %s; Turnip BO mappings retired; no GPU commands.\n",pass?"PASS":"BLOCKED");
 else if(enum_profile)hakios_tl("ACE6 NATIVE VM ENUM %s; metadata path retired; no GPU commands.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 NATIVE VM %s; live CB0 mappings retired; no GPU execution.\n",pass?"PASS":"BLOCKED");
}
#else
static int a6nv_topology(void *p,unsigned n,Ace6SmmuContextBank *b,const Ace6SmmuReadReport *r){(void)p;(void)n;(void)b;(void)r;return 0;}
#endif
