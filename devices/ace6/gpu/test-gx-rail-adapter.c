/* SPDX-License-Identifier: MIT */
#define main old_rails_main
#include "test-host-rails.c"
#undef main
#include "IoMapWindow.h"
#include "GxRailPlan.h"
static Ace6IoWindow a6hr_rsc_window;
static unsigned a6hr_denied,map_fail,unmap_fail;
static uintptr_t map(void *p,uint64_t pa,uint64_t bytes)
{(void)p;assert(pa==0x16520000&&bytes==0x10000);return map_fail?0:0x400000;}
static int unmap(void *p,uintptr_t at,uint64_t bytes)
{(void)p;assert(at==0x400000&&bytes==0x10000);return unmap_fail?-1:0;}
static const Ace6IoWindowOps a6hr_maps={NULL,map,unmap};
static int hakios_ace6_gpu_host_rails_ready(void){return thread_ok(NULL);}
#define a6hr_resources res
#define a6hr_rsc_io io
#define PAGE_SIZE 16384
void hakios_tl(const char *fmt,...){(void)fmt;}
#include "XnuGxRailProbe.inc"
static void setup(unsigned major,unsigned slot,unsigned dummy)
{
 init(major,slot);map_fail=unmap_fail=a6hr_denied=a6gx_rail_called=a6gx_rail_pass=0;busy=irq=locked=0;
 memset(&a6hr_rsc_window,0,sizeof a6hr_rsc_window);
 res.gfx=(Sm8750RpmhArc){.addr=0x30020,.vlvl={0,0x40,0x100},.count=3,.present=1};
 res.gmxc=(Sm8750RpmhArc){.addr=0x30060,.vlvl={0,0x40,0x80},.count=3,.present=1};
 if(dummy)memset(res.gmxc.vlvl,0,sizeof res.gmxc.vlvl);
}
int main(void)
{
 old_rails_main();unsigned profiles=0;
 for(unsigned major=2;major<=3;++major)for(unsigned slot=0;slot<3;++slot)for(unsigned dummy=0;dummy<2;++dummy){
  setup(major,slot,dummy);assert(hakios_ace6_gpu_gx_rails_retain()==1);
  assert(a6gx_rail_pass&&ace6_rpmh_bridge.transactions==1&&ace6_rpmh_bridge.restores==1&&ace6_rpmh_bridge.journal.restored);
  assert(!ace6_rpmh_bridge.phase&&!ace6_rpmh_bridge.background&&!a6hr_rsc_window.active&&a6hr_rsc_window.maps==1&&a6hr_rsc_window.releases==1);
  assert(Ace6RpmhRamRestored(&model,16)&&!model.bad&&model.assertions&&!locked);
  assert(!hakios_ace6_gpu_gx_rails_retain()&&ace6_rpmh_bridge.transactions==1);profiles++;
 }
 setup(3,0,0);map_fail=1;assert(!hakios_ace6_gpu_gx_rails_retain()&&!ace6_rpmh_bridge.background&&!ace6_rpmh_bridge.transactions);
 setup(3,0,0);unmap_fail=1;assert(!hakios_ace6_gpu_gx_rails_retain()&&ace6_rpmh_bridge.background==1&&a6hr_rsc_window.active);
 setup(3,0,0);irq=1;assert(!hakios_ace6_gpu_gx_rails_retain()&&!ace6_rpmh_bridge.background&&!a6hr_rsc_window.maps);
 setup(3,0,0);busy=1;assert(!hakios_ace6_gpu_gx_rails_retain()&&!locked&&!ace6_rpmh_bridge.transactions&&!ace6_rpmh_bridge.background);
 setup(3,0,0);res.gmxc.addr=res.gfx.addr;assert(!hakios_ace6_gpu_gx_rails_retain()&&!ace6_rpmh_bridge.transactions&&!a6hr_rsc_window.maps&&!ace6_rpmh_bridge.background);
 for(unsigned partial=0;partial<2;++partial){
  setup(3,0,0);model.timeout=!partial;model.partial=partial;
  assert(!hakios_ace6_gpu_gx_rails_retain()&&ace6_rpmh_bridge.phase==2&&ace6_rpmh_bridge.background==1&&a6hr_rsc_window.active&&!hakios_ace6_gpu_rpmh_can_return());
  const unsigned writes=model.writes;assert(!hakios_ace6_gpu_gx_rails_retain()&&model.writes==writes);
 }
 setup(3,0,0);model.drop_reg=Sm8750RpmhTcsBase+model.msgid;model.drop_value=model.regs[model.drop_reg/4];
 assert(!hakios_ace6_gpu_gx_rails_retain()&&ace6_rpmh_bridge.phase==2&&ace6_rpmh_bridge.background==1&&a6hr_rsc_window.active);
 printf("PASS: actual GX rail adapter/common RPMh journal; %u layouts/slots/dummy profiles; repeat refused; mapping/admission/context/alias controls; timeout/partial/restore failure retains mapping and background; failed map release retains background; no hardware\n",profiles);return 0;
}
