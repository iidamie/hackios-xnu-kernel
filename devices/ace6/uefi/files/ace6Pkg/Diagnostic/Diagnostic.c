// SPDX-License-Identifier: MIT
#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/BaseLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/PrintLib.h>
#include <Library/SerialPortLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "LaunchConfig.h"
#include "RamMapProbe.h"
#include "TouchStateProbe.h"
#if ACE6_RAM_ALLOC_PROBE || ACE6_LAUNCH_HIGH_RAM
#include <Library/DxeServicesTableLib.h>
#endif
#if ACE6_LAUNCH_HIGH_RAM
#define HAKIOS_ACE6_HIGH_RAM 1
#endif
#if ACE6_LAUNCH_EXPANDED_RAM
#define HAKIOS_ACE6_EXPANDED_RAM 1
#endif
#if ACE6_LAUNCH_RAM_ROOT
#define HAKIOS_ACE6_RAM_ROOT 1
#endif

typedef UINT64 uint64_t;
typedef UINTN uintptr_t;
#include "return-path.h"
#if ACE6_LAUNCH_ENABLED
#include <Library/BaseMemoryLib.h>
#include <Library/DxeServicesLib.h>
#include <Protocol/LoadedImage.h>
#define ACE6_UEFI_TYPES 1
#include "early-loader-contract.h"
#endif

STATIC UINT64 MapBuffer[8192];

// Candidate ranges derived from the V3 DXE map and checked against the FDT.
// This diagnostic claims and releases them only; it never starts a kernel.
#define TEST_PAYLOAD_BASE  0xC0000000ULL
#define TEST_PAYLOAD_BYTES 0x04000000ULL
#define TEST_KERNEL_BASE   0xC4000000ULL
#define TEST_KERNEL_BYTES  0x10000000ULL

STATIC VOID Line (CONST CHAR8 *Format, ...)
{
  CHAR8 Buffer[256];
  VA_LIST Args;
  VA_START (Args, Format);
  UINTN Length = AsciiVSPrint (Buffer, sizeof (Buffer), Format, Args);
  VA_END (Args);
  SerialPortWrite ((UINT8 *)Buffer, Length);
}

#if ACE6_TOUCH_STATE_PROBE
#include "TouchStateProbe.inc"
#endif

#if ACE6_RAM_MAP_PROBE
#if ACE6_LAUNCH_ENABLED
#error Map probe must never contain an enabled kernel launcher
#endif
STATIC BOOLEAN HighRamMapProbe (VOID)
{
  UINT64 SavedPar, Par, Pa;
  UINTN Checked = 0;
  __asm__ volatile ("mrs %0, PAR_EL1" : "=r" (SavedPar));
  Line ("=== ACE6 HIGH-RAM MAP PROBE V22 ===\r\n");
  Line ("MAP-ONLY base=%Lx bytes=%Lx; no candidate loads/stores.\r\n",
        (UINT64)ACE6_RAM_PROBE_BASE, (UINT64)ACE6_RAM_PROBE_BYTES);
  // AT checks stage-1 translation permissions without accessing the target
  // memory. The table walker reads only existing firmware page tables.
  // Check every 2 MiB block's first/last page for both read and write access.
  for (UINT64 Offset = 0; Offset < ACE6_RAM_PROBE_BYTES; Offset += 0x200000ULL) {
    for (UINTN Edge = 0; Edge < 2; Edge++) {
      Pa = ACE6_RAM_PROBE_BASE + Offset + (Edge ? 0x1FF000ULL : 0);
      __asm__ volatile ("at s1e1r, %1\n isb\n mrs %0, par_el1"
                        : "=r" (Par) : "r" (Pa) : "memory");
      if ((Par & 1) || (Par & 0x0000FFFFFFFFF000ULL) != Pa) goto Failed;
      __asm__ volatile ("at s1e1w, %1\n isb\n mrs %0, par_el1"
                        : "=r" (Par) : "r" (Pa) : "memory");
      if ((Par & 1) || (Par & 0x0000FFFFFFFFF000ULL) != Pa) goto Failed;
      Checked++;
    }
  }
  __asm__ volatile ("msr PAR_EL1, %0\n isb" :: "r" (SavedPar) : "memory");
  Line ("MAP CHECK pages=%Lu; sampled 2MiB block boundaries.\r\n", (UINT64)Checked);
  Line ("ACE6 HIGH-RAM MAP PASS; no RAM access or XNU executed.\r\n");
  Line ("Allocation, contents and XNU use remain UNQUALIFIED.\r\n");
  return TRUE;
Failed:
  __asm__ volatile ("msr PAR_EL1, %0\n isb" :: "r" (SavedPar) : "memory");
  Line ("HIGH-RAM MAP FAILED: VA=%Lx PAR=%Lx checked=%Lu\r\n", Pa, Par, (UINT64)Checked);
  return FALSE;
}
#endif

