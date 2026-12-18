// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <sys/mman.h>
#include <stdint.h>
#include <stdatomic.h>
#include <assert.h>
#include <stdio.h>
#define STATIC static
#define VOID void
#define UINT64 uint64_t
#define UINTN uintptr_t
#define CHAR8 char
#define CONST const
#define BOOLEAN int
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define ACE6_HOST_EXPANDED_TEST 1
#define HAKIOS_ACE6_HIGH_RAM 1
#define HAKIOS_ACE6_EXPANDED_RAM 1
#include "early-loader-contract.h"
static int Denied, Corrupt;
static unsigned CacheCalls;
static void Line(const char *format, ...) { (void)format; }
static int ExpandedTranslation(uint64_t pa) {
    assert(pa >= ACE6_KERNEL_BASE && pa < ACE6_KERNEL_END && !(pa & 4095));
    return !Denied;
}
static void WriteBackInvalidateDataCacheRange(void *p, uintptr_t bytes) {
    assert((uintptr_t)p >= ACE6_KERNEL_BASE && (uintptr_t)p + bytes <= ACE6_KERNEL_END);
    assert(bytes == 8); CacheCalls++;
    if(Corrupt && (uintptr_t)p == ACE6_KERNEL_BASE) *(uint64_t *)p ^= 1;
}
static void MemoryFence(void) { atomic_thread_fence(memory_order_seq_cst); }
#include "uefi/files/ace6Pkg/Diagnostic/ExpandedRamProbe.inc"
int main(void) {
    uintptr_t bytes = ACE6_KERNEL_END - ACE6_KERNEL_BASE;
    void *p = mmap((void *)ACE6_KERNEL_BASE, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
    assert(p == (void *)ACE6_KERNEL_BASE);
    Denied = 1; assert(!ExpandedRamPrecheck()); assert(CacheCalls == 0);
    assert(mprotect(p, bytes, PROT_READ | PROT_WRITE) == 0);
    Denied = 0; assert(ExpandedRamPrecheck()); assert(CacheCalls == 24576);
    assert(*(uint64_t *)(ACE6_KERNEL_BASE + 4096) == 0);
    assert(*(uint64_t *)(ACE6_KERNEL_END - 8) == (0x5A5AA5A5FEDCBA98ULL ^ (ACE6_KERNEL_END - 8)));
    Corrupt = 1; assert(!ExpandedRamPrecheck());
    assert(munmap(p, bytes) == 0);
    puts("Expanded RAM sample C: closed translation gate, full sample bounds/count and corruption rejection PASS (host only)");
    return 0;
}
