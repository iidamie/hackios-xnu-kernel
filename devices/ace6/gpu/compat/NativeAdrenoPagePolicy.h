/* SPDX-License-Identifier: MIT */
#pragma once
#include <stddef.h>
#include <stdint.h>
/* CPU allocation/cache pages and GPU translation leaves are separate units.
 * These helpers perform no mapping, register access or cache operation. */
static inline bool NativeAdrenoCpuPageLayout(uint64_t compiled,uint64_t kernel,uint64_t map,
                                              uint64_t tcr,uint64_t sctlr,uint64_t ttbr1)
{
    if ((compiled!=4096 && compiled!=16384) || kernel!=compiled || map!=compiled || !(sctlr&1)) return false;
    const unsigned tg0=(unsigned)((tcr>>14)&3),tg1=(unsigned)((tcr>>30)&3);
    const uint64_t lower=tg0==0?4096:tg0==2?16384:0,upper=tg1==2?4096:tg1==1?16384:0;
    /* XNU's PAGE_RATIO permits a VM page to cover several hardware leaves.
     * CPU conversion granules must divide the native VM allocation unit. */
    return lower && upper && compiled%lower==0 && compiled%upper==0 &&
           (ttbr1 & (UINT64_C(0x0000ffffffffffff) & ~(upper-1)))!=0;
}
static inline bool NativeAdrenoBackingBytes(size_t logical,size_t page,size_t *backing)
{
    if (!backing || !logical || (logical&4095) || (page!=4096 && page!=16384) ||
        logical>SIZE_MAX-(page-1)) return false;
    *backing=(logical+page-1)&~(page-1);
    return *backing>=logical;
}
static inline bool NativeAdrenoWholeCpuSpan(uint64_t physical,uint64_t bytes,uint64_t page,
                                           uint64_t base,uint64_t size)
{
    return (page==4096 || page==16384) && bytes && !((physical|bytes)&(page-1)) &&
           physical>=base && physical<=UINT64_MAX-bytes && physical-base<=size && bytes<=size-(physical-base);
}
