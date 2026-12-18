/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_MEMORY_SERVICE_H
#define ACE6_CP_MEMORY_SERVICE_H
#include <stdint.h>
#include <stddef.h>
#include "CoherenceService.h"
typedef struct {
 uint32_t phase,enabled,prepared,published,checked,released,code,active;
 uint32_t bytes,table_bytes,sqe_bytes,aqe_bytes,table_lo,table_hi,data_lo,data_hi;
 uint32_t execution_armed,execution_stopped,immutable_checked,mutable_bytes;
 uint32_t secure_armed,secure_completed;
 uint32_t post_armed,post_committed,post_checked,post_hash,post_retired,post_retire_hash;
 uint32_t memwrite_armed,memwrite_stopped,memwrite_fence,memwrite_scratch,memwrite_rptr,memwrite_shadow,memwrite_bv;
 uint32_t coherence_armed,coherence_retired;
 uint32_t nop_armed,nop_stopped,nop_checked;
} Ace6CpMemoryReport;
/* Private fixed-buffer view; native ABI remains unchanged. Available only
 * while the published backing is pinned; no allocation or mapping occurs. */
typedef struct {uintptr_t ring,memptrs;uint32_t ring_bytes,memptrs_bytes;uintptr_t pwrup;uint32_t pwrup_bytes;uintptr_t scratch;uint32_t scratch_bytes;} Ace6CpSetupView;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_images(const uint8_t **,size_t *,const uint8_t **,size_t *);
int hakios_ace6_gpu_cp_memory_enable(void);
int hakios_ace6_gpu_cp_memory_enabled(void);
unsigned hakios_ace6_gpu_cp_memory_active(void);
int hakios_ace6_gpu_cp_memory_prepare(void *,unsigned);
int hakios_ace6_gpu_cp_memory_publish(void);
int hakios_ace6_gpu_cp_memory_release(int);
int hakios_ace6_gpu_cp_memory_can_return(void);
int hakios_ace6_gpu_cp_memory_prepare_return(void);
const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void);
int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *);
int hakios_ace6_gpu_cp_memory_execution_begin(void);
int hakios_ace6_gpu_cp_memory_execution_stopped(int,int);
int hakios_ace6_gpu_cp_memory_secure_begin(void);
int hakios_ace6_gpu_cp_memory_secure_stopped(int,int);
int hakios_ace6_gpu_cp_memory_post_begin(int);
int hakios_ace6_gpu_cp_memory_post_commit(const void *,unsigned);
int hakios_ace6_gpu_cp_memory_memwrite_begin(int,int);
int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
int hakios_ace6_gpu_cp_memory_coherence_begin(void);
int hakios_ace6_gpu_cp_memory_coherence_retired(int);
int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
#ifdef __cplusplus
}
#endif
#endif
