/* SPDX-License-Identifier: MIT */
/* Shared by the kernel service and the combined native16/pmap/SCM test.
 * Only the verified fixed-PA one-shot helper may supply this pointer.
 * No IOKit physical descriptor or broad native16 RAM alias is used. */
static uint64_t a6zap_auth_window;
static IOReturn a6zap_auth_region_map(void *,uint64_t phys,uint64_t bytes,volatile uint8_t **out)
{
 if(!out||phys!=UINT64_C(0x9b09a000)||bytes!=4096||a6zap_auth_window)return kIOReturnBadArgument;
 *out=nullptr;uint64_t va=0;
 if(hakios_ace6_zap_window_open(&va))return kIOReturnNoMemory;
 if(!va||(va&16383))return kIOReturnUnsupported; /* retained by the window lease */
 a6zap_auth_window=va;*out=reinterpret_cast<volatile uint8_t *>((uintptr_t)va);return kIOReturnSuccess;
}
static int a6zap_auth_region_unmap(void *)
{
 if(!a6zap_auth_window||hakios_ace6_zap_window_close())return -1;
 a6zap_auth_window=0;return 0;
}
static const Ace6ZapRegionOps a6zap_auth_region={nullptr,a6zap_auth_region_map,a6zap_auth_region_unmap,a6zap_barrier};