#if ACE6_RAM_ALLOC_PROBE
#if ACE6_RAM_PATTERN_PROBE
STATIC BOOLEAN HighRamPatternProbe (VOID)
{
  STATIC CONST UINTN Offsets[] = {0, 8, 4080, 4088};
  STATIC CONST UINT64 Salts[] = {0xA5A55A5A01234567ULL, 0x5A5AA5A5FEDCBA98ULL};
  UINT64 Samples = 0;
  Line ("=== ACE6 HIGH-RAM PATTERN PROBE V24 ===\r\n");
  Line ("Testing four 64-bit words/page, two address-correlated patterns.\r\n");
  for (UINTN Pass = 0; Pass < ARRAY_SIZE (Salts); Pass++) {
    for (UINT64 Offset = 0; Offset < ACE6_RAM_PROBE_BYTES; Offset += EFI_PAGE_SIZE) {
      UINT64 Address = ACE6_RAM_PROBE_BASE + Offset;
      for (UINTN I = 0; I < ARRAY_SIZE (Offsets); I++) {
        volatile UINT64 *Word = (VOID *)(UINTN)(Address + Offsets[I]);
        *Word = Salts[Pass] ^ (Address + Offsets[I]);
      }
      // Push sampled lines to memory and invalidate them before comparison.
      WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)Address, 16);
      WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)(Address + 4080), 16);
    }
    MemoryFence ();
    for (UINT64 Offset = 0; Offset < ACE6_RAM_PROBE_BYTES; Offset += EFI_PAGE_SIZE) {
      UINT64 Address = ACE6_RAM_PROBE_BASE + Offset;
      for (UINTN I = 0; I < ARRAY_SIZE (Offsets); I++) {
        volatile UINT64 *Word = (VOID *)(UINTN)(Address + Offsets[I]);
        UINT64 Expected = Salts[Pass] ^ (Address + Offsets[I]);
        UINT64 Actual = *Word;
        if (Actual != Expected) {
          Line ("RAM PATTERN FAILED pass=%Lu PA=%Lx expected=%Lx actual=%Lx\r\n",
                (UINT64)Pass, Address + Offsets[I], Expected, Actual);
          return FALSE;
        }
        Samples++;
      }
    }
    Line ("RAM PATTERN pass=%Lu samples=%Lu verified\r\n", (UINT64)Pass + 1, Samples);
  }
  Line ("RAM PATTERN samples=%Lu; sampled each 4KiB page, not every byte.\r\n", Samples);
  return TRUE;
}
#endif

