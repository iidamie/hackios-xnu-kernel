// SPDX-License-Identifier: MIT
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbCoreReset.h"
#include <assert.h>
#include <stdio.h>
static usb_u32 cfg,dctl,dsts,ignore_wake,stuck_reset,halt_after,reads,delays,nwrites;
static usb_u64 addresses[8];static usb_u32 values[8];
static usb_u32 rd(usb_u64 a){
 reads++;
 if(a==ACE6_USB_RESET_CFG)return cfg;
 if(a==ACE6_USB_RESET_DCTL)return dctl;
 assert(a==ACE6_USB_RESET_DSTS);
 if(halt_after&&! (cfg&ACE6_USB_RESET_SLEEP)&&--halt_after==0)dsts|=ACE6_USB_RESET_HALTED;
 return dsts;
}
static void wr(usb_u64 a,usb_u32 v){
 assert(nwrites<8);addresses[nwrites]=a;values[nwrites++]=v;
 if(a==ACE6_USB_RESET_CFG){if(!ignore_wake)cfg=v;return;}
 assert(a==ACE6_USB_RESET_DCTL);assert(!(cfg&ACE6_USB_RESET_SLEEP));
 dctl=v;if(!stuck_reset)dctl&=~ACE6_USB_RESET_SOFT;
}
static void delay(usb_u32 n){assert(n==1||n==100);delays+=n;}
static void setup(void){cfg=0x00102540;dctl=0;dsts=ACE6_USB_RESET_HALTED;
 ignore_wake=stuck_reset=halt_after=reads=delays=nwrites=0;}
int main(void){
 struct ace6_usb_reset r;unsigned cases=0;
#define RUN(c) do { assert(ace6_usb_core_reset(rd,wr,delay,4,4,&r)==(c));cases++; } while(0)
 setup();RUN(UsbResetReady);assert(r.phase==5&&nwrites==3&&delays==100);
 assert(addresses[0]==ACE6_USB_RESET_CFG&&values[0]==0x00102400);
 assert(addresses[1]==ACE6_USB_RESET_DCTL&&addresses[2]==ACE6_USB_RESET_DCTL);
 setup();cfg&=~ACE6_USB_RESET_SLEEP;RUN(UsbResetReady);assert(nwrites==2&&delays==0);
 setup();dctl=ACE6_USB_RESET_RUN|0x42;dsts=0;halt_after=3;RUN(UsbResetReady);assert(!(values[1]&ACE6_USB_RESET_RUN));
 setup();ignore_wake=1;RUN(UsbResetWakeReadback);assert(nwrites==1);
 setup();dsts=0;RUN(UsbResetHaltTimeout);assert(r.halt_polls==4&&r.phase==3&&nwrites==2&&delays==104);
 setup();stuck_reset=1;RUN(UsbResetSoftTimeout);assert(r.reset_polls==4&&r.phase==4&&delays==104);
 setup();cfg=0xffffffffU;RUN(UsbResetUnreadable);assert(!nwrites);
 setup();dctl=0xffffffffU;RUN(UsbResetUnreadable);assert(!nwrites);
 setup();dsts=0xffffffffU;RUN(UsbResetUnreadable);assert(!nwrites);
 setup();assert(ace6_usb_core_reset(rd,wr,delay,0,4,&r)==UsbResetInvalid);assert(!reads);cases++;
 setup();assert(ace6_usb_core_reset(rd,wr,delay,4,500001,&r)==UsbResetInvalid);assert(!reads);cases++;
 setup();assert(ace6_usb_core_reset(NULL,wr,delay,4,4,&r)==UsbResetInvalid);assert(!reads);cases++;
 setup();assert(ace6_usb_core_reset(rd,wr,delay,4,4,NULL)==UsbResetInvalid);assert(!reads);cases++;
 printf("USB core reset: %u cases PASS; wake before reset, masked stores, halt/reset bounds, unreadable and invalid gates\n",cases);
 return 0;
}
