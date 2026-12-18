/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SERVICE_H
#define ACE6_COHERENCE_SERVICE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,enabled,operation,code,active,cpu_checked,leaf_phase,leaf_step,leaf_code;
 uint32_t leaf_stores,leaf_cleans,leaf_syncs,leaf_polls,rounds,read_phase,padding_checked;
 uint64_t table_pa,v4_pa,v9_pa,par[16];
 uint32_t leaf_index;
 uint64_t leaf_value;
} Ace6CoherenceReport;
typedef struct {
 void *cookie;int (*ready)(void *);
 int (*read32)(void *,uint32_t,uint32_t *);int (*write32)(void *,uint32_t,uint32_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
} Ace6CoherencePlatform;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_coherence_enable(void);
int hakios_ace6_gpu_coherence_enabled(void);
unsigned hakios_ace6_gpu_coherence_active(void);
int hakios_ace6_gpu_coherence_can_return(void);
int hakios_ace6_gpu_coherence_prepare_return(void);
int hakios_ace6_gpu_coherence_sources_check(void);
int hakios_ace6_gpu_coherence_v9_range(uint64_t *);
int hakios_ace6_gpu_coherence_leaf_insert(void);
int hakios_ace6_gpu_coherence_leaf_remove(int);
int hakios_ace6_gpu_coherence_observe_v4(unsigned,unsigned,int);
int hakios_ace6_gpu_coherence_dirty_v9(unsigned);
int hakios_ace6_gpu_coherence_observe_v9(unsigned,unsigned,unsigned,int);
const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void);
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void);
#ifdef __cplusplus
}
#endif
#endif
