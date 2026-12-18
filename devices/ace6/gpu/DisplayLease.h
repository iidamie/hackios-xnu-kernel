/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DISPLAY_LEASE_H
#define ACE6_DISPLAY_LEASE_H
#include "ScanoutLease.h"
/* Kernel-only framebuffer adapter. No task/physical address is accepted from
 * userspace. Returned descriptor is borrowed until End succeeds. It describes
 * only the firmware framebuffer's native-page-rounded prefix. */
class IOMemoryDescriptor;
struct Ace6DisplayLeaseInfo {
 uint64_t sequence;Ace6ScanoutLease::Mode mode;IOMemoryDescriptor *memory;
};
extern "C" int Ace6DisplayLeaseBegin(void *owner,Ace6DisplayLeaseInfo *);
extern "C" int Ace6DisplayLeaseImport(void *owner,uint64_t sequence,uint64_t offset,uint64_t bytes);
extern "C" int Ace6DisplayLeaseSubmit(void *owner,uint64_t sequence,uint64_t fence);
extern "C" int Ace6DisplayLeaseComplete(void *owner,uint64_t sequence,uint64_t fence,int device_idle);
extern "C" int Ace6DisplayLeaseUnimport(void *owner,uint64_t sequence,int tlb_retired);
extern "C" int Ace6DisplayLeaseOwned(void *owner,uint64_t sequence);
extern "C" int Ace6DisplayLeaseEnd(void *owner,uint64_t sequence,int mappings_revoked,int device_idle);
#endif
