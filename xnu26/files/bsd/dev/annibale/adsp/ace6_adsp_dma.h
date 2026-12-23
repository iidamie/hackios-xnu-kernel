/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_DMA_H
#define ACE6_ADSP_DMA_H

#include <stdbool.h>
#include <stdint.h>
#include <mach/vm_types.h>

#define ACE6_FASTRPC_SLOT_BYTES 0x20000u

/* Each caller owns a dedicated SMMU domain. Release only after ADSP DMA has stopped. */
bool ace6_adsp_pcm_dma_start(volatile uint8_t **memory, uint64_t *address);
void ace6_adsp_pcm_dma_report_fault(void);
bool ace6_adsp_pcm_dma_release(void);
bool ace6_fastrpc_dma_start(vm_offset_t *memory, uint64_t *iova);
bool ace6_fastrpc_dma_release(void);
void ace6_adsp_dma_publish(const volatile void *address, uint32_t size);

#endif
