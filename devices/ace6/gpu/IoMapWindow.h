/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* ml_io_map rounds its allocation to PAGE_SIZE; ml_io_unmap does not.
 * Keep allocator coordinates separate from the logical register window. */
typedef struct {
    uint64_t physical_base,span,offset,logical_bytes,page_bytes;
    uintptr_t base,address;
    uint32_t active,maps,releases,errors;
} Ace6IoWindow;
typedef struct {
    void *cookie;
    uintptr_t (*allocate)(void *,uint64_t,uint64_t);
    int (*release)(void *,uintptr_t,uint64_t);
} Ace6IoWindowOps;
static inline uintptr_t Ace6IoWindowOpen(Ace6IoWindow *w,const Ace6IoWindowOps *ops,
                                       uint64_t physical,uint64_t bytes,uint64_t page)
{
    if(!w)return 0;
    if(w->active||!ops||!ops->allocate||!ops->release||!physical||!bytes||page<4096||(page&(page-1))||
       physical>UINT64_MAX-bytes){w->errors++;return 0;}
    const uint64_t mask=page-1,offset=physical&mask;
    if(bytes>UINT64_MAX-offset||bytes+offset>UINT64_MAX-mask){w->errors++;return 0;}
    const uint64_t span=(bytes+offset+mask)&~mask,base=physical&~mask;
    if(!span||base>UINT64_MAX-span){w->errors++;return 0;}
    w->physical_base=base;w->span=span;w->offset=offset;w->logical_bytes=bytes;w->page_bytes=page;
    w->base=ops->allocate(ops->cookie,base,span);
    if(!w->base)return 0;
    w->active=1;w->maps++;
    if((w->base&mask)||offset>UINTPTR_MAX-w->base){w->errors++;return 0;}
    w->address=w->base+(uintptr_t)offset;
    return w->address;
}
static inline int Ace6IoWindowClose(Ace6IoWindow *w,const Ace6IoWindowOps *ops,uintptr_t address,uint64_t logical_bytes)
{
    if(!w)return 0;
    if(!ops||!ops->release||!w->active||address!=w->address||logical_bytes!=w->logical_bytes||
       (w->base&(w->page_bytes-1))||(w->span&(w->page_bytes-1))){w->errors++;return 0;}
    if(ops->release(ops->cookie,w->base,w->span)){w->errors++;return 0;}
    w->active=0;w->releases++;return 1;
}
