#include <kern/locks.h>
#include "annibale_apps_smmu_private.h"

extern lck_mtx_t hakios_smmu_lock;

void
annibale_apps_smmu_lock(void)
{
	lck_mtx_lock(&hakios_smmu_lock);
}

void
annibale_apps_smmu_unlock(void)
{
	lck_mtx_unlock(&hakios_smmu_lock);
}
