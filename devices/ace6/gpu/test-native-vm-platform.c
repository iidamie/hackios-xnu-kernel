/* SPDX-License-Identifier: MIT */
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define ACE6_NATIVE_VM_HOST 1
#include "NativeVmService.h"
#include "CpMemoryService.h"
#include "SmmuContextLease.h"
#include "SmmuStreamLease.h"
#include <stdarg.h>
#include <stdio.h>
extern int host_read(uint32_t,uint32_t *),host_write32(uint32_t,uint32_t),host_write64(uint32_t,uint64_t),host_barrier(void),host_master(void);
extern int host_prepare(unsigned,unsigned,Ace6SmmuBacking *),host_publish(unsigned),host_release(unsigned);
static Ace6SmmuContextLease ace6_context_lease;static Ace6SmmuStreamLease ace6_stream_lease;
static Ace6SmmuReadReport a6ct_survey;
static struct {unsigned active;uintptr_t address;} a6ct_window={1,0};
static unsigned a6ct_w32,a6ct_w64;static uint64_t ticks;
static uintptr_t a6nv_current_thread(void){return 1;}
static int a6gc_thread(void *p){(void)p;return 1;}
static int a6st_master_idle(void *p){(void)p;return host_master();}
static int a6ct_read(void *p,uint32_t off,uint32_t *v){(void)p;int allowed=Ace6SmmuReadAllowed(&a6ct_survey,off);
 if(a6ct_survey.layout&&(off==0x207f4||off==0x227f4))allowed=1;return allowed?host_read(off,v):-1;}
static int a6ct_write32(void *p,uint32_t off,uint32_t value){(void)p;
 if(!Ace6ContextWriteAllowed(&ace6_context_lease,off,4,value)&&!Ace6StreamWriteAllowed(&ace6_stream_lease,off,value))return -1;
 a6ct_w32++;return host_write32(off,value);}
static int a6ct_write64(void *p,uint32_t off,uint64_t value){(void)p;
 if(!Ace6ContextWriteAllowed(&ace6_context_lease,off,8,value))return -1;a6ct_w64++;return host_write64(off,value);}
static int a6nv_host_store32(uint32_t off,uint32_t value){a6ct_w32++;return host_write32(off,value);}
static int a6nv_host_store64(uint32_t off,uint64_t value){a6ct_w64++;return host_write64(off,value);}
static int a6nv_host_barrier(void){return host_barrier();}
static void hakios_tl(const char *format,...){(void)format;}
#ifdef ACE6_NATIVE_VM_SPLIT_TEST
extern int host_split_run(void);
#define hakios_ace6_gpu_native_vm_run host_split_run
#endif
#include "XnuNativeVmPlatform.inc"
#ifdef ACE6_NATIVE_VM_SPLIT_TEST
#undef hakios_ace6_gpu_native_vm_run
#endif
static uint64_t now(void *p){(void)p;return ++ticks;}
static int delay(void *p,unsigned us){(void)p;ticks+=us;return 0;}
static int prepare(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b){(void)p;return host_prepare(n,bits,b);}
static int publish(void *p,unsigned n){(void)p;return host_publish(n);}
static int release(void *p,unsigned n){(void)p;
 if(!n&&hakios_ace6_gpu_native_vm_retire())return -1;return host_release(n);}
static const Ace6SmmuContextOps a6ct_ops={NULL,0x40000,a6gc_thread,a6ct_read,a6ct_write32,a6ct_write64,now,delay,prepare,publish,release,NULL,NULL,a6nv_topology};
static int stage(void *p,const Ace6SmmuContextOps *o,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r){
 (void)p;const Ace6StreamMasterOps m={NULL,a6st_master_idle};return Ace6StreamRunWithBody(o,&m,&ace6_stream_lease,c,r,a6nv_body,c);}
int ace6_test_pipeline(void){if(a6nv_begin())return -1;const Ace6ContextStage s={NULL,stage};
 return Ace6ContextRunStages(&a6ct_ops,&ace6_context_lease,&a6ct_survey,1,&s);}
unsigned ace6_test_prepared(void){return ace6_context_lease.prepared;}
unsigned ace6_test_mutated(void){return ace6_context_lease.mutated;}
void ace6_test_status(void){fprintf(stderr,"context phase=%u step=%u code=%u prepared=%u enabled=%u released=%u stream phase=%u step=%u code=%u native-denied=%u\n",
 ace6_context_lease.phase,ace6_context_lease.step,ace6_context_lease.code,ace6_context_lease.prepared,ace6_context_lease.enabled,
 ace6_context_lease.released,ace6_stream_lease.phase,ace6_stream_lease.step,ace6_stream_lease.code,a6nv_denied);}
unsigned ace6_test_complete(void){return Ace6ContextCanReturn(&ace6_context_lease)&&Ace6StreamCanReturn(&ace6_stream_lease)&&
 ace6_context_lease.released==2&&ace6_context_lease.syncs==4&&ace6_stream_lease.detached==7;}
