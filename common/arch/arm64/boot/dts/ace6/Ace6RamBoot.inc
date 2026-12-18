/* SPDX-License-Identifier: MIT */
#include <Library/DxeServicesLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <ace6-ram-handoff.h>

STATIC EFI_HANDLE BootChild;
STATIC struct ace6_ram_handoff BootOptions;
STATIC BOOLEAN BootRequested, BootAttempted, LogSelected, RestartRequested;
STATIC EFI_STATUS BootStatus = EFI_NOT_READY;
STATIC UINT8 BootLog[2 * 1024 * 1024];
STATIC UINTN BootLogBytes;
STATIC UINT64 BlobAddress, RootBytes;
STATIC BOOLEAN RootNext, RootTransfer, AppendRoot;
STATIC UINT32 ShotWidth, ShotHeight, ShotStride;
STATIC CONST CHAR8 *ShotFormat;
STATIC_ASSERT(ACE6_USB_DATA_BASE == ACE6_RAM_WINDOW_BASE + ACE6_RAM_ROOT_OFFSET, "RAM root address");
STATIC_ASSERT(ACE6_RAM_PAYLOAD_SIZE <= ACE6_RAM_ROOT_OFFSET, "RAM staging overlap");

STATIC BOOLEAN
PrepareDownload(UINT64 Bytes)
{
  BOOLEAN ToRoot = RootNext;
  RootNext = FALSE;
  if (BootAttempted || (ToRoot && (Bytes & 0x3fff)))
    return FALSE;
  if (ToRoot) {
    UINT64 Offset = AppendRoot ? RootBytes : 0;
    if (Bytes > ACE6_RAM_ROOT_LIMIT - Offset)
      return FALSE;
    RootBytes = Offset;
    BlobAddress = ACE6_USB_DATA_BASE + Offset;
  } else {
    if (Bytes > ACE6_RAM_PAYLOAD_SIZE)
      return FALSE;
    BlobAddress = ACE6_RAM_WINDOW_BASE;
  }
  RootTransfer = ToRoot;
  return TRUE;
}

STATIC VOID
ReportBootLog(CONST VOID *Data, unsigned long long Bytes)
{
  BootLogBytes = (UINTN)MIN(Bytes, sizeof(BootLog));
  CopyMem(BootLog, Data, BootLogBytes);
}

STATIC BOOLEAN
SelectScreenshot(VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Graphics;
  if (!BootAttempted || EFI_ERROR(gBS->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Graphics)) ||
      Graphics->Mode == NULL || Graphics->Mode->Info == NULL)
    return FALSE;

  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode = Graphics->Mode;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info = Mode->Info;
  UINT64 Stride = (UINT64)Info->PixelsPerScanLine * 4;
  if (Mode->FrameBufferBase == 0 || Info->HorizontalResolution == 0 || Info->VerticalResolution == 0 ||
      Info->PixelsPerScanLine < Info->HorizontalResolution || Stride > 65536 ||
      Info->VerticalResolution > 8192)
    return FALSE;
  UINT64 Bytes = Stride * Info->VerticalResolution;
  if (Bytes > Mode->FrameBufferSize || Bytes > ACE6_RAM_PAYLOAD_SIZE)
    return FALSE;
  if (Info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor)
    ShotFormat = "bgrx";
  else if (Info->PixelFormat == PixelRedGreenBlueReserved8BitPerColor)
    ShotFormat = "rgbx";
  else
    return FALSE;

  ShotWidth = Info->HorizontalResolution;
  ShotHeight = Info->VerticalResolution;
  ShotStride = (UINT32)Stride;
  BlobAddress = Mode->FrameBufferBase;
  BlobBytes = Bytes;
  WriteBackInvalidateDataCacheRange((VOID *)(UINTN)BlobAddress, (UINTN)BlobBytes);
  BlobValid = TRUE;
  LogSelected = FALSE;
  return TRUE;
}

