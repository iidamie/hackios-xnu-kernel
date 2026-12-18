#define ACE6_CP_POST_HOST 1
#define ACE6_CP_SECURE_TEST_MAIN legacySecureMain
#include "test-cp-secure.cpp.inc"
#undef ACE6_CP_SECURE_TEST_MAIN
static unsigned post_armed,post_committed;
extern "C" int hakios_ace6_gpu_cp_memory_post_begin(int secure_idle){
 assert(secure_idle&&m.s.secure_done&&resident&&!m.s.stop_done&&!post_armed);
 const int fail=tick();if(!fail||m.effective)post_armed=1;return fail||post_fault==2?-1:0;
}
extern "C" int hakios_ace6_gpu_cp_memory_post_commit(const void *image,unsigned bytes){
 assert(post_armed&&!post_committed&&bytes==4096&&m.s.post.index==Ace6CpPostOpCount&&resident&&!m.s.stop_done);
 assert(!memcmp(image,setup_pwrup,4096));
 const int fail=tick();if(!fail||m.effective)post_committed=1;return fail||post_fault==3?-1:0;
}
static void initPost(){
 initSecure();a6ci_post_requested=1;a6ci_memwrite_requested=0;post_fault=post_profile=post_armed=post_committed=0;
 post_page=reinterpret_cast<uintptr_t>(setup_pwrup);
 memset(setup_pwrup,0xa5,sizeof setup_pwrup);
}
#ifndef ACE6_MW_HOST
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_begin(int,int){return -1;}
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int){return -1;}
#endif
#ifndef ACE6_CP_POST_TEST_MAIN
#define ACE6_CP_POST_TEST_MAIN main
#endif
int ACE6_CP_POST_TEST_MAIN(){
 legacySecureMain();unsigned total=0,operations=0,reads=0,writes=0,barriers=0;
 for(unsigned profile:{0u,1u}){
  initPost();post_profile=profile;assert(!a6ci_work()&&m.s.phase==2&&m.s.post.required&&m.s.post.done&&
   m.s.post.index==228&&m.s.post.samples==186&&!m.s.post.aperture&&m.s.post.gmem==0xc000000&&
   m.s.post.checked==4096&&post_committed&&!resident&&shutdowns==1&&!a6ci_gpu_window.active&&!ace6_gx_lease.held_oob);
  assert(m.s.post.all_ones==(profile?93u:0u));
  uint32_t expected[1024]={};assert(!Ace6CpPostExpected(&m.s.post,expected)&&!memcmp(expected,setup_pwrup,4096));
  assert(Ace6CpPostHash(reinterpret_cast<const uint8_t *>(expected),4096)==m.s.post.page_hash);
  a6ci_report_log();operations=m.op;reads=m.s.post.reads;writes=m.s.post.writes;barriers=m.s.post.barriers;
  for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=operations;++n){
   initPost();post_profile=profile;m.fail=n;m.effective=effect;
   assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&a6ci_gpu_window.active&&ace6_gx_lease.held_oob&&!free_calls);
   const unsigned calls=m.op;assert(a6ci_work()&&m.op==calls);total++;
  }
 }
 for(unsigned fault=1;fault<=4;++fault){initPost();post_fault=fault;assert(a6ci_work()&&m.s.phase==4&&resident&&!shutdowns&&!free_calls);}
 initPost();m.s.phase=1;m.s.step=22;m.s.post.required=1;
 assert(Ace6CpControlWrite(&ops,&m.s,A8XX_RB_GC_GMEM_PROTECT,0xc000000)&&!m.op);
 initPost();m.s.phase=1;m.s.step=22;m.s.post.required=1;
 assert(Ace6CpControlBarrier(&ops,&m.s)&&!m.op);
 printf("PASS: actual pinned GMEM and power-up methods, independent 4096-byte read-derived image and actual MMIO/OOB work adapter; %u operation faults retained over two value profiles, four readback/commit/corruption faults; exact 228-operation policy and 186 captures, all-ones data accepted and recorded; legacy secure/ME_INIT profiles preserved; no HWCG/rendering or hardware\n",total);
 printf("POST operations=%u reads=%u writes=%u barriers=%u image=1744 padding=2352\n",operations,reads,writes,barriers);return 0;
}
