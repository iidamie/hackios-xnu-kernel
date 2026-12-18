/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_SERVICE_H
#define ACE6_ZAP_SERVICE_H
#include "Sm8750Scm.h"
#include <stdint.h>
#include <stddef.h>
#include "ZapMapProbe.h"
#include "ExactZapWindow.h"
typedef struct {
 uint32_t phase,step,code,metadata_phase,gate_stage,gate_phase,attempted,completed,denied;
 uint32_t region_active,mapped,unmapped,metadata_bytes,span,loaded_bytes;
 uint32_t padding_checked,calls,waitq,interrupted,busy,elapsed_us;
 uint64_t metadata_phys;
 Sm8750SmcResult result[4];
 uint32_t meta_lo,meta_hi,fid[4],status[4],x0_lo[4],x0_hi[4],x1_lo[4],x1_hi[4],n_calls[4];
 uint32_t hold_for_cp,authenticated,cp_stop_proven,shutdown_completed;
} Ace6ZapSessionReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_zap_image(const uint8_t **,size_t *);
int hakios_ace6_gpu_zap_run(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_authenticate(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_resident(void);
int hakios_ace6_gpu_zap_shutdown(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_can_return(void);
int hakios_ace6_gpu_zap_prepare_return(void);
int hakios_ace6_gpu_zap_authorize(const uint64_t [8]);
void hakios_ace6_gpu_zap_observe(const uint64_t [8]);
const Ace6ZapSessionReport *hakios_ace6_gpu_zap_report(void);
int hakios_ace6_gpu_zap_mapping_probe(void);
const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void);
int hakios_ace6_gpu_zap_exact_mapping_probe(void);
#ifdef __cplusplus
}
#endif
#endif
