// SPDX-License-Identifier: BSD-2-Clause-Patent
// Board-input mapping follows Shad0w23333/UniXNU-Pagani_SM8750
// package/PaganiGpuBoard.cpp @ 25b110978fec628cc29bf5bd1b5b5ce830156bfd.
// All generated hardware values and firmware hashes are from Ace6 captures.
#include "Ace6GpuBoard.h"
#include "generated/Ace6GpuInputs.h"
#include "generated/Ace6GpuFirmwarePins.h"

namespace {
const uint32_t ddr[]=ACE6_GPU_DDR_KBPS;
const Adreno830Level bin0[]=ACE6_GPU_BIN0_LEVELS,bin1[]=ACE6_GPU_BIN1_LEVELS,bin2[]=ACE6_GPU_BIN2_LEVELS,
    bin3[]=ACE6_GPU_BIN3_LEVELS,bin4[]=ACE6_GPU_BIN4_LEVELS,bin5[]=ACE6_GPU_BIN5_LEVELS;
const Adreno830Level *const bins[]={bin0,bin1,bin2,bin3,bin4,bin5};
const uint8_t counts[]={ACE6_GPU_BIN0_COUNT,ACE6_GPU_BIN1_COUNT,ACE6_GPU_BIN2_COUNT,
    ACE6_GPU_BIN3_COUNT,ACE6_GPU_BIN4_COUNT,ACE6_GPU_BIN5_COUNT};
static_assert(ACE6_GPU_BIN_COUNT==Adreno830BinCount && ACE6_GPU_IRQ_SMMU_CB_COUNT==4 &&
              ACE6_GPU_WINDOW_LLCC_COUNT==Adreno830LlccWindows,"board array sizes");
Adreno830Firmware image(const Ace6GpuFirmwareView &view,const uint8_t (&pin)[32])
{
    Adreno830Firmware result={view.bytes,view.length,{}};
    for(unsigned i=0;i<32;++i)result.sha256[i]=pin[i];
    return result;
}
}

void Ace6GpuFillVoteInputs(Adreno830Board &board)
{
    const uint32_t speed[]=ACE6_GPU_BIN_SPEED,skuCount[]=ACE6_GPU_BIN_SKU_COUNT,
        sku[][Adreno830BinSkus]=ACE6_GPU_BIN_SKU,initial[]=ACE6_GPU_BIN_INITIAL;
    for(unsigned i=0;i<Adreno830BinCount;++i) {
        board.levels[i]=bins[i];board.level_count[i]=counts[i];board.initial_level[i]=uint8_t(initial[i]);
        board.bin_speed[i]=speed[i];board.bin_sku_count[i]=skuCount[i];
        for(unsigned j=0;j<Adreno830BinSkus;++j)board.bin_sku[i][j]=sku[i][j];
    }
    board.common_level_count=ACE6_GPU_COMMON_LEVEL_COUNT;
    board.ddr_kbps=ddr;board.ddr_levels=uint8_t(ACE6_GPU_DDR_KBPS_COUNT);
    const uint32_t cnoc[]=ACE6_GPU_CNOC_LEVELS,khz[]=ACE6_GPU_GMU_KHZ,vlvl[]=ACE6_GPU_GMU_VLVL;
    for(unsigned i=0;i<2;++i) {board.cnoc_levels[i]=cnoc[i];board.gmu_khz[i]=khz[i];board.gmu_vlvl[i]=vlvl[i];}
}

