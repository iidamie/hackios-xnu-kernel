#include <kern/locks.h>
#include "ace6_apps_smmu_private.h"

extern lck_mtx_t hakios_smmu_lock;

void
ace6_apps_smmu_lock(void)
{
	lck_mtx_lock(&hakios_smmu_lock);
}

void
ace6_apps_smmu_unlock(void)
{
	lck_mtx_unlock(&hakios_smmu_lock);
}

/* PLQ110's PCIe host brings up the path to the Apps SMMU registers. */
static _Atomic bool apps_smmu_ready;

void
ace6_apps_smmu_set_ready(void)
{
	apps_smmu_ready = true;
}

bool
ace6_apps_smmu_ready(void)
{
	return apps_smmu_ready;
}
