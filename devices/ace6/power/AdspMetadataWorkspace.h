// SPDX-License-Identifier: MIT
#ifndef ACE6_ADSP_METADATA_WORKSPACE_H
#define ACE6_ADSP_METADATA_WORKSPACE_H
#ifndef ACE6_UEFI_TYPES
#include <stdint.h>
#endif
#define AP_METADATA_BASE 0xc2400000ULL
#define AP_METADATA_BYTES 0x8000ULL
#define AP_METADATA_SLOT 0x4000ULL
static int ap_workspace(uint64_t payload_base,uint64_t payload_bytes,uint64_t reserve,uint64_t dma,uint64_t dma_bytes,uint64_t meta,uint64_t size){
 return payload_base==0xc0000000ULL&&payload_bytes>=8&&payload_bytes<=0x2000000&&reserve==0x4000000&&dma==0xc2000000ULL&&dma_bytes==0x400000&&meta==AP_METADATA_BASE&&size==AP_METADATA_BYTES&&meta>=dma+dma_bytes&&meta+size<=payload_base+reserve;
}
#endif
