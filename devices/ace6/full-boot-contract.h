// SPDX-License-Identifier: MIT
// ABI-v5; exact 20F66 images and stopped USB before XNU.
#ifndef ACE6_FULL_BOOT_CONTRACT_H
#define ACE6_FULL_BOOT_CONTRACT_H
#include "early-loader-contract.h"
#ifdef HAKIOS_ACE6_ADSP_METADATA
#include "AdspMetadataWorkspace.h"
#endif
#define ACE6_FULL_MAGIC 0x3548434E554C3641ULL
#define ACE6_FULL_VERSION 5
#define ACE6_FULL_SYSTEM_BASE 0x908000000ULL
#define ACE6_FULL_SYSTEM_BYTES 0x939fc000ULL
#define ACE6_FULL_SYSTEM_CRC32 0x678b7274U
#ifndef ACE6_FULL_ROOT_BYTES
#define ACE6_FULL_ROOT_BYTES 0x400000ULL
#endif
#ifndef ACE6_FULL_ROOT_FNV
#define ACE6_FULL_ROOT_FNV 0x4c5c026d5d30ed6bULL
#endif
_Static_assert(ACE6_FULL_ROOT_BYTES&&!(ACE6_FULL_ROOT_BYTES&4095)&&ACE6_FULL_ROOT_BYTES<=ACE6_PAYLOAD_RESERVATION-0x100000,"bounded aligned root profile");
#ifdef HAKIOS_ACE6_ADSP_FIRMWARE
#include "AdspFirmwareLayout.h"
#define ACE6_FULL_TRANSFER_BYTES ACE6_ADSP_FW_TRANSFER_BYTES
#define ACE6_FULL_TRANSFER_CRC32 ACE6_ADSP_FW_TRANSFER_CRC32
#else
#define ACE6_FULL_TRANSFER_BYTES ACE6_FULL_SYSTEM_BYTES
#define ACE6_FULL_TRANSFER_CRC32 ACE6_FULL_SYSTEM_CRC32
#endif
static inline int ace6_full_transfer_valid(uint64_t bytes,uint32_t crc){return bytes==ACE6_FULL_TRANSFER_BYTES&&crc==ACE6_FULL_TRANSFER_CRC32;}
#ifndef ACE6_FULL_CMDLINE
#define ACE6_FULL_CMDLINE "cpus=1 bootcpu=0"
#endif
struct ace6_full_options {
 uint64_t magic; uint32_t version,bytes;
 uint64_t payload_base,payload_bytes,reservation_bytes,checkpoint,console_putc,reserved;
 uint64_t system_base,system_bytes; uint32_t system_crc32,flags; uint64_t reserved2;
};
_Static_assert(sizeof(struct ace6_full_options)==96,"full boot ABI size");
static inline int ace6_full_options_valid(const struct ace6_full_options *o){
 return o&&o->magic==ACE6_FULL_MAGIC&&o->version==5&&o->bytes==sizeof(*o)&&
 o->payload_base==ACE6_PAYLOAD_BASE&&o->payload_bytes>=8&&o->payload_bytes<=ACE6_PAYLOAD_RESERVATION-0x100000&&
 o->reservation_bytes==ACE6_PAYLOAD_RESERVATION&&!o->checkpoint&&o->console_putc&&!(o->console_putc&3)&&!o->reserved&&
 o->system_base==ACE6_FULL_SYSTEM_BASE&&o->system_bytes==ACE6_FULL_SYSTEM_BYTES&&
 o->system_crc32==ACE6_FULL_SYSTEM_CRC32&&o->flags==3&&!o->reserved2
#ifdef HAKIOS_ACE6_ADSP_METADATA
 &&ap_workspace(o->payload_base,o->payload_bytes,o->reservation_bytes,0xc2000000,0x400000,AP_METADATA_BASE,AP_METADATA_BYTES)
#endif
 ;
}
static inline int ace6_full_quiet(uint32_t dctl,uint32_t dsts,uint32_t devten,uint32_t eps,uint32_t lo,uint32_t hi){
 return !(dctl&0x80000000U)&&(dsts&0x400000U)&&!devten&&!eps&&!lo&&!hi;
}
static inline int ace6_full_payload_valid(const uint8_t *p,uint64_t bytes){
 if(!p||bytes<8||bytes>ACE6_PAYLOAD_RESERVATION-0x100000||ace6_le32(p)!=0x50554e58||ace6_le32(p+4)!=bytes-8)return 0;
 uint64_t at=8; unsigned kernel=0,root=0,cmd=0,res=0,check=0;
 while(bytes-at>=24){
  const uint8_t *e=p+at; uint64_t n=ace6_le32(e+16),pad=(n+15)&~15ULL;
  if(!e[0]){if(bytes-at!=24)return 0;for(unsigned i=0;i<24;i++)if(e[i])return 0;return kernel==1&&root==1&&cmd==1&&res==1&&check==1;}
  if(ace6_le32(e+20)||pad>bytes-at-24)return 0;
  const uint8_t *d=e+24;
  if(ace6_entry_name(e,"kernel")){if(++kernel!=1||n<32||ace6_le32(d)!=0xfeedfacf||ace6_le32(d+4)!=0x100000c||ace6_le32(d+12)!=2)return 0;}
  else if(ace6_entry_name(e,"ramdisk")){
   if(++root!=1||n!=ACE6_FULL_ROOT_BYTES||ace6_le32(d+32)!=0x4253584e||ace6_le32(d+36)!=4096||ace6_le32(d+40)!=ACE6_FULL_ROOT_BYTES/4096||ace6_le32(d+44))return 0;
   uint64_t h=0xcbf29ce484222325ULL;for(uint64_t i=0;i<n;i++)h=(h^d[i])*0x100000001b3ULL;
   if(h!=ACE6_FULL_ROOT_FNV)return 0;
  }else if(ace6_entry_name(e,"cmdline")){static const char want[]=ACE6_FULL_CMDLINE;if(++cmd!=1||n!=sizeof(want))return 0;for(unsigned i=0;i<sizeof(want);i++)if(d[i]!=(uint8_t)want[i])return 0;}
  else if(ace6_entry_name(e,"rdres")){static const char want[]="939fc000";if(++res!=1||n!=sizeof(want))return 0;for(unsigned i=0;i<sizeof(want);i++)if(d[i]!=(uint8_t)want[i])return 0;}
  else if(ace6_entry_name(e,"checkpoint")){if(++check!=1||n!=2||d[0]!='1'||d[1])return 0;}
  else {return 0;}
  at+=24+pad;
 }return 0;
}
#endif
