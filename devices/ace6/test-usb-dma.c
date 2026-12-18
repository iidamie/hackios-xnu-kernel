// SPDX-License-Identifier: MIT
#include "usb/UsbDmaPool.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(void){
 struct ace6_usb_dma_pool p={0};p.virtual_base=malloc((size_t)ACE6_XUSB_DMA_BYTES);assert(p.virtual_base);unsigned cases=0;
#define CHECK(x) do{assert(x);cases++;}while(0)
 CHECK(ace6_usb_workspace_valid(0xc0000000,0x4000000,19034536));
 CHECK(ace6_usb_workspace_valid(0xc0000000,0x4000000,ACE6_XUSB_MAX_PAYLOAD));
 CHECK(!ace6_usb_workspace_valid(0xc0000000,0x4000000,ACE6_XUSB_MAX_PAYLOAD+1));
 CHECK(ace6_usb_workspace_valid(0xc0000000,0x4000000,37904392)==(ACE6_XUSB_MAX_PAYLOAD>=37904392));
 CHECK(!ace6_usb_workspace_valid(0xc0000000,0x3000000,19034536));
 CHECK(!ace6_usb_workspace_valid(0xc1000000,0x4000000,19034536));
 CHECK(!ace6_usb_dma_alloc(&p,0,4096));CHECK(!ace6_usb_dma_alloc(&p,1025,4096));CHECK(!ace6_usb_dma_alloc(&p,1,8192));
 void *a=ace6_usb_dma_alloc(&p,2,4096),*b=ace6_usb_dma_alloc(&p,16,4096);CHECK(a==p.virtual_base);CHECK(b==p.virtual_base+8192);
 CHECK(ace6_usb_dma_physical(&p,a,8192)==ACE6_XUSB_DMA_BASE);
 CHECK(ace6_usb_dma_physical(&p,(uint8_t *)a+4095,2)==ACE6_XUSB_DMA_BASE+4095);
 CHECK(!ace6_usb_dma_physical(&p,a,8193));CHECK(!ace6_usb_dma_physical(&p,p.virtual_base+18*4096,1));
 CHECK(!ace6_usb_dma_physical(&p,(void *)((uintptr_t)p.virtual_base-1),1));
 CHECK(!ace6_usb_dma_free(&p,a,1));CHECK(!ace6_usb_dma_free(&p,(uint8_t *)a+4096,1));CHECK(!ace6_usb_dma_free(&p,(uint8_t *)a+1,2));
 CHECK(ace6_usb_dma_free(&p,a,2));CHECK(!ace6_usb_dma_free(&p,a,2));CHECK(!ace6_usb_dma_physical(&p,a,1));
 void *c=ace6_usb_dma_alloc(&p,2,4096);CHECK(c==a);CHECK(ace6_usb_dma_free(&p,c,2));CHECK(ace6_usb_dma_free(&p,b,16));CHECK(p.live==0&&p.high_water==18);
 a=ace6_usb_dma_alloc(&p,1024,4096);CHECK(a==p.virtual_base);CHECK(!ace6_usb_dma_alloc(&p,1,4096));
 CHECK(ace6_usb_dma_physical(&p,p.virtual_base+ACE6_XUSB_DMA_BYTES-1,1)==ACE6_XUSB_DMA_BASE+ACE6_XUSB_DMA_BYTES-1);
 CHECK(!ace6_usb_dma_physical(&p,p.virtual_base+ACE6_XUSB_DMA_BYTES-1,2));CHECK(ace6_usb_dma_free(&p,a,1024));
 CHECK(!ace6_usb_dma_physical(&p,p.virtual_base+ACE6_XUSB_DMA_BYTES,0));
 free(p.virtual_base);printf("USB DMA: %u ownership/allocation/translation bounds cases PASS\n",cases);return 0;
}
