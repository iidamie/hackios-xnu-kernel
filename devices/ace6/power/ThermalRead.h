// SPDX-License-Identifier: MIT
// Pinned qcom,tsens-v2 register facts; only readonly callbacks are accepted.
#ifndef ACE6_THERMAL_READ_H
#define ACE6_THERMAL_READ_H
#include <stdint.h>
struct at_io {void *ctx;uint32_t (*read)(void *,uint64_t);};
struct at_block {uint32_t version,control,ready,valid_mask,errors,raw[16];int32_t mc[16],maximum;};
struct at_snapshot {struct at_block blocks[4];unsigned valid,block_mask,hottest;int32_t maximum;};
static int at_decode(uint32_t raw,int32_t *mc){
 if(!mc||raw==UINT32_MAX||!(raw&(1U<<21)))return 0;
 int32_t t=(int32_t)(raw&0xfff);if(t&0x800)t-=4096;
 if(t< -400||t>2040)return 0;*mc=t*100;return 1;
}
static void at_scan(struct at_io *io,struct at_snapshot *s){
 *s=(struct at_snapshot){0};s->maximum=INT32_MIN;s->hottest=UINT32_MAX;
 for(unsigned b=0;b<4;b++){
  struct at_block *v=&s->blocks[b];v->maximum=INT32_MIN;
  for(unsigned n=0;n<16;n++)v->mc[n]=INT32_MIN;
  v->version=io->read(io->ctx,at_layout[b].srot);v->control=io->read(io->ctx,at_layout[b].srot+4);
  unsigned major=v->version>>28;
  if(v->version==UINT32_MAX||v->control==UINT32_MAX||major<2||major>3||!(v->control&1)||(v->control&2)){v->errors++;continue;}
  v->ready=io->read(io->ctx,at_layout[b].tm+0xe4);
  if(v->ready==UINT32_MAX){v->errors++;continue;}
  for(unsigned n=0;n<at_layout[b].count;n++){
   int ok=0;for(unsigned retry=0;retry<3;retry++){
    v->raw[n]=io->read(io->ctx,at_layout[b].tm+0xa0+4*n);
    if(at_decode(v->raw[n],&v->mc[n])){ok=1;break;}
   }
   if(!ok){v->errors++;continue;}v->valid_mask|=1U<<n;s->valid++;
   if(v->mc[n]>v->maximum)v->maximum=v->mc[n];
  }
  if(v->valid_mask)s->block_mask|=1U<<b;
 }
 for(unsigned i=0;i<AT_SENSOR_COUNT;i++){
  const struct at_sensor_layout *l=&at_sensors[i];const struct at_block *b=&s->blocks[l->block];
  if((b->valid_mask&(1U<<l->sensor))&&b->mc[l->sensor]>s->maximum){s->maximum=b->mc[l->sensor];s->hottest=i;}
 }
}
#endif
