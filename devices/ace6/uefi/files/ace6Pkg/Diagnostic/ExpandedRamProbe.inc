// SPDX-License-Identifier: MIT
// Called only after the full ABI-v3 window is held as EfiLoaderData.
// Two address-dependent patterns at first/last pages of every 2 MiB block.
// This deliberately samples 6144 pages; it is not an exhaustive RAM test.
#ifndef ACE6_HOST_EXPANDED_TEST
STATIC BOOLEAN ExpandedTranslation (UINT64 Pa)
{
  UINT64 Saved, Par;
  BOOLEAN Ok;
  __asm__ volatile ("mrs %0, par_el1" : "=r" (Saved));
  __asm__ volatile ("at s1e1r, %1; isb; mrs %0, par_el1" : "=r" (Par) : "r" (Pa) : "memory");
  Ok = !(Par & 1) && (Par & 0x0000FFFFFFFFF000ULL) == Pa;
  __asm__ volatile ("at s1e1w, %1; isb; mrs %0, par_el1" : "=r" (Par) : "r" (Pa) : "memory");
  Ok = Ok && !(Par & 1) && (Par & 0x0000FFFFFFFFF000ULL) == Pa;
  __asm__ volatile ("msr par_el1, %0; isb" :: "r" (Saved) : "memory");
  return Ok;
}
#endif

STATIC BOOLEAN ExpandedRamPrecheck (VOID)
{
  STATIC CONST UINT64 Salts[] = {0xA5A55A5A01234567ULL, 0x5A5AA5A5FEDCBA98ULL};
  UINT64 Samples = 0;
  Line ("=== ACE6 EXPANDED 6 GiB COMBINED PRECHECK V33 ===\r\n");
  for (UINTN Pass = 0; Pass < ARRAY_SIZE (Salts); Pass++) {
    for (UINT64 Block = ACE6_KERNEL_BASE; Block < ACE6_KERNEL_END; Block += 0x200000ULL) {
      for (UINTN Edge = 0; Edge < 2; Edge++) {
        UINT64 Pa = Block + (Edge ? 0x1FF000ULL : 0);
        if (!ExpandedTranslation (Pa)) {
          Line ("EXPANDED RAM BLOCKED: translation PA=%Lx\r\n", Pa); return FALSE;
        }
        volatile UINT64 *First = (VOID *)(UINTN)Pa;
        volatile UINT64 *Last = (VOID *)(UINTN)(Pa + 4088);
        *First = Salts[Pass] ^ Pa; *Last = Salts[Pass] ^ (Pa + 4088);
        WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)Pa, 8);
        WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Pa + 4088), 8);
      }
    }
    MemoryFence ();
    for (UINT64 Block = ACE6_KERNEL_BASE; Block < ACE6_KERNEL_END; Block += 0x200000ULL) {
      for (UINTN Edge = 0; Edge < 2; Edge++) {
        UINT64 Pa = Block + (Edge ? 0x1FF000ULL : 0);
        for (UINTN Word = 0; Word < 2; Word++) {
          UINT64 Address = Pa + (Word ? 4088 : 0);
          UINT64 Actual = *(volatile UINT64 *)(UINTN)Address;
          if (Actual != (Salts[Pass] ^ Address)) {
            Line ("EXPANDED RAM FAILED: PA=%Lx actual=%Lx\r\n", Address, Actual); return FALSE;
          }
          Samples++;
        }
      }
    }
  }
  Line ("EXPANDED RAM samples=%Lu; 2 words/edge page, two passes.\r\n", Samples);
  Line ("ACE6 EXPANDED RAM PRECHECK PASS; 6 GiB owned, block edges sampled.\r\n");
  return TRUE;
}
