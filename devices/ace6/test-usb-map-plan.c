// SPDX-License-Identifier: MIT
#include "usb/UsbMapPlan.h"
#include "usb/UsbDmaPool.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 static const struct {uint64_t physical,size,va;} maps[]={ACE6_XUSB_MMIO_MAPS};
 uint64_t bytes=0;unsigned cases=0;
#define CHECK(x) do{assert(x);cases++;}while(0)
 CHECK(sizeof(maps)/sizeof(maps[0])==8);
 for(unsigned i=0;i<8;i++){CHECK(maps[i].size==4096&&(maps[i].physical&4095)==0);bytes+=maps[i].size;}
 CHECK(bytes==32768);
 static const uint64_t used[]={0x139018,0x13902c,0x139028,0x13908c,0x139090,0x139004,0x139000,0x150000,
  0x88e3054,0x88e303c,0x88e3064,0xa60c120,0xa60c200,0xa60c2c0,0xa60c704,0xa60c70c,0xa60c708,0xa60c720,
  0xa60c400,0xa60c404,0xa60c408,0xa60c40c,0xa60c8fc,0xa6f8808,0xa6f8810,
  0x15000000,0x15000020,0x15000024,0x15000028,0x15000048,0x15000ff8,0x15001008,0x15001808,0x15082058};
 for(unsigned i=0;i<sizeof(used)/sizeof(used[0]);i++)CHECK(ace6_usb_mmio_planned(used[i]));
 CHECK(!ace6_usb_mmio_planned(0x15083000));CHECK(!ace6_usb_mmio_planned(0xa60d000));
 CHECK(!ace6_usb_mmio_planned(ACE6_XUSB_DMA_BASE));CHECK(!ace6_usb_mmio_planned(0xa60c701));
 printf("USB map plan: %u page/coverage/isolation cases PASS; MMIO=32768 bytes; DMA must use general kernel_map\n",cases);return 0;
}
