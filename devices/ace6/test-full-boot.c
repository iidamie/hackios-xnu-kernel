// SPDX-License-Identifier: MIT
#define HAKIOS_ACE6_HIGH_RAM 1
#define HAKIOS_ACE6_EXPANDED_RAM 1
#include "full-boot-contract.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv){
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);assert(n>8);uint8_t *p=malloc((size_t)n);assert(p&&fread(p,1,(size_t)n,f)==(size_t)n);fclose(f);
 assert(ace6_full_payload_valid(p,(uint64_t)n));assert(!ace6_full_payload_valid(p,(uint64_t)n-1));
 struct ace6_full_options o={ACE6_FULL_MAGIC,5,96,ACE6_PAYLOAD_BASE,(uint64_t)n,ACE6_PAYLOAD_RESERVATION,0,0x1000,0,ACE6_FULL_SYSTEM_BASE,ACE6_FULL_SYSTEM_BYTES,ACE6_FULL_SYSTEM_CRC32,3,0};
 assert(ace6_full_options_valid(&o));
 for(unsigned i=0;i<sizeof(o);i++){uint8_t *b=(void *)&o;b[i]^=0x80;if((i<24||i>=32)&&!(i>=48&&i<56))assert(!ace6_full_options_valid(&o));b[i]^=0x80;}
 assert(ace6_full_quiet(0,0x400000,0,0,0,0));assert(!ace6_full_quiet(0x80000000,0x400000,0,0,0,0));
 assert(!ace6_full_quiet(0,0,0,0,0,0));assert(!ace6_full_quiet(0,0x400000,1,0,0,0));assert(!ace6_full_quiet(0,0x400000,0,1,0,0));assert(!ace6_full_quiet(0,0x400000,0,0,1,0));assert(!ace6_full_quiet(0,0x400000,0,0,0,1));
 for(uint64_t at=8;p[at];at+=24+((ace6_le32(p+at+16)+15ULL)&~15ULL)){
  uint8_t save=p[at];p[at]='!';assert(!ace6_full_payload_valid(p,(uint64_t)n));p[at]=save;
  if(ace6_entry_name(p+at,"ramdisk")){p[at+24+100]^=1;assert(!ace6_full_payload_valid(p,(uint64_t)n));p[at+24+100]^=1;}
 }
 assert(ace6_full_payload_valid(p,(uint64_t)n));free(p);puts("Full boot contract PASS: exact payload, ABI fields, root fingerprint and USB quiescence");return 0;
}