STATIC VOID HighRamAllocationProbe (VOID)
{
  EFI_PHYSICAL_ADDRESS Payload = TEST_PAYLOAD_BASE, Kernel = TEST_KERNEL_BASE;
  EFI_PHYSICAL_ADDRESS High = ACE6_RAM_PROBE_BASE;
  EFI_STATUS Status, PayloadStatus = EFI_NOT_STARTED, KernelStatus = EFI_NOT_STARTED;
  EFI_STATUS HighStatus = EFI_NOT_STARTED;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR Space;
  BOOLEAN Passed = FALSE, ReleasesOk = TRUE;
  Line ("=== ACE6 HIGH-RAM ALLOCATION PROBE V23 ===\r\n");
  // Prove that SEC did not advertise this candidate to either allocator.
  Status = gDS->GetMemorySpaceDescriptor (High, &Space);
  Line ("HIGH GCD before=%r type=%u\r\n", Status, EFI_ERROR (Status) ? 0xFFFFFFFFU : Space.GcdMemoryType);
  if (EFI_ERROR (Status) || Space.GcdMemoryType != EfiGcdMemoryTypeNonExistent ||
      Space.BaseAddress > High || Space.Length < ACE6_RAM_PROBE_BYTES ||
      High - Space.BaseAddress > Space.Length - ACE6_RAM_PROBE_BYTES) return;
  // Keep the established payload and 192 MiB kernel window owned throughout
  // the high allocation. The diagnostic contains neither loader nor XNU.
  PayloadStatus = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
    EFI_SIZE_TO_PAGES (TEST_PAYLOAD_BYTES), &Payload);
  Line ("LOW payload=%Lx status=%r\r\n", Payload, PayloadStatus);
  if (EFI_ERROR (PayloadStatus)) goto Cleanup;
  KernelStatus = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
    EFI_SIZE_TO_PAGES (0x0C000000ULL), &Kernel);
  Line ("LOW kernel=%Lx bytes=C000000 status=%r\r\n", Kernel, KernelStatus);
  if (EFI_ERROR (KernelStatus)) goto Cleanup;
  // CoreAddMemoryDescriptor/FreePages may clear memory in DEBUG builds.
  // Do not describe allocator qualification as a contents-preserving test.
  Line ("ADD HIGH base=%Lx bytes=%Lx; allocator may initialize pages.\r\n",
        High, (UINT64)ACE6_RAM_PROBE_BYTES);
  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeSystemMemory, High,
    ACE6_RAM_PROBE_BYTES, EFI_MEMORY_UC | EFI_MEMORY_WC | EFI_MEMORY_WT | EFI_MEMORY_WB);
  Line ("ADD HIGH=%r\r\n", Status);
  if (EFI_ERROR (Status)) goto Cleanup;
  HighStatus = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
    EFI_SIZE_TO_PAGES (ACE6_RAM_PROBE_BYTES), &High);
  Line ("CLAIM HIGH base=%Lx bytes=%Lx status=%r\r\n", High,
        (UINT64)ACE6_RAM_PROBE_BYTES, HighStatus);
  if (EFI_ERROR (HighStatus) || High != ACE6_RAM_PROBE_BASE) goto Cleanup;
  UINTN Size = sizeof (MapBuffer), Key = 0, Stride = 0;
  UINT32 Version = 0;
  Status = gBS->GetMemoryMap (&Size, (VOID *)MapBuffer, &Key, &Stride, &Version);
  if (EFI_ERROR (Status) || Size > sizeof (MapBuffer) ||
      Stride < sizeof (EFI_MEMORY_DESCRIPTOR) || Size % Stride != 0) goto Cleanup;
  for (UINTN At = 0; At < Size; At += Stride) {
    EFI_MEMORY_DESCRIPTOR *D = (VOID *)((UINT8 *)MapBuffer + At);
    if (D->Type == EfiLoaderData && D->PhysicalStart == ACE6_RAM_PROBE_BASE &&
        D->NumberOfPages == EFI_SIZE_TO_PAGES (ACE6_RAM_PROBE_BYTES)) Passed = TRUE;
  }
  Line ("OWNERSHIP descriptor=%a\r\n", Passed ? "PASS" : "FAILED");
#if ACE6_RAM_PATTERN_PROBE
  if (Passed) Passed = HighRamPatternProbe ();
#endif
Cleanup:
  if (!EFI_ERROR (HighStatus)) {
    Status = gBS->FreePages (High, EFI_SIZE_TO_PAGES (ACE6_RAM_PROBE_BYTES));
    Line ("RELEASE HIGH=%r\r\n", Status);
    if (EFI_ERROR (Status)) ReleasesOk = FALSE;
  }
  if (!EFI_ERROR (KernelStatus)) {
    Status = gBS->FreePages (Kernel, EFI_SIZE_TO_PAGES (0x0C000000ULL));
    Line ("RELEASE LOW kernel=%r\r\n", Status);
    if (EFI_ERROR (Status)) ReleasesOk = FALSE;
  }
  if (!EFI_ERROR (PayloadStatus)) {
    Status = gBS->FreePages (Payload, EFI_SIZE_TO_PAGES (TEST_PAYLOAD_BYTES));
    Line ("RELEASE LOW payload=%r\r\n", Status);
    if (EFI_ERROR (Status)) ReleasesOk = FALSE;
  }
  if (Passed && ReleasesOk) {
#if ACE6_RAM_PATTERN_PROBE
    Line ("ACE6 HIGH-RAM PATTERN PASS; allocation and page samples verified.\r\n");
    Line ("Full-byte integrity, stress duration and high-window XNU remain UNQUALIFIED.\r\n");
#else
    Line ("ACE6 HIGH-RAM ALLOCATION PASS; low/high coexistence verified.\r\n");
    Line ("RAM pattern integrity and high-window XNU remain UNQUALIFIED.\r\n");
#endif
  } else {
    Line ("HIGH-RAM ALLOCATION NOT CONFIRMED; no XNU executed.\r\n");
  }
}
#endif

