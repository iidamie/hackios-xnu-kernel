// SPDX-License-Identifier: MIT
// A private slice of the launcher's already-owned 64 MiB low reservation.
// Never allocate/free firmware pages or use unowned high addresses for DMA.
#ifndef ACE6_USB_DMA_POOL_H
#define ACE6_USB_DMA_POOL_H
#include <stdint.h>
#include <stddef.h>
#define ACE6_XUSB_STAGING_BASE UINT64_C(0xc0000000)
#define ACE6_XUSB_STAGING_BYTES UINT64_C(0x4000000)
#ifndef ACE6_XUSB_DMA_BASE
#define ACE6_XUSB_DMA_BASE UINT64_C(0xc2000000)
#endif
#define ACE6_XUSB_DMA_BYTES UINT64_C(0x400000)
#define ACE6_XUSB_DMA_PAGES 1024U
#define ACE6_XUSB_MAX_PAYLOAD (ACE6_XUSB_DMA_BASE - ACE6_XUSB_STAGING_BASE)
#define ACE6_XUSB_MAX_TRANSFER 65536U
struct ace6_usb_dma_pool {uint8_t *virtual_base;uint16_t length[ACE6_XUSB_DMA_PAGES];uint8_t used[ACE6_XUSB_DMA_PAGES];unsigned live,high_water;};
static int ace6_usb_workspace_valid(uint64_t base,uint64_t reservation,uint64_t payload){
 return base==ACE6_XUSB_STAGING_BASE&&reservation==ACE6_XUSB_STAGING_BYTES&&payload>=8&&payload<=ACE6_XUSB_MAX_PAYLOAD&&
  ACE6_XUSB_DMA_BASE>=base+payload&&ACE6_XUSB_DMA_BASE+ACE6_XUSB_DMA_BYTES<=base+reservation;
}
static void *ace6_usb_dma_alloc(struct ace6_usb_dma_pool *p,size_t pages,size_t alignment){
 if(!p||!p->virtual_base||!pages||pages>ACE6_XUSB_DMA_PAGES||alignment!=4096)return NULL;
 for(unsigned first=0;first+pages<=ACE6_XUSB_DMA_PAGES;first++){
  unsigned n=0;while(n<pages&&!p->used[first+n])n++;if(n!=pages){first+=n;continue;}
  p->length[first]=(uint16_t)pages;for(n=0;n<pages;n++)p->used[first+n]=1;
  p->live+=(unsigned)pages;if(p->live>p->high_water)p->high_water=p->live;
  return p->virtual_base+(size_t)first*4096;
 }return NULL;
}
static int ace6_usb_dma_free(struct ace6_usb_dma_pool *p,void *pointer,size_t pages){
 if(!p||!p->virtual_base||!pointer||!pages||pages>ACE6_XUSB_DMA_PAGES)return 0;
 uintptr_t at=(uintptr_t)pointer,base=(uintptr_t)p->virtual_base;if(at<base||at-base>=ACE6_XUSB_DMA_BYTES||(at-base)%4096)return 0;
 unsigned first=(unsigned)((at-base)/4096);if(p->length[first]!=pages||first+pages>ACE6_XUSB_DMA_PAGES)return 0;
 for(unsigned n=0;n<pages;n++)if(!p->used[first+n])return 0;
 for(unsigned n=0;n<pages;n++)p->used[first+n]=0;p->length[first]=0;p->live-=(unsigned)pages;return 1;
}
static uint64_t ace6_usb_dma_physical(const struct ace6_usb_dma_pool *p,const void *pointer,size_t bytes){
 if(!p||!p->virtual_base||!pointer)return 0;
 uintptr_t at=(uintptr_t)pointer,base=(uintptr_t)p->virtual_base;if(at<base||at-base>=ACE6_XUSB_DMA_BYTES||bytes>ACE6_XUSB_DMA_BYTES-(at-base))return 0;
 unsigned page=(unsigned)((at-base)/4096),head=page;while(head&&!p->length[head])head--;
 if(!p->length[head]||!p->used[page]||at-base+(uint64_t)bytes>((uint64_t)head+p->length[head])*4096)return 0;
 return ACE6_XUSB_DMA_BASE+(at-base);
}
#endif
