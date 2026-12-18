// SPDX-License-Identifier: MIT
#include <Base.h>

VOID PlatformInitialize (VOID)
{
  // Preserve ABL's display/IOMMU configuration for the diagnostic-only stage.
  // Do not detach display streams, initialize other cores, vote rails or clocks.
}
