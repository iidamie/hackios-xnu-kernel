// SPDX-License-Identifier: MIT
// Map only proven register pages. All new USB mappings use kernel_map through
// ml_io_map_unmappable, leaving XNU's fixed 8MiB permanent io_submap untouched.
#ifndef ACE6_USB_MAP_PLAN_H
#define ACE6_USB_MAP_PLAN_H
#include <stdint.h>
#define ACE6_XUSB_CONTROLLER_MAPS \
 {0x139000,0x1000,0},{0x150000,0x1000,0},{0xa60c000,0x1000,0},{0xa6f8000,0x1000,0}, \
 {0x15000000,0x1000,0},{0x15001000,0x1000,0},{0x15082000,0x1000,0}
#define ACE6_XUSB_MMIO_MAPS ACE6_XUSB_CONTROLLER_MAPS,{0x88e3000,0x1000,0}
static inline int ace6_usb_mmio_planned(uint64_t address){
 static const struct {uint64_t physical,size,unused;} maps[]={ACE6_XUSB_MMIO_MAPS};
 if(address&3)return 0;
 for(unsigned i=0;i<sizeof(maps)/sizeof(maps[0]);i++)if(address>=maps[i].physical&&address-maps[i].physical<=maps[i].size-4)return 1;
 return 0;
}
#endif
