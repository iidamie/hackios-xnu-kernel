/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SERVICE_H
#define ACE6_NATIVE_VM_SERVICE_H
#include "SmmuContextMemory.h"
#include "ArmSmmu4KContext.h"
typedef struct {
 void *cookie;
 int (*thread)(void *);int (*owned)(void *,uint64_t,size_t);
 int (*inactive)(void *,uint64_t,size_t);int (*stopped)(void *);
 int (*retired)(void *,uint64_t);
 int (*read32)(void *,uint32_t,uint32_t *);
 int (*write32)(void *,uint32_t,uint32_t);int (*write64)(void *,uint32_t,uint64_t);
 int (*barrier)(void *);
} Ace6NativeVmPlatform;
typedef struct {
 uint32_t enabled,phase,code,prepared,attached,detached,retired;
 uint32_t kernel_objects,kernel_leaves,table_pages,holds,clients,client_bytes,cpu_bytes;
 uint32_t live_checks,reads,writes32,writes64,denied,fault_calls,faulted;
 uint64_t table_pa,data_pa;
} Ace6NativeVmDeviceReport;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
int hakios_ace6_gpu_native_vm_enable(void);
int hakios_ace6_gpu_native_vm_enabled(void);
int hakios_ace6_gpu_native_vm_prepare(const Ace6NativeVmPlatform *,uint32_t,uint32_t,uint32_t,const Ace6SmmuBacking *,ArmSmmu4KConfig *,ArmSmmu4KResult *);
int hakios_ace6_gpu_native_vm_run(void);
/* Split lifecycle for a CP owner: attach before starting masters, drain the
 * service and prove full master stop before detach, clear roots before retire. */
int hakios_ace6_gpu_native_vm_attach(void);
int hakios_ace6_gpu_native_vm_detach_stopped(void);
void *hakios_ace6_gpu_native_vm_live(void);
int hakios_ace6_gpu_native_vm_retire(void);
int hakios_ace6_gpu_native_vm_can_return(void);
int hakios_ace6_gpu_native_vm_prepare_return(void);
const Ace6NativeVmDeviceReport *hakios_ace6_gpu_native_vm_report(void);
void *hakios_ace6_gpu_cp_native_owner(unsigned);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_enabled(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_prepare_return(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif
