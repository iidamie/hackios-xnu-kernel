/* SPDX-License-Identifier: MIT */
#include "HfiProtocol.h"
static bool a6ht_ready;
extern "C" int hakios_ace6_gpu_hfi_tables_prepare(void)
{
 if(a6ht_ready)return 0;
 if(hakios_ace6_gpu_inputs_copy(&ace6_s0_db,sizeof ace6_s0_db,&ace6_s0_input,sizeof ace6_s0_input))return -1;
 Ace6GpuS0Report report{};
 Ace6GpuS0Run(ace6_gpu_s0_firmware,ace6_s0_db,A830VotesNoFuse,ace6_s0_input.soc.soc_code,&ace6_s0_board,&ace6_s0_blocks,ace6_s0_tables,&report);
 a6ht_ready=report.passed;bzero(&ace6_s0_db,sizeof ace6_s0_db);return a6ht_ready?0:-1;
}
extern "C" const void *hakios_ace6_gpu_hfi_tables(void){return a6ht_ready?&ace6_s0_tables[1]:nullptr;}
