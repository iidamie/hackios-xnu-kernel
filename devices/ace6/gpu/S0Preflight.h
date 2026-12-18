/* SPDX-License-Identifier: MIT */
#pragma once
#include "Ace6GpuBoard.h"
#include "NativeAdrenoFirmware.h"
#include "A830GmuFirmware.h"
#include "A830Votes.h"
#include <string.h>

/* Input preparation only. No power, SCM, SMMU, MMIO-write or DMA operation is
 * available here. Large snapshots/tables are supplied by the caller. This is
 * not adreno830_start() and does not qualify the complete S0 orchestrator. */
struct Ace6GpuS0Report {
    uint32_t phase,firmware_ok;
    IOReturn firmware[4],gmu,votes[2];
    bool passed;
};
static inline void Ace6GpuS0Run(const Ace6GpuFirmwareSet &fw,const Sm8750CmdDb &db,
                               uint32_t speed_bin,uint32_t soc_code,Adreno830Board *board,
                               A830GmuBlocks *blocks,A830VoteTables (&tables)[2],Ace6GpuS0Report *r)
{
    *r={};r->phase=1;
    r->gmu=kIOReturnNotReady;
    for(auto &v:r->firmware)v=kIOReturnNotReady;
    for(auto &v:r->votes)v=kIOReturnNotReady;
    if(!board || !blocks || !Ace6GpuFillBoard(board,fw,{128,0x303}))return;
    /* These are requested future allocator/ACTLR policies, never measurements. */
    const Adreno830Firmware images[]={board->gmu_fw,board->sqe_fw,board->aqe_fw,board->zap_fw};
    r->phase=2;
    for(unsigned i=0;i<4;++i) {
        NativeAdrenoFirmwareRules rules={images[i].length,{}};
        memcpy(rules.sha256,images[i].sha256,32);
        NativeAdrenoFirmwareView view{};
        r->firmware[i]=NativeAdrenoFirmware::validate(images[i].bytes,images[i].length,&rules,&view);
        if(r->firmware[i]!=kIOReturnSuccess)return;
        ++r->firmware_ok;
    }
    r->phase=3;
    r->gmu=A830GmuFirmware::parse(board->gmu_fw.bytes,size_t(board->gmu_fw.length),blocks);
    if(r->gmu!=kIOReturnSuccess)return;
    r->phase=4;
    for(unsigned i=0;i<2;++i) {
        const A830VoteInputs inputs={speed_bin,soc_code,0,i?uint32_t(A830VotesFullTable):0u};
        r->votes[i]=A830Votes::build(db,*board,inputs,&tables[i]);
        if(r->votes[i]!=kIOReturnSuccess)return;
    }
    r->phase=5;r->passed=true;
}