#if ACE6_LAUNCH_ENABLED
// Read at runtime so the actual compiled target can be audited in the PE
// image. Comparing a staged header alone cannot detect a stale driver.
STATIC CONST volatile UINT64 LaunchStamp[2] = {0x3154475436454341ULL, ACE6_LAUNCH_CHECKPOINT};
#if ACE6_LAUNCH_HIGH_RAM
STATIC CONST volatile UINT64 WindowStamp[] = {
  0x314E495736454341ULL, ACE6_KERNEL_BASE, ACE6_KERNEL_END, ACE6_LAUNCH_MAGIC, ACE6_LAUNCH_VERSION
};
#if ACE6_LAUNCH_EXPANDED_RAM && !ACE6_LAUNCH_RAM_ROOT
#include "ExpandedRamProbe.inc"
#endif

STATIC BOOLEAN ClaimHighKernelWindow (VOID)
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR Space;
  EFI_PHYSICAL_ADDRESS Address = WindowStamp[1];
  UINT64 Bytes = WindowStamp[2] - WindowStamp[1];
  EFI_STATUS Status = gDS->GetMemorySpaceDescriptor (Address, &Space);
  if (EFI_ERROR (Status) || Space.GcdMemoryType != EfiGcdMemoryTypeNonExistent ||
      Space.BaseAddress > Address || Space.Length < Bytes ||
      Address - Space.BaseAddress > Space.Length - Bytes) {
    Line ("HIGH WINDOW BLOCKED: GCD is not nonexistent.\r\n"); return FALSE;
  }
  Line ("HIGH WINDOW add=%Lx bytes=%Lx ABI=%Lu\r\n", Address, Bytes, WindowStamp[4]);
  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeSystemMemory, Address, Bytes,
    EFI_MEMORY_UC | EFI_MEMORY_WC | EFI_MEMORY_WT | EFI_MEMORY_WB);
  Line ("HIGH WINDOW AddMemorySpace=%r\r\n", Status);
  if (EFI_ERROR (Status)) return FALSE;
  Status = gBS->AllocatePages (AllocateAddress, EfiLoaderData, EFI_SIZE_TO_PAGES (Bytes), &Address);
  Line ("HIGH RESERVE base=%Lx bytes=%Lx status=%r\r\n", Address, Bytes, Status);
  return !EFI_ERROR (Status) && Address == ACE6_KERNEL_BASE;
}
#endif

STATIC VOID EFIAPI LoaderConsole (CHAR8 C)
{
  if (C == '\n') {
    UINT8 Text[] = {'\r', '\n'};
    SerialPortWrite (Text, sizeof (Text));
  } else {
    SerialPortWrite ((UINT8 *)&C, 1);
  }
}

