// SPDX-License-Identifier: MIT
// Register facts from this unit's FDT and the pinned OnePlus Sun sources.
// Pure read-only policy: no clock, PHY, SMMU or DMA register stores.
#ifndef ACE6_USB_GATE_H
#define ACE6_USB_GATE_H
#ifdef ACE6_USB_GATE_HOST
#include <stdint.h>
typedef uint32_t usb_u32; typedef uint64_t usb_u64;
#else
typedef UINT32 usb_u32; typedef UINT64 usb_u64;
#endif
#define ACE6_USB_CORE 0x0A600000ULL
#define ACE6_USB_PHY 0x088E3000ULL
#define ACE6_USB_SMMU 0x15000000ULL
enum ace6_usb_gate_code { UsbGateReady,UsbGateClock,UsbGatePowerReset,UsbGatePhyConfig,UsbGateCoreId,UsbGateSmmuUnreadable,UsbGateSmmuNoBypass,UsbGateSmmuTranslated,UsbGateSmmuAmbiguous };
struct ace6_usb_gate {
    usb_u32 code,phase,clocks[5],gdsc,reset,phy_reset,phy_common,phy_utmi,phy_ctrl2;
    usb_u32 core_id,usb2_cfg,smmu_id0,smmu_cr0,matches,smr,s2cr,index;
    usb_u32 groups,scanned,valid;
};
static inline const char *ace6_usb_gate_name(usb_u32 code) {
    static const char *names[]={"READY","CLOCKS_NOT_PROVEN","POWER_OR_RESET_NOT_READY","INHERITED_PHY_CONFIG_NOT_READY","UNSUPPORTED_DWC3_ID","SMMU_NOT_PROVEN","USB_STREAM_BYPASS_NOT_PROVEN","USB_STREAM_TRANSLATED","AMBIGUOUS_USB_STREAM"};
    return code<sizeof(names)/sizeof(names[0])?names[code]:"UNKNOWN";
}
static inline usb_u32 ace6_usb_check(usb_u32 (*read32)(usb_u64),struct ace6_usb_gate *o) {
    static const usb_u64 gates[]={0x139018,0x13902c,0x139028,0x13908c,0x139090};
#define USB_RETURN(c) do { o->code=(c);return (c); } while(0)
    o->phase=1;
    for(usb_u32 i=0;i<5;i++)o->clocks[i]=read32(gates[i]);
    for(usb_u32 i=0;i<5;i++)if(o->clocks[i]==0xffffffffU||(o->clocks[i]&0x80000000U)||!(o->clocks[i]&1))USB_RETURN(UsbGateClock);
    o->phase=2;o->gdsc=read32(0x139004);o->reset=read32(0x139000);o->phy_reset=read32(0x150000);
    if(o->gdsc==0xffffffffU||!(o->gdsc&0x80000000U)||(o->gdsc&1)||(o->reset&1)||(o->phy_reset&1))USB_RETURN(UsbGatePowerReset);
    o->phase=3;o->phy_common=read32(ACE6_USB_PHY+0x54);o->phy_utmi=read32(ACE6_USB_PHY+0x3c);o->phy_ctrl2=read32(ACE6_USB_PHY+0x64);
    if(o->phy_common==0xffffffffU||o->phy_utmi==0xffffffffU||o->phy_ctrl2==0xffffffffU||(o->phy_common&4)||!(o->phy_utmi&1)||!(o->phy_ctrl2&4))USB_RETURN(UsbGatePhyConfig);
    o->phase=4;o->core_id=read32(ACE6_USB_CORE+0xc120);o->usb2_cfg=read32(ACE6_USB_CORE+0xc200);
    if(o->usb2_cfg==0xffffffffU||(o->usb2_cfg&0x80000000U))USB_RETURN(UsbGatePhyConfig);
    if((o->core_id&0xffff0000U)!=0x55330000U&&(o->core_id&0xffff0000U)!=0x33310000U)USB_RETURN(UsbGateCoreId);
    o->phase=5;o->smmu_id0=read32(ACE6_USB_SMMU+0x20);o->smmu_cr0=read32(ACE6_USB_SMMU);
    // ID0.NUMSMRG is eight bits; do not confuse it with context-bank limits.
    // The final possible S2CR (index 254) is at 0xff8, inside our 4 KiB map.
    usb_u32 count=o->smmu_id0&255;
    o->groups=count;o->scanned=0;o->valid=0;o->matches=0;
    if(o->smmu_id0==0xffffffffU||o->smmu_cr0==0xffffffffU||!(o->smmu_id0&(1U<<27))||!count||(o->smmu_cr0&1))USB_RETURN(UsbGateSmmuUnreadable);
    usb_u32 extended=(o->smmu_id0&(1U<<8))&&(o->smmu_cr0&(1U<<3));
    o->matches=0;
    for(usb_u32 i=0;i<count;i++) {
        usb_u32 smr=read32(ACE6_USB_SMMU+0x800+4*i);
        usb_u32 s2cr=extended?read32(ACE6_USB_SMMU+0xc00+4*i):0;
        o->scanned++;
        if(extended?!(s2cr&(1U<<10)):!(smr&0x80000000U))continue;
        o->valid++;
        usb_u32 mask=(smr>>16)&(extended?0xffffU:0x7fffU);
        if((0x40U&~mask)!=((smr&0xffffU)&~mask))continue;
        if(!extended)s2cr=read32(ACE6_USB_SMMU+0xc00+4*i);
        o->matches++;o->smr=smr;o->s2cr=s2cr;o->index=i;
    }
    if(!o->matches)USB_RETURN(UsbGateSmmuNoBypass);
    if(o->matches!=1)USB_RETURN(UsbGateSmmuAmbiguous);
    if(((o->s2cr>>16)&3)!=1)USB_RETURN(UsbGateSmmuTranslated);
    o->phase=6;USB_RETURN(UsbGateReady);
#undef USB_RETURN
}
#endif
