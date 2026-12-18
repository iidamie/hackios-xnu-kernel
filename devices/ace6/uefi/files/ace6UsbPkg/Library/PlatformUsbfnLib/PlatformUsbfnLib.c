// SPDX-License-Identifier: MIT
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/PlatformUsbfnLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <UsbReport.h>
STATIC ACE6_USB_REPORT Report;
STATIC EFI_HANDLE ReportHandle;
STATIC UINT32 Read32(UINT64 Address) { MemoryFence(); UINT32 Value=MmioRead32((UINTN)Address);MemoryFence();return Value; }
STATIC VOID Write32(UINT64 Address,UINT32 Value) {MmioWrite32((UINTN)Address,Value);MemoryFence();}
STATIC VOID DelayUs(UINT32 Us) {gBS->Stall(Us);}
STATIC EFI_STATUS Check(VOID) {
  ZeroMem(&Report.Gate,sizeof(Report.Gate));
  ZeroMem(&Report.Context,sizeof(Report.Context));
  Report.Magic=ACE6_USB_REPORT_MAGIC;
  UINT32 Gate=ace6_usb_check(Read32,&Report.Gate);
  if(Gate==UsbGateSmmuTranslated&&Report.Gate.matches==1&&((Report.Gate.s2cr>>16)&3)==0) {
    if(ace6_usb_context_check(Read32,&Report.Gate,&Report.Context)==UsbContextIdentity) {
      Gate=Report.Gate.code=UsbGateReady;Report.Gate.phase=7;
    }
  }
  Report.Status=Gate==UsbGateReady?EFI_SUCCESS:EFI_NOT_READY;
  return Report.Status;
}
EFI_STATUS UsbfnPlatformGetData(USBFN_PLATFORM_DATA *Data) {
  if(!Data)return EFI_INVALID_PARAMETER;
  EFI_STATUS Status=Check();
  EFI_STATUS Installed=gBS->InstallMultipleProtocolInterfaces(&ReportHandle,&gAce6UsbReportProtocolGuid,&Report,NULL);
  if(EFI_ERROR(Installed))return Installed;
  if(EFI_ERROR(Status))return Status;
  ZeroMem(Data,sizeof(*Data));Data->ControllerBase=ACE6_USB_CORE;Data->MaximumSpeed=UsbBusSpeedHigh;
  Data->UtmiWidth=(Report.Gate.usb2_cfg&8)?UsbfnUtmiWidth16Bit:UsbfnUtmiWidth8Bit;
  Data->Usb2FreeClockExists=(Report.Gate.usb2_cfg&(1U<<30))!=0;
  Data->SuperSpeedPhyDisabled=TRUE;Data->VendorId=0x2a70;Data->ProductId=0xd00d;
  return EFI_SUCCESS;
}
EFI_STATUS UsbfnPlatformPhyInit(VOID) {
  EFI_STATUS S=Check();if(EFI_ERROR(S))return S;
  Report.Status=ace6_usb_wrapper_prepare(Read32,Write32,DelayUs,&Report.Wrapper)==UsbWrapperReady?EFI_SUCCESS:EFI_DEVICE_ERROR;
  return Report.Status;
}
EFI_STATUS UsbfnPlatformPhyExit(VOID) { return EFI_SUCCESS; }
BOOLEAN UsbfnPlatformIsVbusPresent(VOID) { return TRUE; }
VOID UsbfnPlatformDriverStatus(EFI_STATUS Status) { Report.Status=Status; }
VOID UsbfnPlatformEvent(UINT32 Event) {Report.EventsSeen++;Report.LastEvent=Event;}