STATIC VOID LaunchEarlyLoader (EFI_HANDLE Parent)
{
  STATIC EFI_GUID LoaderGuid = {0x6761479b,0x9b11,0x4a3c,{0xbc,0x80,0xaf,0xc5,0x5f,0xc2,0xe6,0x32}};
  STATIC EFI_GUID PayloadGuid = {0xd7e389f2,0x245d,0x4e69,{0x99,0x1f,0xc5,0xa1,0xf7,0xc2,0x05,0xd6}};
  STATIC struct ace6_launch_options Options;
  VOID *Loader = NULL, *Payload = NULL;
  UINTN LoaderBytes = 0, PayloadBytes = 0;
  EFI_PHYSICAL_ADDRESS Address = ACE6_PAYLOAD_BASE;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded = NULL;
  EFI_HANDLE Child = NULL;
  EFI_STATUS Status;
  Line ("=== Ace6 DXE launcher checkpoint %Lu ===\r\n", LaunchStamp[1]);
  Status = GetSectionFromAnyFv (&LoaderGuid, EFI_SECTION_RAW, 0, &Loader, &LoaderBytes);
  Line ("FV loader=%r bytes=%Lu\r\n", Status, (UINT64)LoaderBytes);
  if (EFI_ERROR (Status)) return;
  Status = GetSectionFromAnyFv (&PayloadGuid, EFI_SECTION_RAW, 0, &Payload, &PayloadBytes);
  Line ("FV payload=%r bytes=%Lu\r\n", Status, (UINT64)PayloadBytes);
  if (EFI_ERROR (Status)) goto Cleanup;
  if (!ace6_payload_allows_checkpoint (Payload, PayloadBytes, LaunchStamp[1])) {
    Line ("Launcher rejected payload contract.\r\n"); goto Cleanup;
  }
  Status = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
    EFI_SIZE_TO_PAGES (ACE6_PAYLOAD_RESERVATION), &Address);
  Line ("RESERVE payload=%Lx status=%r\r\n", Address, Status);
  if (EFI_ERROR (Status)) goto Cleanup;
  CopyMem ((VOID *)(UINTN)Address, Payload, PayloadBytes);
  gBS->FreePool (Payload); Payload = NULL;
  Status = gBS->LoadImage (FALSE, Parent, NULL, Loader, LoaderBytes, &Child);
  Line ("LoadImage=%r\r\n", Status);
  if (EFI_ERROR (Status)) return;
  Status = gBS->HandleProtocol (Child, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  Line ("LoadedImage protocol=%r\r\n", Status);
  if (EFI_ERROR (Status)) return;
  Options.magic = ACE6_LAUNCH_MAGIC; Options.version = ACE6_LAUNCH_VERSION; Options.bytes = sizeof (Options);
  Options.payload_base = Address; Options.payload_bytes = PayloadBytes;
  Options.reservation_bytes = ACE6_PAYLOAD_RESERVATION;
  Options.checkpoint = LaunchStamp[1];
  Options.console_putc = (UINT64)(UINTN)&LoaderConsole;
  Loaded->LoadOptions = &Options; Loaded->LoadOptionsSize = sizeof (Options);
  gBS->FreePool (Loader); Loader = NULL;
#if ACE6_LAUNCH_HIGH_RAM
  // LoadImage, assets and console are resident in low RAM before exposing
  // high memory. Own it completely before StartImage can allocate anything.
  if (!ClaimHighKernelWindow ()) return;
#if ACE6_LAUNCH_EXPANDED_RAM && !ACE6_LAUNCH_RAM_ROOT
  if (!ExpandedRamPrecheck ()) return;
#endif
#endif
  Status = gBS->StartImage (Child, NULL, NULL);
  Line ("StartImage returned=%r\r\n", Status);
  // All claimed RAM remains owned until physical restart. The returned kernel
  // window and return stub must not be recycled while firmware is resident.
Cleanup:
  if (Payload) gBS->FreePool (Payload);
  if (Loader) gBS->FreePool (Loader);
}
#endif

