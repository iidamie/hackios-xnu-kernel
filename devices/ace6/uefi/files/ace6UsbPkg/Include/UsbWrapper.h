// SPDX-License-Identifier: MIT
// Sun MSM/QSCRATCH offsets and HS-only clock sequence from the pinned OnePlus driver.
// Only device-session indication and USB2 PIPE clock selection; no PMIC/SMMU writes.
#ifndef ACE6_USB_WRAPPER_H
#define ACE6_USB_WRAPPER_H
#include "UsbGate.h"
#define ACE6_USB_QSCRATCH (ACE6_USB_CORE+0xf8800ULL)
#define ACE6_USB_QSCRATCH_CLK 0x109U
#define ACE6_USB_QSCRATCH_VBUS 0x10100000U
#define ACE6_USB_QSCRATCH_VBUS_VALID 0x00100000U
#define ACE6_USB_QSCRATCH_SESSION_SELECT 0x10000000U
/* Keep software session selection asserted while withdrawing device VBUS,
 * as in the OnePlus MSM peripheral stop path. Preserve unrelated bits. */
static inline int ace6_usb_wrapper_session(usb_u32 (*rd)(usb_u64),
    void (*wr)(usb_u64, usb_u32), int present)
{
    const usb_u64 address = ACE6_USB_QSCRATCH + 0x10;
    const usb_u32 old = rd(address);
    if (old == 0xffffffffU) return 0;
    const usb_u32 next = (old & ~ACE6_USB_QSCRATCH_VBUS) |
        ACE6_USB_QSCRATCH_SESSION_SELECT |
        (present ? ACE6_USB_QSCRATCH_VBUS_VALID : 0);
    if (next != old) wr(address, next);
    const usb_u32 actual = rd(address);
    return actual != 0xffffffffU && actual == next;
}
enum ace6_usb_wrapper_code {UsbWrapperReady,UsbWrapperUnreadable,UsbWrapperReadback};
struct ace6_usb_wrapper {usb_u32 code,writes,before_general,before_hs,after_general,after_hs;};
static inline usb_u32 ace6_usb_wrapper_prepare(usb_u32 (*read32)(usb_u64),void (*write32)(usb_u64,usb_u32),void (*delay_us)(usb_u32),struct ace6_usb_wrapper *w) {
  w->writes=0;w->before_general=read32(ACE6_USB_QSCRATCH+8);w->before_hs=read32(ACE6_USB_QSCRATCH+0x10);
  if(w->before_general==0xffffffffU||w->before_hs==0xffffffffU){w->code=UsbWrapperUnreadable;return w->code;}
  usb_u32 cfg=w->before_general;
  if((cfg&ACE6_USB_QSCRATCH_CLK)!=9) {
    write32(ACE6_USB_QSCRATCH+8,cfg|0x100U);w->writes++;delay_us(5);
    write32(ACE6_USB_QSCRATCH+8,cfg|0x109U);w->writes++;delay_us(5);
    write32(ACE6_USB_QSCRATCH+8,(cfg|9U)&~0x100U);w->writes++;
  }
  if((w->before_hs&ACE6_USB_QSCRATCH_VBUS)!=ACE6_USB_QSCRATCH_VBUS){
    write32(ACE6_USB_QSCRATCH+0x10,w->before_hs|ACE6_USB_QSCRATCH_VBUS);w->writes++;
  }
  w->after_general=read32(ACE6_USB_QSCRATCH+8);w->after_hs=read32(ACE6_USB_QSCRATCH+0x10);
  w->code=(w->after_general!=0xffffffffU&&w->after_hs!=0xffffffffU&&(w->after_general&ACE6_USB_QSCRATCH_CLK)==9&&(w->after_hs&ACE6_USB_QSCRATCH_VBUS)==ACE6_USB_QSCRATCH_VBUS)?UsbWrapperReady:UsbWrapperReadback;
  return w->code;
}
#endif
