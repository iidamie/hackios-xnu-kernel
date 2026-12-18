/* SPDX-License-Identifier: MIT */
#ifndef HAKIOS_ACE6_GPU_STAGE26_H
#define HAKIOS_ACE6_GPU_STAGE26_H

#include <stdint.h>

enum {
	Ace6GpuStageInputs = 1,
	Ace6GpuStageGmu = 3,
	Ace6GpuStageCpSetup = 4,
	Ace6GpuStageMeInit = 5,
	Ace6GpuStageZapAuth = 6,
	Ace6GpuStageSecureExit = 7,
	Ace6GpuStagePostConfig = 8,
	Ace6GpuStageMemWrite = 9,
	Ace6GpuStageCpStop = 10,
	Ace6GpuStagePasShutdown = 11,
	Ace6GpuStageGmuCleanup = 12,
	Ace6GpuStageComplete = 13,
	Ace6GpuStageZapMap = 14,
	Ace6GpuStageZapInitImage = 15,
	Ace6GpuStageZapMemSetup = 16,
	Ace6GpuStageZapAuthReset = 17,
	Ace6GpuStageZapUnmap = 18,
	Ace6GpuStageGmuHfi = 19,
	Ace6GpuStageZapLoad = 20,
	Ace6GpuStageCpFill = 21,
	Ace6GpuStageCpCopy = 22,
};

#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t hakios_ace6_gpu_batch_stage;
void Ace6GpuBatchStage(uint32_t stage);
#ifdef __cplusplus
}
#endif

#endif