bool Ace6GpuFillBoard(Adreno830Board *b,const Ace6GpuFirmwareSet &fw,const Ace6GpuPolicy &policy)
{
    if(!b)return false;
    *b={};
    if(!fw.gmu.bytes || fw.gmu.length!=ACE6_GPU_FW_GMU_BYTES ||
       !fw.sqe.bytes || fw.sqe.length!=ACE6_GPU_FW_SQE_BYTES ||
       !fw.aqe.bytes || fw.aqe.length!=ACE6_GPU_FW_AQE_BYTES ||
       !fw.zap.bytes || fw.zap.length!=ACE6_GPU_FW_ZAP_BYTES || !policy.pool_mib || !policy.smmu_actlr)return false;
    b->magic=Adreno830BoardMagic;b->version=Adreno830BoardVersion;
    b->gpu=ACE6_GPU_WINDOW_GPU;b->rscc=ACE6_GPU_WINDOW_RSCC;b->cx_dbgc=ACE6_GPU_WINDOW_CX_DBGC;
    b->cx_misc=ACE6_GPU_WINDOW_CX_MISC;b->gmu=ACE6_GPU_WINDOW_GMU;b->gmu_ao=ACE6_GPU_WINDOW_GMU_AO;
    b->gpucc=ACE6_GPU_WINDOW_GPUCC;b->gcc=ACE6_GPU_WINDOW_GCC;b->smmu=ACE6_GPU_WINDOW_SMMU;
    b->cmd_db=ACE6_GPU_WINDOW_CMD_DB;b->smem=ACE6_GPU_WINDOW_SMEM;b->zap=ACE6_GPU_WINDOW_ZAP;
    b->qfprom=ACE6_GPU_WINDOW_QFPROM;b->rsc_drv2=ACE6_GPU_WINDOW_RSC_DRV2;
    b->aoss_msgram=ACE6_GPU_WINDOW_AOSS_MSGRAM;b->ipcc=ACE6_GPU_WINDOW_IPCC;b->tsens_tm=ACE6_GPU_WINDOW_TSENS_TM;
    const Adreno830Window llcc[]=ACE6_GPU_WINDOW_LLCC;
    for(unsigned i=0;i<Adreno830LlccWindows;++i)b->llcc[i]=llcc[i];
    b->chip_id=ACE6_GPU_CHIP_ID;b->soc_id=ACE6_GPU_SOC_ID;
    b->irq_gpu=ACE6_GPU_IRQ_GPU;b->irq_cx_host=ACE6_GPU_IRQ_CX_HOST;b->irq_hfi=ACE6_GPU_IRQ_HFI;b->irq_gmu=ACE6_GPU_IRQ_GMU;
    b->irq_smmu_global=ACE6_GPU_IRQ_SMMU_GLOBAL;
    const uint32_t banks[]=ACE6_GPU_IRQ_SMMU_CB;
    for(unsigned i=0;i<4;++i)b->irq_smmu_cb[i]=banks[i];
    b->irq_scm_waitq=ACE6_GPU_IRQ_SCM_WAITQ;
    b->sid_gpu=ACE6_GPU_SID_GPU;b->sid_lpac=ACE6_GPU_SID_LPAC;b->sid_gmu=ACE6_GPU_SID_GMU;
    // Driver context/slot policy; ownership is checked before any future claim.
    b->slot_gpu=0;b->slot_lpac=3;b->slot_gmu=1;b->cb_gpu=0;b->cb_gmu=2;
    b->smmu_actlr=policy.smmu_actlr;b->pool_mib=policy.pool_mib;
    b->qfprom_speedbin_offset=ACE6_GPU_QFPROM_SPEEDBIN_OFFSET;b->speedbin_bits=ACE6_GPU_SPEEDBIN_BITS;
    Ace6GpuFillVoteInputs(*b);
    b->ubwc_mode=ACE6_GPU_UBWC_MODE;b->min_access_length=ACE6_GPU_MIN_ACCESS_LENGTH;b->highest_bank_bit=16;
    b->gmu_fw=image(fw.gmu,ACE6_GPU_FW_GMU_SHA256);b->sqe_fw=image(fw.sqe,ACE6_GPU_FW_SQE_SHA256);
    b->aqe_fw=image(fw.aqe,ACE6_GPU_FW_AQE_SHA256);b->zap_fw=image(fw.zap,ACE6_GPU_FW_ZAP_SHA256);
    Adreno830KnobDefaults(&b->knobs);
    b->knobs.stop=0;b->knobs.actlr=policy.smmu_actlr;
    return true;
}
