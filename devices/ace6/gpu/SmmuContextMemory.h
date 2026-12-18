/* SPDX-License-Identifier: MIT */
#pragma once
#ifndef ACE6_SMMU_CONTEXT_MEMORY_H
#define ACE6_SMMU_CONTEXT_MEMORY_H
#include <stdint.h>
typedef struct {
 uintptr_t tables,data;
 uint64_t table_physical,data_physical;
 uint32_t table_bytes,data_bytes;
} Ace6SmmuBacking;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_smmu_memory_prepare(unsigned,unsigned,Ace6SmmuBacking *);
int hakios_ace6_gpu_smmu_memory_publish(unsigned);
int hakios_ace6_gpu_smmu_memory_release(unsigned);
unsigned hakios_ace6_gpu_smmu_memory_active(void);
#ifdef __cplusplus
}
#endif
#endif
