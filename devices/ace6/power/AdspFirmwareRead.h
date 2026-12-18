// SPDX-License-Identifier: MIT
// Fixed container decoder; no firmware execution or secure-monitor operations.
#ifndef ACE6_ADSP_FIRMWARE_READ_H
#define ACE6_ADSP_FIRMWARE_READ_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
struct af_result {uint32_t code,files,verified;uint64_t bytes;};
typedef void (*af_digest)(const void *,size_t,uint8_t [32]);
static uint32_t af_u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t af_u64(const uint8_t *p){return (uint64_t)af_u32(p)|(uint64_t)af_u32(p+4)<<32;}
static void af_validate(const uint8_t *p,size_t bytes,const uint8_t expected[32],af_digest digest,struct af_result *r){
 memset(r,0,sizeof(*r));r->code=1;
 if(!p||!expected||!digest||bytes<64||bytes>64*1024*1024)return;
 if(memcmp(p,"ACE6ADSP",8)||af_u32(p+8)!=1||af_u64(p+24)!=bytes)return;
 uint32_t count=af_u32(p+12),table=af_u32(p+16),data=af_u32(p+20);
 if(!count||count>64||table!=64*count||data<64+table||data>bytes||(data&4095))return;
 r->code=2;uint64_t end=data;unsigned main=0,dtb=0;
 for(unsigned i=0;i<count;i++){
  const uint8_t *e=p+64+64*i;uint64_t off=af_u64(e+16),size=af_u64(e+24);
  size_t n=0;while(n<16&&e[n])n++;if(!n||n==16)return;
  for(size_t j=n;j<16;j++)if(e[j])return;
  if(strncmp((const char *)e,"adsp.",5)&&strncmp((const char *)e,"adsp_dtb.",9))return;
  size_t prefix=!strncmp((const char *)e,"adsp.",5)?5:9;
  int mdt=n==prefix+3&&!memcmp(e+prefix,"mdt",3);
  int split=n==prefix+3&&e[prefix]=='b'&&e[prefix+1]>='0'&&e[prefix+1]<='9'&&e[prefix+2]>='0'&&e[prefix+2]<='9';
  if(!mdt&&!split)return;
  main+=mdt&&prefix==5;dtb+=mdt&&prefix==9;
  for(unsigned j=0;j<i;j++)if(!memcmp(e,p+64+64*j,16))return;
  if((off&15)||off<end||off>bytes||!size||size>bytes-off)return;
  end=off+size;
 }
 if(main!=1||dtb!=1)return;
 r->code=3;uint8_t actual[32];digest(p,bytes,actual);if(memcmp(actual,expected,32))return;
 digest(p+64,bytes-64,actual);if(memcmp(actual,p+32,32))return;
 r->code=4;
 for(unsigned i=0;i<count;i++){
  const uint8_t *e=p+64+64*i;uint64_t off=af_u64(e+16),size=af_u64(e+24);
  digest(p+off,(size_t)size,actual);if(memcmp(actual,e+32,32))return;
  r->verified++;
 }
 r->files=count;r->bytes=bytes;r->code=0;
}
#endif
