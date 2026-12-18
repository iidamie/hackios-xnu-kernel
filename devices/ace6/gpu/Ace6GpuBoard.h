// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Adreno830Board.h"

struct Ace6GpuFirmwareView {const uint8_t *bytes;uint64_t length;};
struct Ace6GpuFirmwareSet {Ace6GpuFirmwareView gmu,sqe,aqe,zap;};
// Caller-selected bring-up policy, not measured hardware facts. Memory backing,
// context ownership and the effective ACTLR still require on-device validation.
struct Ace6GpuPolicy {uint32_t pool_mib,smmu_actlr;};

void Ace6GpuFillVoteInputs(Adreno830Board &board);

// Fill the driver's only board input. No MMIO, SMC, allocation, IRQ attachment,
// firmware execution or startup occurs. Vendor bytes stay owned by the caller.
// The returned board is stopped at S0 by default; later stages are explicit.
bool Ace6GpuFillBoard(Adreno830Board *out,const Ace6GpuFirmwareSet &firmware,const Ace6GpuPolicy &policy);
