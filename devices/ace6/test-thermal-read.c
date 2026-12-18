// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power/ThermalLayout.h"
#include "power/ThermalRead.h"
struct model {unsigned reads,mode;};
static uint32_t read_reg(void *ctx,uint64_t address){
 struct model *m=ctx;m->reads++;
 for(unsigned b=0;b<4;b++){
  if(address==at_layout[b].srot)return m->mode==3&&b==2?0x10000000:0x20010000;
  if(address==at_layout[b].srot+4)return m->mode==4&&b==1?0:1;
  if(address==at_layout[b].tm+0xe4)return 1;
  if(address>=at_layout[b].tm+0xa0&&address<at_layout[b].tm+0xa0+4*at_layout[b].count&&!(address&3)){
   unsigned n=(unsigned)((address-at_layout[b].tm-0xa0)/4);
   if(m->mode==2)return 0;
   if(m->mode==1&&b==0&&n==1)return 0;
   if(m->mode==5&&b==0&&n==0)return UINT32_MAX;
   return (1U<<21)|(400+b*100+n);
  }
 }
 assert(!"TSENS attempted an unallowlisted register read");return UINT32_MAX;
}
static uint32_t encoded(int t){return (1U<<21)|((unsigned)t&0xfff);}
int main(void){unsigned cases=0;
#define CHECK(c) do{assert(c);cases++;}while(0)
 int32_t mc=0;
 const int values[]={-400,-1,0,1,633,1600,2040};
 for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);i++)CHECK(at_decode(encoded(values[i]),&mc)&&mc==values[i]*100);
 const uint32_t bad[]={UINT32_MAX,0,633,encoded(-401),encoded(2041)};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){mc=12345;CHECK(!at_decode(bad[i],&mc)&&mc==12345);}
 CHECK(at_decode(encoded(500)|(0x1fU<<16),&mc)&&mc==50000);CHECK(!at_decode(encoded(500),NULL));
 struct model m={0};struct at_io io={&m,read_reg};struct at_snapshot s;
 at_scan(&io,&s);CHECK(s.valid==47&&s.block_mask==15&&s.maximum==70800&&m.reads==59);
 CHECK(s.hottest<AT_SENSOR_COUNT&&at_sensors[s.hottest].block==3&&at_sensors[s.hottest].sensor==8);
 for(unsigned b=0;b<4;b++)CHECK(s.blocks[b].valid_mask==((1U<<at_layout[b].count)-1)&&s.blocks[b].errors==0);
 for(unsigned i=0;i<AT_SENSOR_COUNT;i++)CHECK(at_sensors[i].block<4&&at_sensors[i].sensor<at_layout[at_sensors[i].block].count&&strlen(at_sensors[i].name)<24);
 m=(struct model){.mode=1};at_scan(&io,&s);CHECK(s.valid==46&&!(s.blocks[0].valid_mask&2)&&s.blocks[0].errors==1&&m.reads==61);
 m=(struct model){.mode=2};at_scan(&io,&s);CHECK(s.valid==0&&s.block_mask==0&&s.maximum==INT32_MIN&&s.hottest==UINT32_MAX&&m.reads==153);
 m=(struct model){.mode=3};at_scan(&io,&s);CHECK(s.valid==31&&s.blocks[2].valid_mask==0&&m.reads==42);
 m=(struct model){.mode=4};at_scan(&io,&s);CHECK(s.valid==40&&s.blocks[1].valid_mask==0&&m.reads==51);
 m=(struct model){.mode=5};at_scan(&io,&s);CHECK(s.valid==46&&s.blocks[0].errors==1);
 printf("TSENS read-only: %u layout/sign/validity/register-bound/retry/freshness cases PASS.\n",cases);return 0;
}
