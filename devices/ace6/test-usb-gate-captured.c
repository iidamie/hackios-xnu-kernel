// SPDX-License-Identifier: MIT
// Captured V35 prerequisites; synthetic streams are not hardware DMA proof.
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbGate.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct scenario { unsigned groups,index,kind,extended,expected; };
static const struct scenario Cases[]={
  {132,0,0,0,UsbGateReady}, {132,131,0,0,UsbGateReady},
  {132,0,1,0,UsbGateSmmuNoBypass}, {132,131,2,0,UsbGateSmmuTranslated},
  {132,131,3,0,UsbGateSmmuAmbiguous}, {255,254,0,0,UsbGateReady},
  {255,0,1,0,UsbGateSmmuNoBypass}, {129,128,0,0,UsbGateReady},
  {0,0,0,0,UsbGateSmmuUnreadable}, {255,254,2,0,UsbGateSmmuTranslated},
  {255,254,0,1,UsbGateReady}, {132,131,2,1,UsbGateSmmuTranslated}
};
static const struct scenario *C;
static unsigned SmrReads,S2crReads;
static usb_u32 Read(usb_u64 a) {
  switch(a) {
    case 0x139018: case 0x13902c: case 0x139028: case 0x13908c: case 0x139090: return 0x08000001;
    case 0x139004: return 0xfa22f800;
    case 0x139000: case 0x150000: return 0;
    case ACE6_USB_PHY+0x54: return 0x6b6b6b6b;
    case ACE6_USB_PHY+0x3c: return 0x01010101;
    case ACE6_USB_PHY+0x64: return 0x07070707;
    case ACE6_USB_CORE+0xc120: return 0x33313130;
    case ACE6_USB_CORE+0xc200: return 0x00102400;
    case ACE6_USB_SMMU+0x20: return (0x4c017e84U&~255U)|C->groups|(C->extended?256:0);
    case ACE6_USB_SMMU: return 0x002e0406U|(C->extended?8:0);
  }
  assert(a>=ACE6_USB_SMMU&&a<ACE6_USB_SMMU+0x1000);
  if(a>=ACE6_USB_SMMU+0x800&&a<ACE6_USB_SMMU+0xc00) {
    unsigned i=(unsigned)(a-ACE6_USB_SMMU-0x800)/4;
    assert(i<C->groups);SmrReads++;
    unsigned hit=C->kind!=1&&(i==C->index||(C->kind==3&&i==0));
    return hit?(C->extended?0x40U:0x80000040U):0;
  }
  if(a>=ACE6_USB_SMMU+0xc00&&a<ACE6_USB_SMMU+0x1000) {
    unsigned i=(unsigned)(a-ACE6_USB_SMMU-0xc00)/4;
    assert(i<C->groups);S2crReads++;
    unsigned hit=C->kind!=1&&(i==C->index||(C->kind==3&&i==0));
    return (C->kind==2?0:0x10000U)|(C->extended&&hit?0x400U:0);
  }
  assert(!"Unexpected captured-gate MMIO address");return 0;
}
int main(void) {
  for(unsigned n=0;n<sizeof(Cases)/sizeof(Cases[0]);n++) {
    C=&Cases[n];struct ace6_usb_gate g;memset(&g,0,sizeof(g));SmrReads=S2crReads=0;
    assert(ace6_usb_check(Read,&g)==C->expected);assert(g.groups==C->groups);
    assert(g.scanned==C->groups&&SmrReads==C->groups);
    assert(S2crReads==(C->extended?C->groups:C->kind==1||!C->groups?0:C->kind==3?2:1));
    assert(g.matches==(C->kind==1||!C->groups?0:C->kind==3?2:1));
    if(g.matches)assert(g.index==C->index);
  }
  puts("USB gate: 12 captured-register and boundary regression cases passed");return 0;
}
