// SPDX-License-Identifier: MIT
#ifndef ACE6_USB_REPORT_H
#define ACE6_USB_REPORT_H
#include "UsbGate.h"
#include "UsbContext.h"
#include "UsbWrapper.h"
extern EFI_GUID gAce6UsbReportProtocolGuid;
typedef struct { UINT64 Magic; EFI_STATUS Status; struct ace6_usb_gate Gate; struct ace6_usb_context Context; struct ace6_usb_wrapper Wrapper; UINT64 EventsSeen; UINT32 LastEvent; } ACE6_USB_REPORT;
#define ACE6_USB_REPORT_MAGIC 0x3154525052365341ULL
#endif
