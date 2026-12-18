// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include "early-loader-contract.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Root contract failed line %d\n", __LINE__); return 1; } } while (0)
int main(int argc,char **argv) {
    CHECK(argc==2);FILE *f=fopen(argv[1],"rb");CHECK(f);
    CHECK(!fseek(f,0,SEEK_END));long n=ftell(f);CHECK(n>0);rewind(f);
    uint8_t *p=malloc((size_t)n);CHECK(p);CHECK(fread(p,1,(size_t)n,f)==(size_t)n);fclose(f);
    CHECK(ACE6_LAUNCH_VERSION==4);CHECK(ace6_payload_valid(p,n));
    CHECK(ace6_payload_allows_checkpoint(p,n,0));CHECK(!ace6_payload_allows_checkpoint(p,n,999));
    CHECK(!ace6_payload_valid(p,n-1));
    uint64_t at=8;unsigned roots=0;
    while(p[at]) {
        uint64_t size=ace6_le32(p+at+16);
        if(ace6_entry_name(p+at,"ramdisk")) {
            uint8_t *data=p+at+24;roots++;CHECK(ace6_apfs_root_valid(data,size));
            CHECK(!ace6_apfs_root_valid(data,size-1));
            data[size-1]^=1;CHECK(!ace6_payload_valid(p,n));data[size-1]^=1;
            data[32]^=1;CHECK(!ace6_payload_valid(p,n));data[32]^=1;
        }
        if(ace6_entry_name(p+at,"cmdline")) {
            p[at+24+5]='8';CHECK(!ace6_payload_valid(p,n));p[at+24+5]='1';
        }
        at+=24+((size+15) & ~15ULL);
    }
    CHECK(roots==1);CHECK(ace6_payload_valid(p,n));
    struct ace6_launch_options o={ACE6_LAUNCH_MAGIC,4,64,ACE6_PAYLOAD_BASE,(uint64_t)n,ACE6_PAYLOAD_RESERVATION,0,0x12340000,0};
    CHECK(ace6_launch_options_valid(&o));o.checkpoint=999;CHECK(!ace6_launch_options_valid(&o));o.checkpoint=0;
    o.version=3;CHECK(!ace6_launch_options_valid(&o));
    CHECK(ace6_kernel_claim_valid(2,ACE6_KERNEL_BASE,0x180000000ULL/4096));
    CHECK(!ace6_kernel_claim_valid(2,ACE6_KERNEL_BASE,0x40000000ULL/4096));
    free(p);puts("ABI-v4 root C: exact APFS, corruption/truncation, single-core and profile isolation PASS");return 0;
}
