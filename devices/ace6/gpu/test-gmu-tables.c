/* SPDX-License-Identifier: MIT */
#include "GmuStage.h"
#include "SmmuContextLease.h"
int ace6_test_gmu_tables(const Ace6GmuImage *g,const Ace6SmmuBacking *b)
{
 Ace6SmmuContextBank bank={0};bank.backing=*b;bank.range_count=g->regions;bank.config=(ArmSmmu4KConfig){39,36,b->table_physical,b->data_bytes/4096};
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];bank.range[n]=(ArmSmmu4KRange){r->iova,b->data_physical+r->offset,r->bytes,r->permissions,0,2};}
 return !ArmSmmu4KBuild(&bank.config,bank.range,bank.range_count,(uint64_t *)b->tables,16,&bank.tables)&&Ace6ContextWalk(&bank)&&
  bank.tables.table_pages==6&&bank.tables.leaf_pages==130&&bank.walked==130;
}
