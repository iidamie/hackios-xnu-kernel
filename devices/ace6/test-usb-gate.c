// SPDX-License-Identifier: MIT
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbGate.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned Mode,Reads;
static usb_u32 Read(usb_u64 a) {
  Reads++;
  if(a>=0x139000&&a<=0x139090) {
    if(a==0x139004)return Mode==2?0:0x80000000U;
    if(a==0x139000)return 0;
    return Mode==1?0x80000000U:1;
  }
  if(a==0x150000)return Mode==14?1:0;
  assert(Mode!=1&&Mode!=2&&Mode!=14);
  if(a==ACE6_USB_PHY+0x54)return Mode==3?4:8;
  if(a==ACE6_USB_PHY+0x3c)return 1;
  if(a==ACE6_USB_PHY+0x64)return 4;
  assert(Mode!=3);
  if(a==ACE6_USB_CORE+0xc120)return Mode==4?0:0x33313190;
  if(a==ACE6_USB_CORE+0xc200)return Mode==15?0xffffffffU:0;
  assert(Mode!=4&&Mode!=15);
  if(a==ACE6_USB_SMMU+0x20)return Mode==5?0:Mode==12?0x60000004U:Mode==13?0x68000081U:0x68000004U|(Mode==9?256:0);
  if(a==ACE6_USB_SMMU)return Mode==10?1:Mode==9?8:0;
  if(a>=ACE6_USB_SMMU+0x800&&a<ACE6_USB_SMMU+0xc00) {
    unsigned i=(unsigned)(a-ACE6_USB_SMMU-0x800)/4;
    return Mode==6?0:(i==0||(Mode==8&&i==1)?(Mode==9?0x40U:Mode==11?0x80010041U:0x80000040U):0);
  }
  if(a>=ACE6_USB_SMMU+0xc00&&a<ACE6_USB_SMMU+0xc10)return Mode==7?0:Mode==9?(a==ACE6_USB_SMMU+0xc00?0x10400:0):0x10000;
  assert(!"Unexpected gate MMIO address");return 0;
}
int main(void) {
  static const unsigned Expected[]={UsbGateReady,UsbGateClock,UsbGatePowerReset,UsbGatePhyConfig,UsbGateCoreId,UsbGateSmmuUnreadable,UsbGateSmmuNoBypass,UsbGateSmmuTranslated,UsbGateSmmuAmbiguous,UsbGateReady,UsbGateSmmuUnreadable,UsbGateReady,UsbGateSmmuUnreadable,UsbGateReady,UsbGatePowerReset,UsbGatePhyConfig};
  for(Mode=0;Mode<sizeof(Expected)/sizeof(Expected[0]);Mode++){
    struct ace6_usb_gate g;memset(&g,0,sizeof(g));Reads=0;
    assert(ace6_usb_check(Read,&g)==Expected[Mode]);assert(g.code==Expected[Mode]);
    assert(ace6_usb_gate_name(g.code)[0]);if(Mode==1)assert(Reads==5);
  }
  puts("USB gate: 16 host cases passed; closed gates, extended IDs, masks, translation and ambiguity checked");return 0;
}
