/* SPDX-License-Identifier: MIT */
#include <pexpert/pexpert.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
#include <libkern/libkern.h>
extern "C" {
void hakios_tl(const char *,...) __printflike(1,2);
int hakios_ace6_gpu_inputs_copy(void *,size_t,void *,size_t);
void hakios_ace6_gpu_inputs_schedule_return(void);
vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
void ml_io_unmap(vm_offset_t,vm_size_t);
}
static Adreno830Board ace6_s0_board;
static Sm8750CmdDb ace6_s0_db;
static Ace6GpuInputReport ace6_s0_input;
static A830GmuBlocks ace6_s0_blocks;
static A830VoteTables ace6_s0_tables[2];
static int ace6_s0_fuse_read(void *p,uint32_t offset,uint32_t *out)
{
    if(!out || offset!=ACE6_GPU_QFPROM_SPEEDBIN_OFFSET)return -1;
    __asm__ volatile("dsb sy":::"memory");
    *out=*(volatile const uint32_t *)(uintptr_t(p)+offset);
    __asm__ volatile("dsb sy":::"memory");
    return 0;
}
extern "C" void hakios_ace6_gpu_s0_init(void);
extern "C" void hakios_ace6_gpu_s0_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_s0",&enabled,sizeof enabled);
    if(enabled!=1)return;
    const int copied=hakios_ace6_gpu_inputs_copy(&ace6_s0_db,sizeof ace6_s0_db,&ace6_s0_input,sizeof ace6_s0_input);
    uint32_t speed=A830VotesNoFuse;int fuse_status=Sm8750SocInfoIoError;
    const Ace6GpuInputWindow qfprom=ACE6_GPU_WINDOW_QFPROM;
    uintptr_t fuse=0;unsigned maps=0,unmaps=0;
    if(!copied) {
        fuse=ml_io_map_unmappable(qfprom.physical,qfprom.bytes,VM_WIMG_IO);
        if(fuse) {
            ++maps;const Sm8750SocInfoIo io={reinterpret_cast<void *>(fuse),ace6_s0_fuse_read};
            fuse_status=Sm8750SpeedBinRead(&io,ACE6_GPU_QFPROM_SPEEDBIN_OFFSET,0,ACE6_GPU_SPEEDBIN_BITS,&speed);
            ml_io_unmap(fuse,qfprom.bytes);++unmaps;
        }
    }
    /* Failure leaves the upstream common-table fallback; the fuse is not a gate. */
    if(fuse_status!=Sm8750SocInfoOk)speed=A830VotesNoFuse;
    hakios_tl("ace6-gpu-s0: inputs=%d soc=%u code=%x reads=%u refused=%u failed=%u maps=%u/%u\n",
              copied,ace6_s0_input.soc.id,ace6_s0_input.soc.soc_code,ace6_s0_input.reads,
              ace6_s0_input.refused,ace6_s0_input.io_failed,ace6_s0_input.maps,ace6_s0_input.unmaps);
    hakios_tl("ace6-gpu-s0: fuse-status=%d speed=%x maps=%u/%u (observation; common levels only)\n",fuse_status,speed,maps,unmaps);
    Ace6GpuS0Report report{};
    if(!copied)Ace6GpuS0Run(ace6_gpu_s0_firmware,ace6_s0_db,speed,ace6_s0_input.soc.soc_code,
                          &ace6_s0_board,&ace6_s0_blocks,ace6_s0_tables,&report);
    hakios_tl("ace6-gpu-s0: phase=%u firmware-ok=%u statuses=%x/%x/%x/%x gmu=%x\n",report.phase,report.firmware_ok,
              report.firmware[0],report.firmware[1],report.firmware[2],report.firmware[3],report.gmu);
    hakios_tl("ace6-gpu-s0: blocks=%u metadata=%u data=%u requests=%u end=%x versions=%x core=%x pwr=%x hfi=%x\n",
              ace6_s0_blocks.count,ace6_s0_blocks.metadata,ace6_s0_blocks.data,ace6_s0_blocks.requests,
              ace6_s0_blocks.end,ace6_s0_blocks.versions,ace6_s0_blocks.core,ace6_s0_blocks.pwr,ace6_s0_blocks.hfi);
    for(unsigned i=0;i<2;++i) {
        const auto &t=ace6_s0_tables[i];
        hakios_tl("ace6-gpu-s0: table=%u status=%x levels=%u initial=%u gx=%u cx=%u ddr=%u acd=%u err=%u/%u/%u\n",
                  i,report.votes[i],t.levels,t.initial,t.gx_count,t.cx_count,t.ddr_levels,t.acd_levels,
                  t.error_step,t.error_value,t.error_resource);
    }
    const bool pass=!copied&&report.passed&&maps==unmaps;
    bzero(&ace6_s0_db,sizeof ace6_s0_db);
    bzero(&ace6_s0_blocks,sizeof ace6_s0_blocks);
    bzero(ace6_s0_tables,sizeof ace6_s0_tables);
    bzero(&ace6_s0_board,sizeof ace6_s0_board);
    hakios_tl("ACE6 GPU S0 PREFLIGHT %s; firmware and vote tables only, no GPU start or vote issued.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
