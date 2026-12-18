// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "power/AdspSmemRead.h"
#include "power/ChargerRead.h"
static uint8_t memory[0x8000];static unsigned checks,calls,fail_at,race_at,race_count;
static void put32(unsigned at,uint32_t v){for(unsigned i=0;i<4;i++)memory[at+i]=(uint8_t)(v>>(i*8));}
static void put16(unsigned at,unsigned v){memory[at]=(uint8_t)v;memory[at+1]=(uint8_t)(v>>8);}
static int reader(void *ctx,uint32_t at,void *out,uint32_t n){
 (void)ctx;assert(at<=sizeof(memory)&&n<=sizeof(memory)-at);calls++;if(fail_at&&calls==fail_at)return 0;
 memcpy(out,memory+at,n);if(at==race_at&&++race_count==2)((uint8_t *)out)[0]^=1;return 1;
}
static struct ag_result run(void){struct ag_result r;struct ag_io io={NULL,reader,sizeof(memory),0};calls=race_count=0;ag_probe(&io,&r);assert(io.used<=32768);checks++;return r;}
static unsigned add(unsigned at,unsigned id,unsigned n){put16(at,0xa5a5);put16(at+2,id);put32(at+4,n);return at+16+n;}
static void fixture(void){
 memset(memory,0,sizeof(memory));fail_at=0;race_at=UINT32_MAX;
 memcpy(memory+0x7000,"$TOC",4);put32(0x7004,1);put32(0x7008,1);
 put32(0x7020,0x1000);put32(0x7024,0x4000);put16(0x702c,0);put16(0x702e,2);put32(0x7030,64);
 memcpy(memory+0x1000,"$PRT",4);put16(0x1004,0);put16(0x1006,2);put32(0x1008,0x4000);put32(0x1010,0x4000);
 unsigned at=0x1020;at=add(at,429,344);at=add(at,443,344);at=add(at,478,32);at=add(at,479,1024);at=add(at,480,1024);put32(0x100c,at-0x1000);
 unsigned p=0x1030;
 for(unsigned i=0;i<2;i++,p+=360){put32(p,0x504d5324);put32(p+4,1|(1u<<8));put16(p+8,i?2:0);put16(p+10,i?0:2);put16(p+12,16);put16(p+14,1);memcpy(memory+p+20,i?"slave-kernel":"master-kernel",i?13:14);put32(p+36,i?3:0);}
}
static void expect(unsigned code){struct ag_result r=run();assert(r.code==code);if(code)assert(!r.mask&&!r.queue_valid);}
int main(void){
 fixture();struct ag_result r=run();assert(r.code==AG_OK&&r.mask==31&&r.queue_valid&&r.entries==5);assert(r.smp[0].valid&&r.smp[1].valid&&r.smp[1].kernel_value==3);
 unsigned all_calls=calls;for(unsigned i=1;i<=all_calls;i++){fixture();fail_at=i;r=run();assert(r.code==AG_READ_FAILED||r.code==AG_OK);if(i<=11)assert(r.code==AG_READ_FAILED);}
 fixture();memory[0x7000]=0;expect(AG_NO_TOC);
 fixture();put32(0x7004,2);expect(AG_NO_TOC);
 fixture();put32(0x7008,65);expect(AG_MALFORMED);
 fixture();put16(0x702e,3);expect(AG_NO_PARTITION);
 fixture();put32(0x7020,0xfffffff8);expect(AG_MALFORMED);
 fixture();put32(0x7024,UINT32_MAX);expect(AG_MALFORMED);
 fixture();put32(0x7030,63);expect(AG_MALFORMED);
 fixture();put32(0x7030,8192);expect(AG_MALFORMED);
 fixture();memory[0x1000]=0;expect(AG_MALFORMED);
 fixture();put16(0x1006,3);expect(AG_MALFORMED);
 fixture();put32(0x1008,0x4001);expect(AG_MALFORMED);
 fixture();put32(0x100c,24);expect(AG_MALFORMED);
 fixture();put32(0x1010,0x4001);expect(AG_MALFORMED);
 fixture();put32(0x100c,0x4008);expect(AG_MALFORMED);
 fixture();put16(0x1020,0);expect(AG_MALFORMED);
 fixture();put32(0x1024,0);expect(AG_MALFORMED);
 fixture();put32(0x1024,UINT32_MAX);expect(AG_MALFORMED);
 fixture();put16(0x1028,344);expect(AG_MALFORMED);
 fixture();put16(0x102a,0xfff8);expect(AG_MALFORMED);
 fixture();put16(0x118a,429);expect(AG_DUPLICATE);
 fixture();race_at=0x1000;expect(AG_UNSTABLE);
 fixture();race_at=0x7000;expect(AG_UNSTABLE);
 fixture();race_at=0x7020;expect(AG_UNSTABLE);
 fixture();race_at=0x1030;r=run();assert(r.code==AG_OK&&!r.smp[0].valid);
 fixture();memory[0x1034]=2;r=run();assert(r.code==AG_OK&&!r.smp[0].valid);
 fixture();put16(0x103e,17);r=run();assert(!r.smp[0].valid);
 fixture();put32(0x1300,1);r=run();assert(r.code==AG_OK&&!r.queue_valid);
 fixture();put32(0x1300,1024);r=run();assert(!r.queue_valid);
 // Cached layout, duplicate and malformed descending records.
 fixture();put32(0x1010,0x3bc0);put16(0x4fc0,0xa5a5);put16(0x4fc2,500);put32(0x4fc4,1024);r=run();assert(r.code==AG_OK&&r.entries==6);
 put16(0x4fc2,429);expect(AG_DUPLICATE);put16(0x4fc2,500);put32(0x4fc4,0x4000);expect(AG_MALFORMED);
 // Deterministic malformed metadata corpus: checked callback and sanitizers enforce every bound.
 uint32_t seed=0x12345678;
 for(unsigned i=0;i<20000;i++){fixture();seed=seed*1664525+1013904223;unsigned regions[]={0x7000,0x7020,0x1000,0x1020,0x1188,0x12f0};unsigned p=regions[seed%6]+((seed>>8)%16);memory[p]^=(uint8_t)((seed>>16)|1);(void)run();}
 // Only two GET messages can be built. Exact reply identity and bounds are mandatory.
 uint8_t msg[24],copy[24];uint32_t value;
 for(unsigned prop=0;prop<2;prop++){
  assert(ac_request(prop,msg,sizeof(msg)));assert(ac_get(msg+8)==(prop?0x32u:0x30u));memcpy(copy,msg,24);
  for(unsigned v=0;v<6;v++){ac_put(msg+16,v);value=99;int ok=ac_response(prop,msg,24,&value);assert(ok==(v<=(prop?1u:4u)));assert(value==(ok?v:99));checks++;}
  memcpy(msg,copy,24);
  for(unsigned off=0;off<24;off++){memcpy(msg,copy,24);msg[off]^=0x80;value=99;assert(!ac_response(prop,msg,24,&value)&&value==99);checks++;}
  for(unsigned n=0;n<24;n++){assert(!ac_request(prop,msg,n));assert(!ac_response(prop,msg,n,&value));checks++;}
 }
 assert(!ac_request(2,msg,24));assert(!ac_request(0,NULL,24));assert(!ac_response(2,msg,24,&value));assert(!ac_response(0,NULL,24,&value));assert(!ac_response(0,msg,24,NULL));assert(!ac_response(0,msg,25,&value));
 printf("%u SMEM bounds/mutation/cached-layout and charger GET-only validation checks PASS; 20000 malformed fixtures; ASan/UBSan required\n",checks);return 0;
}
