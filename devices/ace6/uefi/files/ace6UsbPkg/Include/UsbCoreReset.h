// SPDX-License-Identifier: MIT
// DWC3 device soft reset only, after the platform's inherited-state gates.
// CoreExit parks USB2 SUSPHY; restore its clock before halt/reset polling.
// No external PHY reset, USB3 PHY, power, clock-controller or SMMU stores.
#ifndef ACE6_USB_CORE_RESET_H
#define ACE6_USB_CORE_RESET_H
#include "UsbGate.h"
#define ACE6_USB_RESET_CFG (ACE6_USB_CORE+0xc200ULL)
#define ACE6_USB_RESET_DCTL (ACE6_USB_CORE+0xc704ULL)
#define ACE6_USB_RESET_DSTS (ACE6_USB_CORE+0xc70cULL)
#define ACE6_USB_RESET_SLEEP ((1U<<6)|(1U<<8))
#define ACE6_USB_RESET_RUN (1U<<31)
#define ACE6_USB_RESET_SOFT (1U<<30)
#define ACE6_USB_RESET_HALTED (1U<<22)
enum ace6_usb_reset_code {UsbResetReady,UsbResetInvalid,UsbResetUnreadable,
 UsbResetWakeReadback,UsbResetHaltTimeout,UsbResetSoftTimeout};
struct ace6_usb_reset {
 usb_u32 code,phase,before_cfg,after_cfg,dctl,dsts,halt_polls,reset_polls,writes;
};
static inline usb_u32 ace6_usb_core_reset(usb_u32 (*rd)(usb_u64),
 void (*wr)(usb_u64,usb_u32),void (*delay)(usb_u32),usb_u32 halt_budget,
 usb_u32 reset_budget,struct ace6_usb_reset *r) {
 if(!r)return UsbResetInvalid;
 *r=(struct ace6_usb_reset){0};r->code=UsbResetInvalid;
 if(!rd||!wr||!delay||!halt_budget||!reset_budget||halt_budget>500000||reset_budget>500000)return r->code;
#define ACE6_RESET_FAIL(c) do { r->code=(c);return r->code; } while(0)
 r->phase=1;r->before_cfg=rd(ACE6_USB_RESET_CFG);r->dctl=rd(ACE6_USB_RESET_DCTL);r->dsts=rd(ACE6_USB_RESET_DSTS);
 if(r->before_cfg==0xffffffffU||r->dctl==0xffffffffU||r->dsts==0xffffffffU)ACE6_RESET_FAIL(UsbResetUnreadable);
 r->phase=2;
 if(r->before_cfg&ACE6_USB_RESET_SLEEP){wr(ACE6_USB_RESET_CFG,r->before_cfg&~ACE6_USB_RESET_SLEEP);r->writes++;delay(100);}
 r->after_cfg=rd(ACE6_USB_RESET_CFG);
 if(r->after_cfg==0xffffffffU)ACE6_RESET_FAIL(UsbResetUnreadable);
 if(r->after_cfg!=(r->before_cfg&~ACE6_USB_RESET_SLEEP))ACE6_RESET_FAIL(UsbResetWakeReadback);
 r->phase=3;wr(ACE6_USB_RESET_DCTL,r->dctl&~ACE6_USB_RESET_RUN);r->writes++;
 for(;r->halt_polls<halt_budget;r->halt_polls++){
  r->dsts=rd(ACE6_USB_RESET_DSTS);
  if(r->dsts==0xffffffffU)ACE6_RESET_FAIL(UsbResetUnreadable);
  if(r->dsts&ACE6_USB_RESET_HALTED)break;
  delay(1);
 }
 if(r->halt_polls==halt_budget)ACE6_RESET_FAIL(UsbResetHaltTimeout);
 r->phase=4;r->dctl=rd(ACE6_USB_RESET_DCTL);
 if(r->dctl==0xffffffffU)ACE6_RESET_FAIL(UsbResetUnreadable);
 wr(ACE6_USB_RESET_DCTL,r->dctl|ACE6_USB_RESET_SOFT);r->writes++;
 for(;r->reset_polls<reset_budget;r->reset_polls++){
  r->dctl=rd(ACE6_USB_RESET_DCTL);
  if(r->dctl==0xffffffffU)ACE6_RESET_FAIL(UsbResetUnreadable);
  if(!(r->dctl&ACE6_USB_RESET_SOFT)){r->phase=5;r->code=UsbResetReady;return r->code;}
  delay(1);
 }
 ACE6_RESET_FAIL(UsbResetSoftTimeout);
#undef ACE6_RESET_FAIL
}
#endif