// Return-path test only: no payload lookup, partition access or XNU entry.
// These gates stop before privileged context changes on an unexpected CPU.
STATIC VOID ReturnPathTest (VOID)
{
  UINT64 El, Mpidr, Mmfr0, Sre, Cpacr, Sctlr;
  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (El));
  __asm__ volatile ("mrs %0, MPIDR_EL1" : "=r" (Mpidr));
  __asm__ volatile ("mrs %0, ID_AA64MMFR0_EL1" : "=r" (Mmfr0));
  __asm__ volatile ("mrs %0, ICC_SRE_EL1" : "=r" (Sre));
  __asm__ volatile ("mrs %0, CPACR_EL1" : "=r" (Cpacr));
  __asm__ volatile ("mrs %0, SCTLR_EL1" : "=r" (Sctlr));
  // The built BCM2837 XNU profile has ARM_PGSHIFT=12, verified with its
  // saved successful compile flags. TGran16 is informational, not required.
  UINT64 Granule4 = (Mmfr0 >> 28) & 15;
  UINT64 Granule16 = (Mmfr0 >> 20) & 15;
  Line ("=== Ace6 return-path probe V6; no XNU ===\r\n");
  Line ("MPIDR=%Lx MMFR0=%Lx TGran16=%Lu\r\n", Mpidr, Mmfr0, Granule16);
  Line ("TGran4=%Lu; XNU requires 4 KiB pages.\r\n", Granule4);
  Line ("SRE=%Lx CPACR=%Lx SCTLR=%Lx\r\n", Sre, Cpacr, Sctlr);
  if ((El >> 2) != 1 || (Mpidr & 0xFF00FFFFFFULL) != 0 ||
      (Granule4 != 0 && Granule4 != 1) || !(Sre & 1) ||
      ((Cpacr >> 20) & 3) != 3 || !(Sctlr & 1)) {
    Line ("Return-path BLOCKED: EL/core/granule/GIC/FP/MMU gate.\r\n");
    return;
  }
  Line ("CPU prerequisites PASS; 4 KiB translation supported.\r\n");
  Line ("Saving context, cleaning UEFI RAM, then MMU-off round trip...\r\n");
  if (loader_save_ctx () == 0) {
    UINTN Size = sizeof (MapBuffer), Key = 0, Stride = 0;
    UINT32 Version = 0;
    EFI_STATUS Status = gBS->GetMemoryMap (&Size, (VOID *)MapBuffer, &Key, &Stride, &Version);
    if (EFI_ERROR (Status) || Size > sizeof (MapBuffer) ||
        Stride < sizeof (EFI_MEMORY_DESCRIPTOR) || Size % Stride != 0) {
      Line ("Return-path BLOCKED: invalid pre-handoff memory map.\r\n");
      return;
    }
    // Clean every allocated firmware RAM range, including page tables,
    // context and stack. Exclude reserved/MMIO and unused conventional RAM.
    for (UINTN At = 0; At < Size; At += Stride) {
      EFI_MEMORY_DESCRIPTOR *D = (VOID *)((UINT8 *)MapBuffer + At);
      if ((D->Type >= EfiLoaderCode && D->Type <= EfiRuntimeServicesData) ||
          D->Type == EfiACPIReclaimMemory || D->Type == EfiACPIMemoryNVS) {
        WriteBackDataCacheRange ((VOID *)(UINTN)D->PhysicalStart,
                                (UINTN)EFI_PAGES_TO_SIZE (D->NumberOfPages));
      }
    }
    MemoryFence ();
    jump_to_kernel ((UINT64)(UINTN)&loader_return_stub, 0);
  }
  // Call boot services after returning, then prove allocation/free still work.
  EFI_PHYSICAL_ADDRESS Page = 0;
  EFI_STATUS Status = gBS->AllocatePages (AllocateAnyPages, EfiLoaderData, 1, &Page);
  Line ("POST-RETURN AllocatePages=%r\r\n", Status);
  if (EFI_ERROR (Status)) return;
  Status = gBS->FreePages (Page, 1);
  Line ("POST-RETURN FreePages=%r\r\n", Status);
  if (!EFI_ERROR (Status)) {
    Line ("RETURN-PATH PASS; UEFI services alive; no XNU executed.\r\n");
  }
}

EFI_STATUS EFIAPI Ace6DiagnosticEntry (EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  UINT64 El, Midr, Frequency;
  (VOID)Image;
  (VOID)SystemTable;
  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (El));
  __asm__ volatile ("mrs %0, MIDR_EL1" : "=r" (Midr));
  __asm__ volatile ("mrs %0, CNTFRQ_EL0" : "=r" (Frequency));
  Line ("\r\n=== HakiOS Ace 6 stage 1: DXE reached ===\r\n");
  Line ("EL=%Lu MIDR=%Lx CNTFRQ=%Lu\r\n", El >> 2, Midr, Frequency);
  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  Line ("GOP status=%r\r\n", Status);
  if (!EFI_ERROR (Status) && Gop && Gop->Mode && Gop->Mode->Info) {
    Line ("FB=%Lx bytes=%Lx %ux%u stride=%u\r\n", Gop->Mode->FrameBufferBase,
      Gop->Mode->FrameBufferSize, Gop->Mode->Info->HorizontalResolution,
      Gop->Mode->Info->VerticalResolution, Gop->Mode->Info->PixelsPerScanLine);
  }
  UINTN Size = sizeof (MapBuffer), Key = 0, Stride = 0;
  UINT32 Version = 0;
  Status = gBS->GetMemoryMap (&Size, (VOID *)MapBuffer, &Key, &Stride, &Version);
  Line ("MemoryMap=%r bytes=%Lu stride=%Lu\r\n", Status, (UINT64)Size, (UINT64)Stride);
  if (!EFI_ERROR (Status) && Size <= sizeof (MapBuffer) &&
      Stride >= sizeof (EFI_MEMORY_DESCRIPTOR) && Size % Stride == 0) {
    UINTN Count = 0;
    for (UINTN At = 0; At < Size; At += Stride) {
      EFI_MEMORY_DESCRIPTOR *D = (VOID *)((UINT8 *)MapBuffer + At);
      if (D->Type == EfiConventionalMemory) {
        Line ("FREE %Lx pages=%Lx\r\n", D->PhysicalStart, D->NumberOfPages);
        Count++;
      }
    }
    Line ("Free region count=%Lu\r\n", (UINT64)Count);
  }
  Line ("No BDS, storage, USB or variable services in this image.\r\n");
