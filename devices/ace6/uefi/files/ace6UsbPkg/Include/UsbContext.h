// SPDX-License-Identifier: MIT
// Read-only SMMUv2 context snapshot. No page-table memory or MMIO writes.
#ifndef ACE6_USB_CONTEXT_H
#define ACE6_USB_CONTEXT_H
#include "UsbGate.h"
enum ace6_usb_context_code { UsbContextIdentity,UsbContextActive,UsbContextLayout,UsbContextStage,UsbContextUnreadable,UsbContextStream };
struct ace6_usb_context {
  usb_u32 code,captured,id1,id2,pgshift,bank,cbar,cba2r,sctlr,tcr,tcr2,mair0,mair1,fsr,gfsr;
  usb_u64 cb_address,ttbr0,ttbr1;
};
static inline const char *ace6_usb_context_name(usb_u32 code) {
  static const char *names[]={"S1_DISABLED_S2_BYPASS","ACTIVE_TRANSLATION","CONTEXT_LAYOUT_NOT_PROVEN","STAGE_CONFIGURATION_NOT_SUPPORTED","CONTEXT_NOT_READABLE","UNIQUE_TRANSLATED_STREAM_NOT_PROVEN"};
  return code<sizeof(names)/sizeof(names[0])?names[code]:"UNKNOWN";
}
static inline usb_u32 ace6_usb_context_check(usb_u32 (*read32)(usb_u64),const struct ace6_usb_gate *g,struct ace6_usb_context *c) {
#define CTX_RETURN(v) do {c->code=(v);return (v);} while(0)
  if(g->code!=UsbGateSmmuTranslated||g->matches!=1||g->scanned!=g->groups||((g->s2cr>>16)&3)!=0)CTX_RETURN(UsbContextStream);
  c->id1=read32(ACE6_USB_SMMU+0x24);c->id2=read32(ACE6_USB_SMMU+0x28);c->captured=1;
  if(c->id1==0xffffffffU||c->id2==0xffffffffU||!(g->smmu_id0&(1U<<30)))CTX_RETURN(UsbContextUnreadable);
  c->pgshift=(c->id1&(1U<<31))?16:12;c->bank=g->s2cr&255;
  // Same NUMPAGENDXB-derived layout as the pinned Sun kernel, no DT override.
  usb_u64 global_bytes=1ULL<<(c->pgshift+((c->id1>>28)&7)+1);
  usb_u32 banks=c->id1&255,s2banks=(c->id1>>16)&255;
  if(!banks||s2banks>banks||c->bank>=banks||c->bank<s2banks||global_bytes>0x80000ULL||
     (usb_u64)banks>(global_bytes>>c->pgshift)||global_bytes+((usb_u64)(c->bank+1)<<c->pgshift)>0x100000ULL)CTX_RETURN(UsbContextLayout);
  c->cb_address=ACE6_USB_SMMU+global_bytes+((usb_u64)c->bank<<c->pgshift);
  usb_u64 gr1=ACE6_USB_SMMU+(1ULL<<c->pgshift),cb=c->cb_address;
  c->cbar=read32(gr1+4*c->bank);c->cba2r=read32(gr1+0x800+4*c->bank);c->captured=2;
  if(c->cbar==0xffffffffU||c->cba2r==0xffffffffU)CTX_RETURN(UsbContextUnreadable);
  c->sctlr=read32(cb);c->tcr2=read32(cb+0x10);c->tcr=read32(cb+0x30);
  c->ttbr0=read32(cb+0x20)|((usb_u64)read32(cb+0x24)<<32);
  c->ttbr1=read32(cb+0x28)|((usb_u64)read32(cb+0x2c)<<32);
  c->mair0=read32(cb+0x38);c->mair1=read32(cb+0x3c);c->fsr=read32(cb+0x58);c->gfsr=read32(ACE6_USB_SMMU+0x48);c->captured=3;
  if(c->cbar==0xffffffffU||c->cba2r==0xffffffffU||c->sctlr==0xffffffffU||c->tcr==0xffffffffU||c->tcr2==0xffffffffU)CTX_RETURN(UsbContextUnreadable);
  if(((c->cbar>>16)&3)!=1)CTX_RETURN(UsbContextStage);
  if(c->sctlr&1)CTX_RETURN(UsbContextActive);
  CTX_RETURN(UsbContextIdentity);
#undef CTX_RETURN
}
#endif
