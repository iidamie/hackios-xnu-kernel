// SPDX-License-Identifier: MIT
#include "full-boot-contract.h"
static const volatile uint64_t ace6_full_stamp[]={0x314e495736454341ULL,ACE6_KERNEL_BASE,ACE6_KERNEL_END,ACE6_FULL_MAGIC,5};
efi_status EFIAPI efi_main(efi_handle image,efi_system_table *st){
 static const efi_guid loaded_guid=EFI_LOADED_IMAGE_GUID,gop_guid=EFI_GOP_GUID;
 static uint8_t map[65536];efi_loaded_image *loaded=NULL;struct ace6_full_options o;
 uint64_t size=sizeof(map),key=0,stride=0;uint32_t ver=0;int payload_owned=0,window_owned=0,console_owned=0;
 const efi_status invalid=EFI_ERROR_BIT|2;if(!st||!st->bs)return invalid;ST=st;BS=st->bs;IMAGE=image;PLAT=&platform_ace6_early;
 if(EFI_ERROR(BS->handle_protocol(image,&loaded_guid,(void **)&loaded))||!loaded||loaded->load_options_size!=sizeof(o)||!loaded->load_options)return invalid;
 memcpy(&o,loaded->load_options,sizeof(o));if(!ace6_full_options_valid(&o))return invalid;
 if(EFI_ERROR(BS->get_memory_map(&size,map,&key,&stride,&ver))||size>sizeof(map)||stride<sizeof(efi_memory_descriptor)||size%stride)return invalid;
 for(uint64_t at=0;at<size;at+=stride){const efi_memory_descriptor *d=(const void *)(map+at);if(d->pages>(UINT64_MAX-d->phys_start)/4096)return invalid;uint64_t end=d->phys_start+d->pages*4096;
  if(d->type==EfiLoaderData&&d->phys_start<=ACE6_PAYLOAD_BASE&&end>=ACE6_PAYLOAD_BASE+ACE6_PAYLOAD_RESERVATION)payload_owned=1;
  if(ace6_kernel_claim_valid(d->type,d->phys_start,d->pages))window_owned=1;
  if((d->type==1||d->type==3||d->type==5)&&o.console_putc>=d->phys_start&&o.console_putc<end)console_owned=1;
 }
 if(!payload_owned||!window_owned||!console_owned)return invalid;
 ace6_console_putc=(void (*)(char))(uintptr_t)o.console_putc;
 print("ACE6 FULL BOOT ABI=%d window=%x..%x\n",ace6_full_stamp[4],ace6_full_stamp[1],ace6_full_stamp[2]);
 if(!ace6_cpu_compatible(READ_SYSREG(CurrentEL)>>2,READ_SYSREG(MIDR_EL1),READ_SYSREG(MPIDR_EL1),READ_SYSREG(ID_AA64MMFR0_EL1),READ_SYSREG(ICC_SRE_EL1),READ_SYSREG(CPACR_EL1)))return invalid;
 if(EFI_ERROR(BS->locate_protocol(&gop_guid,NULL,(void **)&GOP))||!GOP||!GOP->mode||!GOP->mode->info||GOP->mode->fb_base!=0xfc800000ULL||GOP->mode->fb_size<1272ULL*2800*4||GOP->mode->info->width!=1272||GOP->mode->info->height!=2800||GOP->mode->info->pixels_per_scanline!=1272)return invalid;
 SCREEN.base=GOP->mode->fb_base;SCREEN.width=1272;SCREEN.height=2800;SCREEN.stride=5088;
 volatile uint32_t *usb=(volatile uint32_t *)(uintptr_t)0xa600000;
 if(!ace6_full_quiet(usb[0xc704/4],usb[0xc70c/4],usb[0xc708/4],usb[0xc720/4],usb[0xc400/4],usb[0xc404/4])){print("ACE6 FULL BOOT BLOCKED: USB not quiescent.\n");return invalid;}
 if(!ace6_full_payload_valid((const void *)(uintptr_t)o.payload_base,o.payload_bytes)){print("ACE6 FULL BOOT BLOCKED: payload contract.\n");return invalid;}
 print("ACE6 FULL HANDOFF system=%x bytes=%x crc32=%x; USB halted.\n",o.system_base,o.system_bytes,(uint64_t)o.system_crc32);
 if(!run_kernel(1,0))return invalid;
 print("ACE6 FULL BOOT RETURNED reason=%d esr=%x; inspect kernel log.\n",loader_ctx[CTX_REASON],loader_ctx[CTX_ESR]);return loader_ctx[CTX_REASON]?(EFI_ERROR_BIT|7):0;
}
