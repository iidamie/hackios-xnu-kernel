/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
typedef struct {void *cookie;int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);int (*delay)(void *,uint32_t);} Ace6HfiOps;
typedef struct {uint32_t phase,rc,sent,acks,step,reason,hdr,value,expected,io_failed,locks,timeouts,status[10],raw_acks,stale_acks;
 uint32_t vote_enabled,vote_level,vote_bus,vote_khz,votes,vote_header,gx_vote,dep_vote;} Ace6HfiReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_hfi_tables_prepare(void);
const void *hakios_ace6_gpu_hfi_tables(void);
int hakios_ace6_gpu_hfi_memory_enable(void);
int hakios_ace6_gpu_hfi_initial_vote_enable(void);
int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *);
int hakios_ace6_gpu_hfi_can_return(void);
int hakios_ace6_gpu_hfi_prepare_return(void);
int hakios_ace6_gpu_hfi_initialize(void *,uint32_t);
int hakios_ace6_gpu_hfi_run(void);
void hakios_ace6_gpu_hfi_stop(void);
const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void);
#ifdef __cplusplus
}
#endif
