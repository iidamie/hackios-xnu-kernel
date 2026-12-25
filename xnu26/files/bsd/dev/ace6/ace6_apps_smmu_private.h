#ifndef _ANNIBALE_APPS_SMMU_PRIVATE_H_
#define _ANNIBALE_APPS_SMMU_PRIVATE_H_

#include <stdbool.h>
#include <stdint.h>

/* Normal threads take the route mutex inside their own driver locks.
 * Prepare allocations and clocks before taking it. Loader return has
 * already stopped the other CPUs and uses the existing lockless cleanup.
 */
void ace6_apps_smmu_lock(void);
void ace6_apps_smmu_unlock(void);
void ace6_apps_smmu_set_ready(void);
bool ace6_apps_smmu_ready(void);

/* The speaker owns the final 128 KiB of the loader's low-DMA arena. */
#define ACE6_AUDIO_LOW_DMA_BYTES 0x20000u

/* The PCIe startup scan supplies SMRs it already read from the apps SMMU. */
#define ACE6_APPS_SMMU_MAX_SMRS 128u
void ace6_dpa_record_smrs(const uint32_t *smrs, uint32_t count);

#endif
