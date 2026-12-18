// SPDX-License-Identifier: MIT
#ifndef ACE6_ADSP_FIRMWARE_PLACEMENT_H
#define ACE6_ADSP_FIRMWARE_PLACEMENT_H
#include "AdspFirmwareLayout.h"
// The APFS extent is unchanged. The loader must place DT/boot_args after the tail.
static uint64_t af_dt_address(uint64_t disk,uint64_t disk_bytes,uint64_t base,uint64_t end){
 if(disk!=0x908000000ULL||disk_bytes!=0x939fc000ULL||base!=0x900000000ULL||end!=0xa80000000ULL)return 0;
 if(ACE6_ADSP_FW_BASE!=disk+disk_bytes||ACE6_ADSP_FW_BYTES>0x4000000||ACE6_ADSP_FW_END!=ACE6_ADSP_FW_BASE+ACE6_ADSP_FW_BYTES||(ACE6_ADSP_FW_END&0x3fff)||ACE6_ADSP_FW_END>end-0x4014000)return 0;
 return ACE6_ADSP_FW_END;
}
#endif
