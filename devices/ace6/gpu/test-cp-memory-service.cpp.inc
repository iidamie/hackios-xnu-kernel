#include "CpMemoryService.h"
#define ACE6_COHERENCE_HOST 1
/* Cold CP tests never arm the coherence experiment or execute CPU AT. */
static int ace6_test_coherence_at(uintptr_t,uint64_t *){assert(!"unexpected coherence AT in cold test");return -1;}
#include "XnuCpMemoryService.cpp.inc"
extern "C" const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void){return nullptr;}
#include <new>
static std::vector<uint8_t> serviceSqe,serviceAqe;
extern "C" int hakios_ace6_gpu_cp_images(const uint8_t **s,size_t *sn,const uint8_t **a,size_t *an)
{*s=serviceSqe.data();*sn=serviceSqe.size();*a=serviceAqe.data();*an=serviceAqe.size();return 0;}
extern "C" int ace6_test_cp_tables(uint64_t *,uint64_t,uint64_t);
static void resetService(){
 clearRetainedFixture();a6cp_backing.~Ace6CpBacking();new(&a6cp_backing)Ace6CpBacking;
 a6cp_report={};a6cp_closing=0;
 a6cp_nop_check.~Ace6CpNopReadback();new(&a6cp_nop_check)Ace6CpNopReadback;
 a6cp_nop_gate=nullptr;a6cp_nop_lease=nullptr;a6cp_nop_outer={};a6cp_nop_idle=a6cp_nop_rptr=a6cp_nop_scratch=a6cp_nop_mask=0;
}
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *gate){assert(gate&&gate->retired());return 0;}
int main(int argc,char **argv){
 assert(argc==3);serviceSqe=zapFile(argv[1]);serviceAqe=zapFile(argv[2]);Ace6SmmuBacking b{};
 Ace6CpSetupView view={};assert(hakios_ace6_gpu_cp_memory_setup_view(&view)&&!view.ring&&!view.memptrs);
 assert(hakios_ace6_gpu_cp_memory_can_return()&&!hakios_ace6_gpu_cp_memory_enable());
 assert(!hakios_ace6_gpu_cp_memory_prepare(&b,36));
 assert(b.table_bytes==16384&&b.data_bytes==0x38000&&hakios_ace6_gpu_cp_memory_active()==2&&!hakios_ace6_gpu_cp_memory_can_return());
 assert(ace6_test_cp_tables(reinterpret_cast<uint64_t *>(b.tables),b.table_physical,b.data_physical));
 assert(hakios_ace6_gpu_cp_memory_setup_view(&view)&&!view.ring);
 assert(!hakios_ace6_gpu_cp_memory_publish()&&a6cp_report.published&&a6cp_report.phase==3);
 assert(!hakios_ace6_gpu_cp_memory_setup_view(&view)&&view.ring==b.data+0x24000&&view.memptrs==b.data+0x2c000&&view.ring_bytes==0x8000&&view.memptrs_bytes==0x1000);
 assert(hakios_ace6_gpu_cp_memory_publish()&&hakios_ace6_gpu_cp_memory_release(0)&&!hakios_ace6_gpu_cp_memory_can_return());
 assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==2&&a6cp_report.released&&!a6cp_report.active&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 assert(hakios_ace6_gpu_cp_memory_setup_view(&view)&&!view.ring&&!view.memptrs);
 resetService();assert(!hakios_ace6_gpu_cp_memory_enable()&&!hakios_ace6_gpu_cp_memory_prepare(&b,36));assert(!hakios_ace6_gpu_cp_memory_publish());
 static_cast<uint8_t *>(a6cp_backing.data().mapping())[0x37000]^=1;
 assert(hakios_ace6_gpu_cp_memory_setup_view(&view)&&!view.ring);
 assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_prepare_return());resetService();
 assert(!hakios_ace6_gpu_cp_memory_enable()&&!hakios_ace6_gpu_cp_memory_prepare(&b,36));assert(!hakios_ace6_gpu_cp_memory_release(1)&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 resetService();assert(hakios_ace6_gpu_cp_memory_prepare_return());assert(hakios_ace6_gpu_cp_memory_enable()&&hakios_ace6_gpu_cp_memory_prepare(&b,36)&&!fixture.created);resetService();
 assert(!hakios_ace6_gpu_cp_memory_enable());fixture.allocation_fail=true;assert(hakios_ace6_gpu_cp_memory_prepare(&b,36)&&a6cp_report.phase==4&&!hakios_ace6_gpu_cp_memory_can_return());resetService();
 puts("PASS: actual CP memory service, native16 owner and native4K table builder; prepare/publish/cold-retirement callbacks, complete contents verified after quiescence, corrupted padding retains both allocations, unpublished cancellation, return-admission race and allocation refusal; no hardware");return 0;
}
