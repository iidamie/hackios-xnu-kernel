/* SPDX-License-Identifier: MIT
 * Host test of the exact C validators compiled into the early loader.
 * Run with the real private XNUP file as its only argument.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "early-loader-contract.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Failed line %d: %s\n", __LINE__, #c); return 1; } } while (0)
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    FILE *f = fopen(argv[1], "rb"); CHECK(f);
    CHECK(!fseek(f, 0, SEEK_END)); long n = ftell(f); CHECK(n > 0);
    rewind(f); uint8_t *p = malloc((size_t)n); CHECK(p);
    CHECK(fread(p, 1, (size_t)n, f) == (size_t)n); fclose(f);
    CHECK(ace6_payload_valid(p, (uint64_t)n));
    CHECK(!ace6_payload_valid(p, (uint64_t)n - 1));
    p[4] ^= 1; CHECK(!ace6_payload_valid(p, (uint64_t)n)); p[4] ^= 1;
    p[8] = 'x'; CHECK(!ace6_payload_valid(p, (uint64_t)n)); p[8] = 'k';
    p[28] = 1; CHECK(!ace6_payload_valid(p, (uint64_t)n)); p[28] = 0;
    // Locate the actual command line and prove a multicore mutation is refused.
    uint64_t at = 8;
    int has_ramdisk = 0;
    while (p[at]) {
        uint64_t size = ace6_le32(p + at + 16);
        if (ace6_entry_name(p + at, "cmdline")) {
            p[at + 24 + 5] = '8'; CHECK(!ace6_payload_valid(p, (uint64_t)n));
            p[at + 24 + 5] = '1';
        }
        if (ace6_entry_name(p + at, "checkpoint")) {
            p[at + 24 + 1] = 'x'; CHECK(!ace6_payload_valid(p, (uint64_t)n));
            p[at + 24 + 1] = 0;
        }
        if (ace6_entry_name(p + at, "ramdisk")) {
            has_ramdisk = 1;
            p[at + 24] ^= 1;
            CHECK(!ace6_payload_valid(p, (uint64_t)n));
            p[at + 24] ^= 1;
        }
        at += 24 + ((size + 15) & ~15ULL);
    }
    CHECK(ace6_payload_valid(p, (uint64_t)n));
    CHECK(ace6_payload_allows_checkpoint(p, (uint64_t)n, 0) == has_ramdisk);
    CHECK(ace6_payload_allows_checkpoint(p, (uint64_t)n, 74));
    free(p);
    static const char log[] = "Hello from user space on Darwin!\nI am process 1, uid 0, console fd 3.\n";
    CHECK(ace6_log_contains(log, sizeof(log) - 1, "I am process 1, uid 0"));
    CHECK(!ace6_log_contains(log, 8, "I am process 1, uid 0"));
    CHECK(!ace6_log_contains(log, sizeof(log) - 1, "I am process 10"));
    CHECK(!ace6_log_contains(NULL, 99, "Hello"));
    CHECK(ace6_cpu_compatible(1, 0x514f0014, 0x80000000, 0x2100122100001024ULL, 7, 0x300000));
    CHECK(!ace6_cpu_compatible(2, 0x514f0014, 0x80000000, 0x2100122100001024ULL, 7, 0x300000));
    CHECK(!ace6_cpu_compatible(1, 0x514f0014, 0x80000100, 0x2100122100001024ULL, 7, 0x300000));
    CHECK(!ace6_cpu_compatible(1, 0x514f0014, 0x80000000, 0x21001221f0001024ULL, 7, 0x300000));
    CHECK(!ace6_cpu_compatible(1, 0x514f0014, 0x80000000, 0x2100122100001024ULL, 0, 0x300000));
    CHECK(ace6_kernel_claim_valid(2, ACE6_KERNEL_BASE, (ACE6_KERNEL_END-ACE6_KERNEL_BASE)/4096));
    CHECK(!ace6_kernel_claim_valid(7, ACE6_KERNEL_BASE, (ACE6_KERNEL_END-ACE6_KERNEL_BASE)/4096));
    CHECK(!ace6_kernel_claim_valid(2, ACE6_KERNEL_BASE+4096, (ACE6_KERNEL_END-ACE6_KERNEL_BASE)/4096));
    CHECK(!ace6_kernel_claim_valid(2, ACE6_KERNEL_BASE, (ACE6_KERNEL_END-ACE6_KERNEL_BASE)/4096-1));
    CHECK(ace6_return_log_valid(ACE6_KERNEL_BASE+4096, 4096, ACE6_KERNEL_BASE, ACE6_KERNEL_END-ACE6_KERNEL_BASE));
    CHECK(!ace6_return_log_valid(ACE6_KERNEL_BASE-1, 4096, ACE6_KERNEL_BASE, ACE6_KERNEL_END-ACE6_KERNEL_BASE));
    CHECK(!ace6_return_log_valid(UINT64_MAX-7, 4096, ACE6_KERNEL_BASE, ACE6_KERNEL_END-ACE6_KERNEL_BASE));
    CHECK(!ace6_return_log_valid(ACE6_KERNEL_END-4095, 4096, ACE6_KERNEL_BASE, ACE6_KERNEL_END-ACE6_KERNEL_BASE));
    struct ace6_launch_options o = {ACE6_LAUNCH_MAGIC, ACE6_LAUNCH_VERSION, 64, ACE6_PAYLOAD_BASE,
        (uint64_t)n, ACE6_PAYLOAD_RESERVATION, 999, 0x12340000, 0};
    CHECK(ace6_launch_options_valid(&o));
    o.magic ^= 0x0300000000000000ULL; CHECK(!ace6_launch_options_valid(&o)); o.magic ^= 0x0300000000000000ULL;
    o.version = ACE6_LAUNCH_VERSION + 1; CHECK(!ace6_launch_options_valid(&o)); o.version = ACE6_LAUNCH_VERSION;
    o.checkpoint = 1; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 5; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 11; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 21; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 60; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 70; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 71; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 72; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 73; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 74; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 75; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 0; CHECK(ace6_launch_options_valid(&o));
    o.checkpoint = 6; CHECK(!ace6_launch_options_valid(&o));
    o.checkpoint = 1; o.payload_base = 0xf0000000; CHECK(!ace6_launch_options_valid(&o));
    puts("Ace6 compiled C contract: real payload, CPU registers and rejection cases PASS");
    return 0;
}
