#include "HfiProtocol.h"
#include "XnuHfiProtocol.cpp.inc"
#include "GmuLiveMemory.h"
#include "A830GmuFirmware.h"
#include "NativeAdrenoFirmware.h"
#include "gmu-image.inc"
#include "XnuGmuImage.cpp.inc"
#include "XnuSmmuContextMemory.cpp.inc"
extern "C" int hakios_ace6_gpu_hfi_tables_prepare(void){return 0;}
static A830VoteTables bridgeTables;
extern "C" const void *hakios_ace6_gpu_hfi_tables(void){return &bridgeTables;}
static unsigned bridge_op,bridge_fail;
static bool bridgeTick(){return ++bridge_op==bridge_fail;}
static int bridgeRead(void *,uint32_t at,uint32_t *v)
{CHECK(a6h_report.locks==1);if(bridgeTick())return -1;lockState.held=true;*v=ioRead(nullptr,(at-0x3d00000)/4);return 0;}
static int bridgeWrite(void *,uint32_t at,uint32_t v)
{CHECK(a6h_report.locks==1);if(bridgeTick())return -1;lockState.held=true;ioWrite(nullptr,(at-0x3d00000)/4,v);return 0;}
static int bridgeSleep(void *,uint32_t us)
{if(bridgeTick())return -1;ioSleep(nullptr,us);return 0;}
static uint64_t bridgeNow(void *){return fw.now;}
static const Ace6HfiOps bridgeOps={nullptr,bridgeRead,bridgeWrite,bridgeNow,bridgeSleep};
static unsigned bridgeCase(unsigned mode,unsigned fail,bool vote=false)
{
 fixture={};attributes.clear();attr_calls=0;freshFirmware();adreno830_profile_value=A830ProfileAnnibale;
 a6hfi=A830Hfi{};a6h_report={};a6ct_live={};bridge_op=0;bridge_fail=fail;bridgeTables=annibaleTables;
 if(vote)CHECK(!hakios_ace6_gpu_hfi_initial_vote_enable());
 CHECK(hakios_ace6_gpu_hfi_can_return());CHECK(!hakios_ace6_gpu_hfi_bind(&bridgeOps));
 CHECK(hakios_ace6_gpu_hfi_initial_vote_enable()!=0);
 CHECK(!hakios_ace6_gpu_hfi_can_return()&&!hakios_ace6_gpu_hfi_prepare_return());
 CHECK(!hakios_ace6_gpu_gmu_memory_enable()&&!hakios_ace6_gpu_hfi_memory_enable());
 Ace6SmmuBacking b{};CHECK(!hakios_ace6_gpu_smmu_memory_prepare(1,36,&b));
 CHECK(a6ct_data[1].writeCombined()&&attr_calls==0x84000/16384&&!a6ct_held[1]);
 CHECK(!hakios_ace6_gpu_smmu_memory_publish(1));
 CHECK(!hakios_ace6_gpu_gmu_memory_boot(1));
 shm=reinterpret_cast<volatile uint32_t *>(b.data+0x7e000);
 CHECK(shm[1]==168&&shm[2]==6&&shm[3]==12&&shm[4]==3&&shm[5]==3);
 CHECK(hakios_ace6_gpu_smmu_memory_release(1)!=0&&a6ct_data[1].backed());
 if(mode==1)fw.scripts[A830_HFI_H2F_TABLE].drop=true;
 if(mode==2){fw.scripts[A830_HFI_H2F_TABLE].staleFirst=true;fw.scripts[A830_HFI_H2F_TABLE].drop=true;}
 if(mode==3)fw.scripts[A830_HFI_H2F_FEATURE_CTRL].status=7;
 if(mode==4)fw.ackDwords[A830_HFI_H2F_FEATURE_CTRL]=3;
 if(mode==5)fw.scripts[A830_HFI_H2F_FEATURE_CTRL].value=1;
 if(mode==6)fw.scripts[A830_HFI_H2F_TABLE].staleFirst=true;
 if(mode==7)fw.scripts[A830_HFI_H2F_GX_BW_PERF_VOTE].status=7;
 if(mode==8)fw.scripts[A830_HFI_H2F_GX_BW_PERF_VOTE].drop=true;
 if(mode==9){fw.scripts[A830_HFI_H2F_GX_BW_PERF_VOTE].staleFirst=true;fw.scripts[A830_HFI_H2F_GX_BW_PERF_VOTE].drop=true;}
 if(mode==10)fw.ackDwords[A830_HFI_H2F_GX_BW_PERF_VOTE]=2;
 if(mode==11)fw.scripts[A830_HFI_H2F_GX_BW_PERF_VOTE].staleFirst=true;
 if(mode==20)bridgeTables.initial=0;
 if(mode==21)bridgeTables.initial=UINT8_MAX;
 if(mode==22)bridgeTables.gx_count=1;
 if(mode==23)bridgeTables.gx_count=A830VotesMaxGx+1;
 if(mode==24)bridgeTables.levels=0;
 if(mode==25)bridgeTables.levels=Adreno830LevelMax+1;
 if(mode==26)bridgeTables.ddr_levels=1;
 if(mode==27)bridgeTables.ddr_levels=A830VotesMaxDdr+1;
 if(mode==28)bridgeTables.gx[1].khz=0;
 if(mode==29)bridgeTables.level[0].khz++;
 if(mode==30)bridgeTables.level[0].bus=0;
 if(mode==31)bridgeTables.level[0].bus=bridgeTables.ddr_levels;
 const int rc=hakios_ace6_gpu_hfi_run();const auto *r=hakios_ace6_gpu_hfi_report();
 const unsigned count=bridge_op;
 if(rc&&!fail&&(mode==0||mode==6))std::fprintf(stderr,"mode=%u rc=%d phase=%u sent=%u acks=%u step=%u reason=%u hdr=%x value=%x expected=%x io=%u ops=%u received=%lu\n",mode,rc,r->phase,r->sent,r->acks,r->step,r->reason,r->hdr,r->value,r->expected,r->io_failed,count,(unsigned long)fw.received.size());
 if((mode==0||mode==6||mode==11)&&!fail){CHECK(!rc&&r->phase==3&&r->sent==(vote?6u:5u)&&r->acks==(vote?6u:5u)&&!r->locks&&!r->io_failed);
  for(unsigned n:{1u,2u,5u,6u,8u})CHECK(r->status[n]==0);
  for(unsigned n:{0u,3u,4u,7u})CHECK(r->status[n]==A830HfiStatusNone);
  CHECK(r->status[9]==(vote?0:A830HfiStatusNone));
  CHECK(fw.received.size()==(vote?6u:5u)&&fw.versionReads==0&&fw.paddingErrors==0&&fw.sizeErrors==0);
  CHECK(r->votes==(vote?1u:0u));
  if(vote){CHECK(r->vote_enabled&&r->vote_level==1&&r->vote_bus==2&&r->vote_khz==160000);
   CHECK(r->vote_header==0x0060041e&&r->gx_vote==annibaleTables.gx[1].vote&&r->dep_vote==annibaleTables.gx[1].dep);
   CHECK(fw.received[5]==Words({0x0060041e,1,1,2}));}
 }else{CHECK(rc&&r->phase==4&&!r->locks);if(fail)CHECK(r->io_failed);}
 if(mode>=20)CHECK(!count&&fw.received.empty()&&!r->sent&&r->rc==(uint32_t)kIOReturnBadArgument);
 CHECK(!hakios_ace6_gpu_hfi_can_return()&&!hakios_ace6_gpu_hfi_prepare_return());
 CHECK(hakios_ace6_gpu_smmu_memory_release(1)!=0);
 /* Model quiescence supplied here; the actual boot engine proves all hardware
  * gates before making this call (separately fault-tested in C). */
 CHECK(!hakios_ace6_gpu_gmu_memory_boot(2));
 CHECK(hakios_ace6_gpu_hfi_can_return()&&hakios_ace6_gpu_hfi_prepare_return());
 CHECK(!hakios_ace6_gpu_smmu_memory_release(1)&&!hakios_ace6_gpu_smmu_memory_active());
 for(const auto &x:attributes)CHECK(!x.second);no_live();return count;
}
int main()
{
 policy();makeTables();const unsigned count=bridgeCase(0,0);
 for(unsigned n=1;n<=count;++n)bridgeCase(0,n);
 for(unsigned n=1;n<=6;++n)bridgeCase(n,0);
 const unsigned votes=bridgeCase(0,0,true);
 for(unsigned n=1;n<=votes;++n)bridgeCase(0,n,true);
 for(unsigned n=1;n<=11;++n)bridgeCase(n,0,true);
 for(unsigned n=20;n<=31;++n)bridgeCase(n,0,true);
 std::printf("PASS: actual pinned HFI bridge and native16 WC queues; legacy five ACKs %u I/O faults; six ACKs %u I/O faults; board M9 header=0060041e payload=1,1,2 khz=160000 gx-vote=%x dep-vote=%x; 12 malformed table controls before I/O; M9 timeout, stale-only, error, short ACK and stale recovery; return closure and WB restoration\n",count,votes,annibaleTables.gx[1].vote,annibaleTables.gx[1].dep);
 return 0;
}
