/* SPDX-License-Identifier: MIT */
#include "SmmuContextLease.h"
#include "CpBufferLayout.h"
static int translated(const uint64_t *cpu,uint64_t table_pa,uint64_t iova){
 uint64_t pa=table_pa;
 for(unsigned level=0;level<3;++level){
  if(pa<table_pa||pa-table_pa>=16384||((pa-table_pa)&4095))return -1;
  uint64_t pte=cpu[(pa-table_pa)/8+((iova>>(30-9*level))&511)];
  if(!(pte&1))return 0;if((pte&3)!=3)return -1;
  if(level==2)return 1;pa=pte&UINT64_C(0x0000fffffffff000);
 }return -1;
}
int ace6_test_cp_tables(uint64_t *tables,uint64_t table_pa,uint64_t data_pa){
 Ace6SmmuContextBank b={0};b.backing=(Ace6SmmuBacking){(uintptr_t)tables,1,table_pa,data_pa,16384,0x38000};b.range_count=6;
 b.config=(ArmSmmu4KConfig){39,36,table_pa,0x38000/4096};
 for(unsigned n=0;n<6;++n){const Ace6CpRange *r=&Ace6CpRanges[n];b.range[n]=(ArmSmmu4KRange){r->iova,data_pa+r->offset,r->bytes,r->permissions,0,2};}
 if(ArmSmmu4KBuild(&b.config,b.range,6,tables,4,&b.tables)||!Ace6ContextWalk(&b)||b.tables.table_pages!=4||b.tables.leaf_pages!=46||b.walked!=46)return 0;
 const uint64_t holes[]={0,0xff000,0x11c000,0x17f000,0x187000,0x208000,0x303000,0x4000000};
 for(unsigned n=0;n<sizeof holes/sizeof holes[0];++n)if(translated(tables,table_pa,holes[n])!=0)return 0;
 return 1;
}
