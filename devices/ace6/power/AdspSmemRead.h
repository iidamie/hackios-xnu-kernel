// SPDX-License-Identifier: MIT
// Bounded observation of the APPS/ADSP SMEM partition. No write/allocate/doorbell API.
#ifndef ACE6_ADSP_SMEM_READ_H
#define ACE6_ADSP_SMEM_READ_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum { AG_OK,AG_NO_TOC,AG_NO_PARTITION,AG_MALFORMED,AG_READ_FAILED,AG_UNSTABLE,AG_BUDGET,AG_DUPLICATE };
struct ag_io {void *ctx;int (*read)(void *,uint32_t,void *,uint32_t);uint32_t size,used;};
struct ag_item {uint32_t offset,size;};
struct ag_smp {uint32_t valid,version,features,entries,flags,kernel_present,kernel_value;};
struct ag_result {uint32_t code,partition,size,uncached,cached,cacheline,entries,mask,reads;
 struct ag_item item[5];struct ag_smp smp[2];uint32_t queue_valid,queue[4];};
static uint32_t ag_u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint32_t ag_u16(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8;}
static int ag_read(struct ag_io *io,uint32_t at,void *to,uint32_t n){
 if(at>io->size||n>io->size-at)return AG_MALFORMED;
 if(io->used>32768||n>32768-io->used)return AG_BUDGET;
 io->used+=n;return io->read(io->ctx,at,to,n)?AG_OK:AG_READ_FAILED;
}
static int ag_save(struct ag_result *r,uint32_t id,uint32_t at,uint32_t size){
 static const uint32_t ids[5]={429,443,478,479,480};
 for(unsigned i=0;i<5;i++)if(id==ids[i]){if(r->mask&(1u<<i))return AG_DUPLICATE;r->mask|=1u<<i;r->item[i].offset=at;r->item[i].size=size;}
 return AG_OK;
}
static void ag_smp_read(struct ag_io *io,const struct ag_item *item,unsigned ours,struct ag_smp *s){
 uint8_t data[340],again[340];uint32_t local=ours?0:2,remote=ours?2:0;
 if(item->size<20)return;
 if(ag_read(io,item->offset,data,20))return;
 uint32_t total=ag_u16(data+12),valid=ag_u16(data+14);
 if(ag_u32(data)!=0x504d5324||data[4]!=1||ag_u16(data+8)!=local||ag_u16(data+10)!=remote||total!=16||valid>total||20+20*valid>item->size)return;
 uint32_t n=20+20*valid;
 if(ag_read(io,item->offset,again,n)||memcmp(data,again,20))return;
 memcpy(data,again,n);
 if(ag_read(io,item->offset,again,n)||memcmp(data,again,n))return;
 s->valid=1;s->version=data[4];s->features=ag_u32(data+4)>>8;s->entries=valid;s->flags=ag_u32(data+16);
 const char *name=ours?"master-kernel":"slave-kernel";size_t len=strlen(name);
 for(uint32_t i=0;i<valid;i++)if(!memcmp(data+20+i*20,name,len+1)){s->kernel_present=1;s->kernel_value=ag_u32(data+36+i*20);}
}
static int ag_scan(struct ag_io *io,struct ag_result *r){
 uint8_t toc[32],entry[48],hdr[32],again[48],selected[48];uint32_t selected_at=0;int e;
 if(io->size<4096)return AG_MALFORMED;
 uint32_t table=io->size-4096;
 if((e=ag_read(io,table,toc,32)))return e;
 if(memcmp(toc,"$TOC",4)||ag_u32(toc+4)!=1)return AG_NO_TOC;
 uint32_t count=ag_u32(toc+8);if(count>64||32+48*count>4096)return AG_MALFORMED;
 for(uint32_t i=0;i<count;i++){
  if((e=ag_read(io,table+32+48*i,entry,48)))return e;
  uint32_t h0=ag_u16(entry+12),h1=ag_u16(entry+14);
  if(!((h0==0&&h1==2)||(h0==2&&h1==0)))continue;
  if(r->partition)return AG_DUPLICATE;
  r->partition=ag_u32(entry);r->size=ag_u32(entry+4);r->cacheline=ag_u32(entry+16);
  memcpy(selected,entry,48);selected_at=table+32+48*i;
 }
 if(!r->partition)return AG_NO_PARTITION;
 if((r->partition&7)||r->partition>=table||r->size<32||r->size>table-r->partition||r->cacheline<16||r->cacheline>4096||(r->cacheline&(r->cacheline-1)))return AG_MALFORMED;
 if((e=ag_read(io,r->partition,hdr,32)))return e;
 if(memcmp(hdr,"$PRT",4)||ag_u32(hdr+8)!=r->size||!((ag_u16(hdr+4)==0&&ag_u16(hdr+6)==2)||(ag_u16(hdr+4)==2&&ag_u16(hdr+6)==0)))return AG_MALFORMED;
 r->uncached=ag_u32(hdr+12);r->cached=ag_u32(hdr+16);
 if(r->uncached<32||r->uncached>r->cached||r->cached>r->size||(r->uncached&7)||(r->cached&(r->cacheline-1)))return AG_MALFORMED;
 uint32_t at=32;
 while(at<r->uncached){
  if(++r->entries>512)return AG_BUDGET;
  if(r->uncached-at<16)return AG_MALFORMED;
  if((e=ag_read(io,r->partition+at,entry,16)))return e;
  uint32_t size=ag_u32(entry+4),pad=ag_u16(entry+8),header=ag_u16(entry+10);
  if(ag_u16(entry)!=0xa5a5||!size||(size&7)||(header&7)||pad>=size||header>r->uncached-at-16||size>r->uncached-at-16-header)return AG_MALFORMED;
  if((e=ag_save(r,ag_u16(entry+2),r->partition+at+16+header,size-pad)))return e;
  at+=16+header+size;
 }
 // Cached records descend from the partition end: padded header, preceded by data.
 at=r->size;
 while(at>r->cached){
  if(++r->entries>512)return AG_BUDGET;
  if(at-r->cached<r->cacheline)return AG_MALFORMED;
  uint32_t h=at-r->cacheline;
  if((e=ag_read(io,r->partition+h,entry,16)))return e;
  uint32_t size=ag_u32(entry+4),pad=ag_u16(entry+8);
  if(ag_u16(entry)!=0xa5a5||!size||(size&(r->cacheline-1))||pad>=size||size>h-r->cached)return AG_MALFORMED;
  if((e=ag_save(r,ag_u16(entry+2),r->partition+h-size,size-pad)))return e;
  at=h-size;
 }
 if((e=ag_read(io,r->partition,again,32)))return e;
 if(memcmp(hdr,again,32))return AG_UNSTABLE;
 if((e=ag_read(io,table,again,32)))return e;
 if(memcmp(toc,again,32))return AG_UNSTABLE;
 if((e=ag_read(io,selected_at,again,48)))return e;
 if(memcmp(selected,again,48))return AG_UNSTABLE;
 for(unsigned i=0;i<2;i++)if(r->mask&(1u<<i))ag_smp_read(io,&r->item[i],i==0,&r->smp[i]);
 if((r->mask&28)==28&&r->item[2].size==32&&r->item[3].size>=1024&&r->item[4].size>=1024&&!(r->item[3].size&7)&&!(r->item[4].size&7)){
  uint8_t q[16],q2[16];
  if(!ag_read(io,r->item[2].offset,q,16)&&!ag_read(io,r->item[2].offset,q2,16)&&!memcmp(q,q2,16)){
   r->queue_valid=1;for(unsigned i=0;i<4;i++){r->queue[i]=ag_u32(q+4*i);if((r->queue[i]&7)||r->queue[i]>=r->item[i<2?3:4].size)r->queue_valid=0;}
  }
 }
 return AG_OK;
}
static void ag_probe(struct ag_io *io,struct ag_result *r){memset(r,0,sizeof(*r));io->used=0;r->code=ag_scan(io,r);r->reads=io->used;if(r->code){r->mask=0;r->queue_valid=0;memset(r->item,0,sizeof(r->item));memset(r->smp,0,sizeof(r->smp));}}
#endif