#if ACE6_TOUCH_STATE_PROBE
  TouchStateProbe ();
  Line ("Diagnostic halt. Use hardware keys to restart the phone.\r\n");
  for (;;) { __asm__ volatile ("wfi"); }
#endif
#if ACE6_LAUNCH_HIGH_RAM
  ReturnPathTest ();
  LaunchEarlyLoader (Image);
  Line ("Diagnostic halt. Use hardware keys to restart the phone.\r\n");
  for (;;) { __asm__ volatile ("wfi"); }
#endif
#if ACE6_RAM_MAP_PROBE
  if (HighRamMapProbe ()) {
#if ACE6_RAM_ALLOC_PROBE
    HighRamAllocationProbe ();
#endif
  }
  Line ("Diagnostic halt. Use hardware keys to restart the phone.\r\n");
  for (;;) { __asm__ volatile ("wfi"); }
#endif
  // Do not claim the kernel range unless the payload claim succeeded. Both
  // allocations remain owned until the test finishes, proving coexistence.
  EFI_PHYSICAL_ADDRESS Payload = TEST_PAYLOAD_BASE, Kernel = TEST_KERNEL_BASE;
  EFI_STATUS PayloadStatus, KernelStatus = EFI_NOT_STARTED;
  Line ("=== Ace6 allocation test V4 ===\r\n");
  PayloadStatus = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
    EFI_SIZE_TO_PAGES (TEST_PAYLOAD_BYTES), &Payload);
  Line ("CLAIM payload=%Lx bytes=%Lx status=%r\r\n", Payload,
    (UINT64)TEST_PAYLOAD_BYTES, PayloadStatus);
  if (!EFI_ERROR (PayloadStatus)) {
    KernelStatus = gBS->AllocatePages (AllocateAddress, EfiLoaderData,
      EFI_SIZE_TO_PAGES (TEST_KERNEL_BYTES), &Kernel);
    Line ("CLAIM kernel=%Lx bytes=%Lx status=%r\r\n", Kernel,
      (UINT64)TEST_KERNEL_BYTES, KernelStatus);
    if (!EFI_ERROR (KernelStatus)) {
      Status = gBS->FreePages (Kernel, EFI_SIZE_TO_PAGES (TEST_KERNEL_BYTES));
      Line ("RELEASE kernel=%r\r\n", Status);
      if (EFI_ERROR (Status)) {
        Line ("Allocation test stopped: kernel release failed.\r\n");
        goto Halt;
      }
    }
    Status = gBS->FreePages (Payload, EFI_SIZE_TO_PAGES (TEST_PAYLOAD_BYTES));
    Line ("RELEASE payload=%r\r\n", Status);
    if (!EFI_ERROR (KernelStatus) && !EFI_ERROR (Status)) {
      Line ("Allocation coexistence PASS; no XNU executed.\r\n");
    }
  }
Halt:
  ReturnPathTest ();
#if ACE6_LAUNCH_ENABLED
  LaunchEarlyLoader (Image);
#endif
  Line ("Diagnostic halt. Use hardware keys to restart the phone.\r\n");
  for (;;) {
    __asm__ volatile ("wfi");
  }
}
