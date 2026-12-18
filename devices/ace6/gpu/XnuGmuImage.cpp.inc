/* SPDX-License-Identifier: MIT */
#include "GmuStage.h"
static Ace6GmuImage a6gi_image;static A830GmuBlocks a6gi_blocks;static NativeAdrenoGmuPlan a6gi_plan;
extern "C" int hakios_ace6_gpu_gmu_image(const Ace6GmuImage **out)
{
 if(!out)return -1;*out=nullptr;
 if(!a6gi_image.image){
  NativeAdrenoFirmwareView v{};
  if(NativeAdrenoFirmware::validatePinned(NativeAdrenoFirmwareGmu,ace6_fw_gmu,sizeof ace6_fw_gmu,&v)||
     A830GmuFirmware::parse(v.bytes,v.length,&a6gi_blocks)||
     NativeAdrenoGmuPlanRequests(a6gi_blocks.request,a6gi_blocks.requests,65536,&a6gi_plan)||
     a6gi_plan.count>Ace6GmuMaxRegions||a6gi_blocks.count>Ace6GmuMaxBlocks)return -1;
  Ace6GmuImage &g=a6gi_image;g.bytes=(uint32_t)v.length;g.count=a6gi_blocks.count;g.metadata=a6gi_blocks.metadata;g.data=a6gi_blocks.data;
  g.regions=a6gi_plan.count;g.table_bytes=65536;g.core=a6gi_blocks.core;g.pwr=a6gi_blocks.pwr;g.hfi=a6gi_blocks.hfi;
  uint32_t offset=0;for(unsigned n=0;n<g.regions;++n){const auto &r=a6gi_plan.region[n];g.region[n]={r.iova,r.bytes,offset,r.permissions,r.kind};offset+=r.bytes;}
  g.data_bytes=(offset+16383u)&~16383u;
  for(unsigned n=0;n<g.count;++n){const auto &b=a6gi_blocks.block[n];g.block[n]={b.addr,b.size,b.offset,b.target};}
  g.image=v.bytes;if(!Ace6GmuImageValid(&g)){g={};return -1;}
 }*out=&a6gi_image;return 0;
}