STATIC VOID
RestartPhone(VOID)
{
  // The Ace 6 RAM firmware has no ResetSystem runtime driver. Use the board's PSCI SMC conduit.
  register UINT64 Function __asm__("x0") = 0x84000009u; // PSCI_SYSTEM_RESET
  register UINT64 Arg1 __asm__("x1") = 0;
  register UINT64 Arg2 __asm__("x2") = 0;
  register UINT64 Arg3 __asm__("x3") = 0;
  __asm__ volatile("smc #0" : "+r"(Function), "+r"(Arg1), "+r"(Arg2), "+r"(Arg3) : : "memory");
}

STATIC EFI_STATUS
PrepareBoot(EFI_HANDLE Parent)
{
  EFI_GUID Guid = {0x5bf53e9e, 0xecd1, 0x4f1c, {0xae, 0xf5, 0x53, 0x12, 0x80, 0x26, 0x90, 0x04}};
  EFI_PHYSICAL_ADDRESS Address = ACE6_RAM_PAYLOAD_BASE;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  VOID *Loader;
  UINTN Bytes;

  EFI_STATUS Status = gBS->AllocatePages(AllocateAddress, EfiLoaderData,
                                         EFI_SIZE_TO_PAGES(ACE6_RAM_PAYLOAD_SIZE), &Address);
  if (EFI_ERROR(Status))
    return Status;
  Status = GetSectionFromAnyFv(&Guid, EFI_SECTION_RAW, 0, &Loader, &Bytes);
  if (EFI_ERROR(Status))
    return Status;
  Status = gBS->LoadImage(FALSE, Parent, NULL, Loader, Bytes, &BootChild);
  gBS->FreePool(Loader);
  if (EFI_ERROR(Status))
    return Status;
  Status = gBS->HandleProtocol(BootChild, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR(Status))
    return Status;
  BootOptions.magic = ACE6_RAM_HANDOFF_MAGIC;
  BootOptions.size = sizeof(BootOptions);
  BootOptions.report_log = ReportBootLog;
  Loaded->LoadOptions = &BootOptions;
  Loaded->LoadOptionsSize = sizeof(BootOptions);
  return EFI_SUCCESS;
}

STATIC BOOLEAN
PayloadReady(VOID)
{
  CONST VOID *Data = (CONST VOID *)(UINTN)ACE6_RAM_WINDOW_BASE;

  return !RootNext && !RootTransfer && BlobValid && BlobBytes >= 8 && BlobBytes <= ACE6_RAM_PAYLOAD_SIZE &&
         ReadUnaligned32((CONST UINT32 *)Data) == 0x50554e58u &&
         ReadUnaligned32((CONST UINT32 *)Data + 1) == BlobBytes - 8;
}

STATIC EFI_STATUS
HandoffBoot(VOID)
{
  UINTN Core = (UINTN)ACE6_USB_CORE;
  CONST VOID *Data = (CONST VOID *)(UINTN)ACE6_RAM_WINDOW_BASE;
  VOID *Payload = (VOID *)(UINTN)ACE6_RAM_PAYLOAD_BASE;

  BootAttempted = TRUE;
  EFI_STATUS Status = Usb->StopController(Usb);
  if (EFI_ERROR(Status))
    return Status;
  /* Same device-mode halt and event-DMA checks as the Ace 6 V66 firmware. */
  if ((MmioRead32(Core + 0xc704) & 0x80000000u) || !(MmioRead32(Core + 0xc70c) & 0x400000u) ||
      MmioRead32(Core + 0xc708) || MmioRead32(Core + 0xc720) ||
      MmioRead32(Core + 0xc400) || MmioRead32(Core + 0xc404))
    return EFI_DEVICE_ERROR;
  if (!PayloadReady() || ~ace6_usb_crc(0xffffffffu, Data, BlobBytes, CrcTable) != FinalCrc)
    return EFI_COMPROMISED_DATA;
  CopyMem(Payload, Data, BlobBytes);
  WriteBackInvalidateDataCacheRange(Payload, BlobBytes);
  BootOptions.payload_bytes = BlobBytes;
  BootOptions.root_bytes = RootBytes;
  Log("ACE6 USB QUIESCENT; starting the arm64e RAM loader.\r\n");
  return gBS->StartImage(BootChild, NULL, NULL);
}
