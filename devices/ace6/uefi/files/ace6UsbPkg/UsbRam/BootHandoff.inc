// SPDX-License-Identifier: MIT
// Only compiled in the explicit USB/full-userland profile.
#include <Library/DxeServicesLib.h>
#include <Protocol/LoadedImage.h>
#define ACE6_UEFI_TYPES 1
#define HAKIOS_ACE6_HIGH_RAM 1
#define HAKIOS_ACE6_EXPANDED_RAM 1
#include <full-boot-contract.h>
STATIC EFI_HANDLE BootChild;
STATIC struct ace6_full_options BootOptions;
STATIC BOOLEAN BootRequested,BootAttempted,BootBlocked,NextPayload,ActivePayload,PayloadValid,UploadPayload,LogSelected;
STATIC UINT64 PayloadBytes;STATIC UINT32 PayloadCrc;
STATIC CHAR8 BootLog[8*1024*1024];STATIC UINTN BootLogBytes;STATIC BOOLEAN BootLogTruncated;
STATIC UINTN BootConsoleBytes;
STATIC VOID EFIAPI FullConsole(CHAR8 C){
 if(BootLogBytes<sizeof(BootLog))BootLog[BootLogBytes++]=C;else BootLogTruncated=TRUE;
 // Full kernel logs stay available over USB. Repeated framebuffer scrolling
 // must not delay restarting the USB service after a graphical session.
 if(BootConsoleBytes>=4096)return;
 BootConsoleBytes++;
 if(C==10){UINT8 R=13;SerialPortWrite(&R,1);}SerialPortWrite((UINT8 *)&C,1);
}
STATIC BOOLEAN PrepareBoot(EFI_HANDLE Parent){
 EFI_GUID Guid={0x6761479b,0x9b11,0x4a3c,{0xbc,0x80,0xaf,0xc5,0x5f,0xc2,0xe6,0x32}};
 VOID *Loader=NULL;UINTN Bytes=0;EFI_LOADED_IMAGE_PROTOCOL *Loaded=NULL;EFI_PHYSICAL_ADDRESS Address=ACE6_PAYLOAD_BASE;
 EFI_STATUS S=GetSectionFromAnyFv(&Guid,EFI_SECTION_RAW,0,&Loader,&Bytes);if(EFI_ERROR(S))return FALSE;
 S=gBS->AllocatePages(AllocateAddress,EfiLoaderData,EFI_SIZE_TO_PAGES(ACE6_PAYLOAD_RESERVATION),&Address);
 if(EFI_ERROR(S)||Address!=ACE6_PAYLOAD_BASE){gBS->FreePool(Loader);return FALSE;}
 S=gBS->LoadImage(FALSE,Parent,NULL,Loader,Bytes,&BootChild);gBS->FreePool(Loader);if(EFI_ERROR(S))return FALSE;
 S=gBS->HandleProtocol(BootChild,&gEfiLoadedImageProtocolGuid,(VOID **)&Loaded);if(EFI_ERROR(S))return FALSE;
 ZeroMem(&BootOptions,sizeof(BootOptions));BootOptions.magic=ACE6_FULL_MAGIC;BootOptions.version=5;BootOptions.bytes=sizeof(BootOptions);
 BootOptions.payload_base=Address;BootOptions.reservation_bytes=ACE6_PAYLOAD_RESERVATION;BootOptions.console_putc=(UINT64)(UINTN)FullConsole;
 BootOptions.system_base=ACE6_FULL_SYSTEM_BASE;BootOptions.system_bytes=ACE6_FULL_SYSTEM_BYTES;BootOptions.system_crc32=ACE6_FULL_SYSTEM_CRC32;
 Loaded->LoadOptions=&BootOptions;Loaded->LoadOptionsSize=sizeof(BootOptions);
 Log("ACE6 FULL ASSETS READY; ABI=5 payload=%Lx max=3f00000\r\n",Address);return TRUE;
}
STATIC VOID HandoffBoot(VOID){
 BootAttempted=TRUE;BootBlocked=TRUE;BootLogBytes=0;BootLogTruncated=FALSE;BootConsoleBytes=0;
 EFI_STATUS S=Usb->StopController(Usb);UINTN B=(UINTN)ACE6_USB_CORE;
 if(EFI_ERROR(S)||!ace6_full_quiet(MmioRead32(B+0xc704),MmioRead32(B+0xc70c),MmioRead32(B+0xc708),MmioRead32(B+0xc720),MmioRead32(B+0xc400),MmioRead32(B+0xc404))){Log("ACE6 FULL BOOT BLOCKED: controller did not quiesce.\r\n");return;}
 BootOptions.payload_bytes=PayloadBytes;BootOptions.flags=3;
 if(!ace6_full_options_valid(&BootOptions)||!PayloadValid||!BlobValid||!ace6_full_transfer_valid(BlobBytes,FinalCrc)||!ace6_full_payload_valid((VOID *)(UINTN)ACE6_PAYLOAD_BASE,PayloadBytes)){Log("ACE6 FULL BOOT BLOCKED: sealed input mismatch.\r\n");return;}
 BootBlocked=FALSE;Log("ACE6 USB QUIESCENT; starting full-userland loader.\r\n");
 S=gBS->StartImage(BootChild,NULL,NULL);
 Log("ACE6 FULL BOOT RETURNED status=%r log_bytes=%Lu truncated=%u\r\n",S,(UINT64)BootLogBytes,BootLogTruncated);
}
