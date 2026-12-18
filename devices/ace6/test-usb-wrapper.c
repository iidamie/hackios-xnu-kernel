// SPDX-License-Identifier: MIT
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbWrapper.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned Mode,Writes,Delays;static usb_u32 General,Hs,InitialGeneral,InitialHs;
static usb_u32 Read(usb_u64 a) {assert(a==ACE6_USB_QSCRATCH+8||a==ACE6_USB_QSCRATCH+0x10);return a==ACE6_USB_QSCRATCH+8?General:Hs;}
static void Write(usb_u64 a,usb_u32 v) {
  assert(a==ACE6_USB_QSCRATCH+8||a==ACE6_USB_QSCRATCH+0x10);
  if(a==ACE6_USB_QSCRATCH+8){
    assert((v&~ACE6_USB_QSCRATCH_CLK)==(InitialGeneral&~ACE6_USB_QSCRATCH_CLK));
    assert((Writes==0&&(v&0x100))||(Writes==1&&(v&0x109)==0x109)||(Writes==2&&(v&0x109)==9));
    if(Mode!=6)General=v;
  }else{assert(v==(InitialHs|ACE6_USB_QSCRATCH_VBUS));Hs=Mode==7?0xffffffffU:v;}
  Writes++;
}
static void Delay(usb_u32 us){assert(us==5);Delays++;}
int main(void) {
  const usb_u32 Inputs[][2]={{0,0},{9,0x10100000},{0x22220002,0x82000008},{0x100,0},{0xffffffffU,0},{0,0xffffffffU},{0,0},{9,0},{0x109,0x10100000},{0x55aa0009,0x10100000},{9,0},{0,0x10100000}};
  for(Mode=0;Mode<sizeof(Inputs)/sizeof(Inputs[0]);Mode++){
    struct ace6_usb_wrapper w;memset(&w,0,sizeof(w));Writes=Delays=0;General=InitialGeneral=Inputs[Mode][0];Hs=InitialHs=Inputs[Mode][1];
    unsigned Expected=Mode==4||Mode==5?UsbWrapperUnreadable:Mode==6||Mode==7?UsbWrapperReadback:UsbWrapperReady;
    assert(ace6_usb_wrapper_prepare(Read,Write,Delay,&w)==Expected);assert(w.writes==Writes);
    if(Expected==UsbWrapperUnreadable)assert(!Writes&&!Delays);
    else assert(Delays==((InitialGeneral&0x109)==9?0:2));
    if(Expected==UsbWrapperReady)assert((General&0x109)==9&&(Hs&0x10100000)==0x10100000);
  }
  puts("USB wrapper: 12 bounded USB2 clock/session sequence cases passed");return 0;
}
