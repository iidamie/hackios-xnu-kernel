// SPDX-License-Identifier: MIT
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbContext.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned Mode,Reads;
static usb_u32 Read(usb_u64 a) {
  Reads++;
  if(a==ACE6_USB_SMMU+0x24)return Mode==3?0xffffffffU:Mode==5?0xa0000008U:Mode==6?0xf0000010U:Mode==7?0x60000001U:Mode==14?0x60030010U:Mode==18?0x60000000U:0x60000010U;
  if(a==ACE6_USB_SMMU+0x28)return Mode==16?0xffffffffU:0x1235;
  if(a==ACE6_USB_SMMU+0x48)return 0;
  usb_u64 gr1=ACE6_USB_SMMU+(Mode==5?0x10000:0x1000),cb=ACE6_USB_SMMU+(Mode==5?0xa0000:0x82000);
  if(a==gr1+8)return Mode==9?0xffffffffU:Mode==2?0:Mode==17?0x20000:Mode==19?0x30000:0x10000;
  if(a==gr1+0x808)return 1;
  assert(a>=cb&&a<cb+0x1000);
  switch(a-cb) {
    case 0:return Mode==8?0xffffffffU:Mode==1?0x1007:0x1006;
    case 0x10:return 0x38005;
    case 0x20:return 0x9f000000;case 0x24:return 0x1234;
    case 0x28:return 0x56789000;case 0x2c:return 0xabcd1234;
    case 0x30:return 0x80003520;case 0x38:return 0xff44;case 0x3c:case 0x58:return 0;
  }
  assert(!"Unexpected context register address");return 0;
}
int main(void) {
  static const unsigned Expected[]={UsbContextIdentity,UsbContextActive,UsbContextStage,UsbContextUnreadable,UsbContextLayout,UsbContextIdentity,UsbContextLayout,UsbContextLayout,UsbContextUnreadable,UsbContextUnreadable,UsbContextIdentity,UsbContextStream,UsbContextStream,UsbContextStream,UsbContextLayout,UsbContextUnreadable,UsbContextUnreadable,UsbContextStage,UsbContextLayout,UsbContextStage};
  for(Mode=0;Mode<sizeof(Expected)/sizeof(Expected[0]);Mode++) {
    struct ace6_usb_gate g;struct ace6_usb_context c;memset(&g,0,sizeof(g));memset(&c,0,sizeof(c));Reads=0;
    g.code=UsbGateSmmuTranslated;g.matches=1;g.groups=g.scanned=132;g.s2cr=2;g.smmu_id0=0x4c017e84;
    if(Mode==4){g.s2cr=16;}
    if(Mode==11){g.s2cr=0x20002;}
    if(Mode==12){g.matches=2;}
    if(Mode==13){g.scanned=3;}
    if(Mode==15){g.smmu_id0&=~(1U<<30);}
    assert(ace6_usb_context_check(Read,&g,&c)==Expected[Mode]);assert(c.code==Expected[Mode]);
    if(Expected[Mode]==UsbContextStream)assert(Reads==0);
    if(c.captured==3){assert(c.ttbr0==0x000012349f000000ULL);assert(c.ttbr1==0xabcd123456789000ULL);}
    if(Expected[Mode]==UsbContextIdentity)assert(!(c.sctlr&1)&&c.cbar==0x10000&&c.captured==3);
    assert(ace6_usb_context_name(c.code)[0]);
  }
  puts("USB context: 20 read-only layout, active translation and disabled-stage cases passed");return 0;
}
