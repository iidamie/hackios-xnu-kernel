#include "GmuStage.h"
#include "SmmuContextMemory.h"
extern "C" int ace6_test_gmu_tables(const Ace6GmuImage *,const Ace6SmmuBacking *);
#include "A830GmuFirmware.h"
#include "NativeAdrenoFirmware.h"
#include "gmu-image.inc"
#include "XnuGmuImage.cpp.inc"
#include "XnuSmmuContextMemory.cpp.inc"
static struct {uint32_t words[0x8000/4];Ace6GmuStageLease lease;unsigned op,fail,effective,idle,corrupt;} gm;
static int gm_tick(){return ++gm.op==gm.fail;}
static int gm_idle(void *){return !gm_tick()&&gm.idle;}
static int gm_read(void *,uint32_t at,uint32_t *v)
{assert(at>=0x3d6d000&&at-0x3d6d000<0x8000&&!(at&3));if(gm_tick())return -1;*v=gm.words[(at-0x3d6d000)/4]^(gm.corrupt?1u:0u);return 0;}
static int gm_write(void *,uint32_t at,uint32_t v)
{assert(Ace6GmuStageWriteAllowed(&gm.lease,at,v));int fail=gm_tick();if(fail&&!gm.effective)return -1;gm.words[(at-0x3d6d000)/4]=v;return fail?-1:0;}
static const Ace6GmuStageOps gm_ops={nullptr,gm_idle,gm_read,gm_write};
int main()
{
 policy();fixture={};attributes.clear();attr_calls=0;const Ace6GmuImage *g=nullptr;
 assert(!hakios_ace6_gpu_gmu_image(&g)&&Ace6GmuImageValid(g));
 assert(g->bytes==88896&&g->count==15&&g->regions==7&&g->data_bytes==0x84000&&g->core==0x50010019&&g->pwr==0x50000112&&g->hfi==0x20070001);
 assert(!hakios_ace6_gpu_gmu_memory_enable());Ace6SmmuBacking b[2]{};
 assert(!hakios_ace6_gpu_smmu_memory_prepare(0,36,&b[0])&&!hakios_ace6_gpu_smmu_memory_prepare(1,36,&b[1]));
 assert(b[0].data_bytes==16384&&b[1].data_bytes==0x84000&&b[1].table_bytes==65536&&hakios_ace6_gpu_smmu_memory_active()==4);
 assert(ace6_test_gmu_tables(g,&b[1]));
 assert(!hakios_ace6_gpu_smmu_memory_publish(0)&&!hakios_ace6_gpu_smmu_memory_publish(1));
 assert(a6ct_tables[1].release()==kIOReturnBusy&&a6ct_data[1].release()==kIOReturnBusy);
 auto *data=reinterpret_cast<uint8_t *>(b[1].data);gm={};gm.idle=1;
 assert(!Ace6GmuStageRun(&gm_ops,&gm.lease,g,data,b[1].data_bytes));
 assert(gm.lease.verified==139&&gm.lease.blocks==3&&gm.lease.idle_checks==5&&gm.lease.ddr_checked==0x84000&&gm.lease.core==g->core&&gm.lease.hfi==g->hfi);
 const unsigned total=gm.op;unsigned retained=0,clean=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned at=1;at<=total;++at){gm={};gm.idle=1;gm.fail=at;gm.effective=effective;
  assert(Ace6GmuStageRun(&gm_ops,&gm.lease,g,data,b[1].data_bytes)!=0);
  if(gm.lease.writes){assert(gm.lease.phase==4&&!Ace6GmuStageCanReturn(&gm.lease)&&!Ace6GmuStagePrepareReturn(&gm.lease));retained++;}
  else {assert(Ace6GmuStageCanReturn(&gm.lease));clean++;}
 }
 gm={};gm.idle=1;gm.corrupt=1;assert(Ace6GmuStageRun(&gm_ops,&gm.lease,g,data,b[1].data_bytes)!=0&&gm.lease.phase==4);
 gm={};gm.idle=1;data[17]^=1;assert(Ace6GmuStageRun(&gm_ops,&gm.lease,g,data,b[1].data_bytes)!=0&&!gm.lease.writes);data[17]^=1;
 const uint32_t pad=b[1].data_bytes-1;data[pad]=1;uint32_t checked=0;assert(Ace6GmuCheckDdr(g,data,b[1].data_bytes,&checked)!=0);data[pad]=0;
 auto bad=*g;bad.block[11].addr=0x10000;assert(!Ace6GmuImageValid(&bad));bad=*g;bad.region[1].offset=0;assert(!Ace6GmuImageValid(&bad));
 bad=*g;bad.block[12].offset=bad.bytes;assert(!Ace6GmuImageValid(&bad));
 gm={};gm.lease.phase=2;gm.idle=1;assert(Ace6GmuStageRun(&gm_ops,&gm.lease,g,data,b[1].data_bytes)!=0&&!gm.op);
 assert(!hakios_ace6_gpu_smmu_memory_release(0)&&!hakios_ace6_gpu_smmu_memory_release(1)&&!hakios_ace6_gpu_smmu_memory_active());no_live();
 std::printf("PASS: pinned GMU parser/planner and native16 full backing; 7 regions, 6 table pages, 130 leaves, 139 TCM words; %u operation faults (%u retained, %u clean); mismatch, DDR/padding corruption, malformed layout and closure\n",total*2,retained,clean);
}
