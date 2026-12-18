/* SPDX-License-Identifier: MIT */
#pragma once
#include "GmuStage.h"
#include "Sm8750CmdDb.h"
#include "ArmSmmu4K.h"
#include "Sm8750Scm.h"

typedef struct {
	uint32_t global, cb0, cb2;
} Ace6CpSmmuFaults;

typedef struct {
	void *cookie;
	int (*idle)(void *);
	int (*read)(void *, uint32_t, uint32_t *);
	int (*write)(void *, uint32_t, uint32_t);
	uint64_t (*now)(void *);
	int (*delay)(void *, uint32_t);
	int (*retain_gx_rails)(void *, const uint32_t *, const uint32_t *);
	int (*close_cp_mmio)(void *);
	unsigned (*cp_ready)(void *);
	int (*cp_smmu_route)(void *, uint32_t *);
	int (*cp_smmu_faults)(void *, Ace6CpSmmuFaults *);
	uint8_t *cp_data;
	bool cp_execute;
	bool cp_transfers;
	const Sm8750ScmOps *zap_ops;
} Ace6GmuBootPlatform;

#ifdef __cplusplus
extern "C" {
#endif
int ace6_gmu_votes_prepare(const Sm8750CmdDb *, uint32_t soc_code);
int ace6_gpu_cp_geometry(uint32_t *table_bytes, uint32_t *data_bytes);
int ace6_gpu_cp_fill(uint8_t *, uint32_t);
int ace6_gpu_cp_check(const uint8_t *, uint32_t);
int ace6_gpu_cp_describe(uint64_t, ArmSmmu4KRange *, unsigned, unsigned *);
uint8_t *ace6_gpu_zap_alloc(uint64_t *);
void ace6_gpu_zap_free(uint8_t *, uint64_t);
int ace6_gpu_zap_authorize(const uint64_t [8]);
void ace6_gpu_zap_observe(const uint64_t [8]);
int ace6_gmu_boot_run(const Ace6GmuBootPlatform *, const Ace6GmuImage *,
    uint8_t *data, uint32_t bytes, unsigned *device_wrote);
int ace6_gmu_boot_finish(void);
int ace6_gpu_gx_finish(void);
void ace6_gmu_boot_report(unsigned maps, unsigned unmaps);
#ifdef __cplusplus
}
#endif
