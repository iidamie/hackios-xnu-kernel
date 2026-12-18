/* SPDX-License-Identifier: MIT */
#include "SmmuContextMemory.h"
#include "GmuStage.h"
#include "GmuLiveMemory.h"
#include "HfiProtocol.h"
#include "CpMemoryService.h"
static NativeAdrenoMemory a6ct_tables[2],a6ct_data[2];
static unsigned a6ct_held[2],a6ct_published[2];
static const Ace6GmuImage *a6ct_gmu_profile;
static Ace6GmuLiveMemory a6ct_live;
static unsigned a6ct_protocol;
extern "C" int hakios_ace6_gpu_hfi_memory_enable(void){if(hakios_ace6_gpu_smmu_memory_active())return -1;a6ct_protocol=1;return 0;}
extern "C" const Ace6GmuLiveMemory *hakios_ace6_gpu_gmu_memory_live(void){return &a6ct_live;}
extern "C" int hakios_ace6_gpu_gmu_memory_boot(unsigned op)
{
 const Ace6GmuImage *g=a6ct_gmu_profile;auto &d=a6ct_data[1];
 if(!g||!d.backed()||a6ct_held[1]!=3||!a6ct_published[1])return -1;
 auto *p=static_cast<uint8_t *>(d.mapping());if(!p||d.bytes()!=g->data_bytes)return -1;
 if(op==1){if(a6ct_live.armed)return -1;
  if(a6ct_protocol){uint32_t at=0;if(!d.writeCombined()||!Ace6GmuOffset(g,0x60008000,16384,&at)||hakios_ace6_gpu_hfi_initialize(p+at,g->hfi))return -1;}
  else if(Ace6GmuHfiInitialize(g,p,(uint32_t)d.bytes()))return -1;
  for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];a6ct_live.before[n]=Ace6GmuMemoryCrc(p+r->offset,r->bytes);}
  a6ct_live.armed=1;return d.publishForDevice(0,d.bytes(),false)?-1:0;
 }
 /* Called only with CM3 reset, GBIF arbiter halt acknowledged, idle TCSs,
  * completed RSCC sleep and GX power-off proof while all backing is pinned. */
 if(op==2){if(!a6ct_live.armed||a6ct_live.quiesced||d.acquireDeviceWrites(0,d.bytes())||
   Ace6GmuPaddingCheck(g,p,(uint32_t)d.bytes(),&a6ct_live.padding_checked))return -1;
  for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];a6ct_live.after[n]=Ace6GmuMemoryCrc(p+r->offset,r->bytes);if(a6ct_live.after[n]!=a6ct_live.before[n])a6ct_live.changed|=1u<<n;}
  a6ct_live.quiesced=1;if(a6ct_protocol)hakios_ace6_gpu_hfi_stop();return 0;
 }return -1;
}
extern "C" const Ace6GmuImage *hakios_ace6_gpu_gmu_memory_profile(void){return a6ct_gmu_profile;}
extern "C" int hakios_ace6_gpu_gmu_memory_enable(void)
{
 const Ace6GmuImage *g=nullptr;if(hakios_ace6_gpu_smmu_memory_active()||hakios_ace6_gpu_gmu_image(&g)||!Ace6GmuImageValid(g))return -1;a6ct_gmu_profile=g;return 0;
}
static uint8_t a6ct_pattern(unsigned n,unsigned at){return (uint8_t)(0x82u+17*n+at*13u+(at>>8));}
extern "C" unsigned hakios_ace6_gpu_smmu_memory_active(void)
{return hakios_ace6_gpu_cp_memory_active()+(unsigned)a6ct_tables[0].backed()+(unsigned)a6ct_tables[1].backed()+(unsigned)a6ct_data[0].backed()+(unsigned)a6ct_data[1].backed();}
extern "C" int hakios_ace6_gpu_smmu_memory_prepare(unsigned n,unsigned bits,Ace6SmmuBacking *out)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_prepare(out,bits);
 if(n>1||!out||PAGE_SIZE!=16384||a6ct_tables[n].backed()||a6ct_data[n].backed())return -1;
 auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 const Ace6GmuImage *g=n?a6ct_gmu_profile:nullptr;const uint32_t tb=g?g->table_bytes:16384,db=g?g->data_bytes:16384;
 IOReturn rc=t.allocate(tb,bits,true,tb);if(rc)return -1;
 rc=d.allocate(db,bits,true,db);
 if(rc){(void)t.release();return -1;}
 if(!t.mapping()||!d.mapping()||t.spanCount()!=1||d.spanCount()!=1||t.backingBytes()!=tb||d.backingBytes()!=db||
    t.spans()[0].bytes!=tb||d.spans()[0].bytes!=db||((t.spans()[0].physical|d.spans()[0].physical)&16383)){
  (void)d.release();(void)t.release();return -1;
 }
 auto *p=static_cast<uint8_t *>(d.mapping());
 if(g){uint32_t copied=0;if(Ace6GmuFillDdr(g,p,db,&copied)){(void)d.release();(void)t.release();return -1;}}
 else for(unsigned at=0;at<db;++at)p[at]=a6ct_pattern(n,at);
 if(g&&a6ct_protocol&&d.makeWriteCombined()){(void)d.release();(void)t.release();return -1;}
 *out={reinterpret_cast<uintptr_t>(t.mapping()),reinterpret_cast<uintptr_t>(d.mapping()),t.spans()[0].physical,d.spans()[0].physical,tb,db};return 0;
}
extern "C" int hakios_ace6_gpu_smmu_memory_publish(unsigned n)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_publish();
 if(n>1||a6ct_held[n]||!a6ct_tables[n].backed()||!a6ct_data[n].backed())return -1;
 auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 if(t.publishForDevice(0,t.bytes(),false)||d.publishForDevice(0,d.bytes(),false))return -1;
 if(t.holdForDevice())return -1;a6ct_held[n]=1;
 if(d.holdForDevice())return -1;a6ct_held[n]|=2;a6ct_published[n]=1;return 0;
}
extern "C" int hakios_ace6_gpu_smmu_memory_release(unsigned n)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_release(!a6ct_live.armed||a6ct_live.quiesced);
 if(n>1)return -1;auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 if(d.backed()){
  if(a6ct_published[n]&&d.acquireDeviceWrites(0,d.bytes()))return -1;
  const auto *p=static_cast<const uint8_t *>(d.mapping());
  if(n&&a6ct_gmu_profile){uint32_t checked=0;
   if(a6ct_live.armed){if(!a6ct_live.quiesced||Ace6GmuPaddingCheck(a6ct_gmu_profile,p,(uint32_t)d.bytes(),&checked))return -1;}
   else if(Ace6GmuCheckDdr(a6ct_gmu_profile,p,(uint32_t)d.bytes(),&checked))return -1;
  }
  else for(unsigned at=0;at<d.bytes();++at)if(p[at]!=a6ct_pattern(n,at))return -1;
 }
 if((a6ct_held[n]&2)&&d.retireAfterQuiescence())return -1;a6ct_held[n]&=~2u;
 if((a6ct_held[n]&1)&&t.retireAfterQuiescence())return -1;a6ct_held[n]&=~1u;
 if(d.release()||t.release())return -1;a6ct_published[n]=0;return 0;
}
