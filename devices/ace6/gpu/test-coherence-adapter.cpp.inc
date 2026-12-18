#define ACE6_COH_HOST 1
#define ACE6_MW_TEST_MAIN legacyMWMain
#include "test-memwrite-adapter.cpp.inc"
#undef ACE6_MW_TEST_MAIN
static unsigned coh_enabled,coh_leaf,coh_rounds,coh_v4,coh_fault,coh_fault_round;
static uint32_t coh_source[2][1024];
static Ace6CoherenceReport coh_report;
static void model_coherence_barrier(){
 if(m.s.step!=24||m.s.coherence.pending!=1||m.s.coherence.kicks||
  !coh_fault||coh_fault_round!=m.s.coherence.done)return;
 const unsigned n=m.s.coherence.done,first=n?127+394*(n-1):23;
 auto *ring=reinterpret_cast<uint32_t *>(setup_ring);
 if(coh_fault==9)ring[0]^=1;
 if(coh_fault==10)ring[8191]^=1;
 if(coh_fault==11)ring[Ace6CoherenceCommandEnd(n)-1]^=1;
 if(coh_fault==12)ring[first+(n?2:0)+4]+=4096;
}
extern "C" int hakios_ace6_gpu_coherence_enabled(void){return coh_enabled;}
extern "C" int hakios_ace6_gpu_coherence_can_return(void){return coh_report.phase==4&&!coh_report.active;}
extern "C" const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void){return &coh_report;}
extern "C" int hakios_ace6_gpu_coherence_leaf_insert(void){
 assert(coh_enabled&&resident&&m.s.step==30&&m.s.memwrite.completed&&!coh_leaf);
 const int fail=tick();if(!fail||m.effective)coh_leaf=1;
 return fail?-1:0;
}
extern "C" int hakios_ace6_gpu_coherence_dirty_v9(unsigned round){
 assert(coh_leaf==1&&coh_v4&&coh_rounds==round&&m.s.step==30&&resident&&round<8);
 if(tick())return -1;
 for(unsigned line=0;line<64;++line)for(unsigned word=0;word<16;++word)
  coh_source[1][line*16+word]=Ace6CoherenceV9Pattern(round,line,word);
 coh_rounds++;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v4(unsigned sequence,unsigned target,int completed){
 assert(coh_leaf==1&&!coh_v4&&sequence==2&&target==127&&completed&&m.s.step==30&&resident);
 if(tick())return -1;coh_v4=1;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v9(unsigned round,unsigned sequence,unsigned target,int completed){
 assert(coh_leaf==1&&coh_v4&&coh_rounds==round+1&&sequence==round+3&&
  target==127+394*(round+1)&&completed&&m.s.step==30&&resident);
 return tick()?-1:0;
}
extern "C" int hakios_ace6_gpu_coherence_sources_check(void){
 assert(coh_leaf==1&&coh_v4&&coh_rounds==8&&resident);
 return tick()?-1:0;
}
extern "C" int hakios_ace6_gpu_coherence_leaf_remove(int stopped){
 assert(stopped&&m.s.stop_done&&m.s.phase==3&&m.s.step==50&&resident&&coh_leaf==1&&coh_rounds==8);
 const int fail=tick();if(!fail||m.effective)coh_leaf=2;return fail?-1:0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned fence,unsigned rptr,int idle,
 unsigned gx,unsigned client,unsigned arb,int mask){
 assert(coh_leaf==2&&coh_rounds==8&&resident&&m.s.stop_done&&fence==10&&rptr==3279&&idle&&
  (gx&1)&&(client&1)&&(arb&2)&&mask&&mw_armed&&!mw_stopped);
 const int fail=tick();if(!fail||m.effective)mw_stopped=1;return fail?-1:0;
}
static void model_coherence(uint32_t target){
 assert(coh_enabled&&coh_leaf==1&&resident&&post_committed&&mw_armed);
 const unsigned n=m.s.coherence.done,first=n?127+394*(n-1):23;
 assert(n<9&&target==Ace6CoherenceCommandEnd(n));
 const auto *ring=reinterpret_cast<const uint32_t *>(setup_ring);
 assert(!Ace6CoherenceCheckRingThrough(ring,8192,n+1));
 const bool fault=coh_fault&&coh_fault_round==n;
 if(fault&&coh_fault==1)return; // No device completion.
 const unsigned start=first+(n?2:0),count=n?64:16;
 for(unsigned i=0;i<count;++i){
  const unsigned at=start+6*i,src=ring[at+4],dest=ring[at+2];
  assert(!ring[at+1]&&!ring[at+3]&&!ring[at+5]&&src>=(n?0x404000u:0x400000u)&&dest>=0x302000);
  setup_scratch[(dest-0x302000)/4]=coh_source[n?1:0][(src-(n?0x404000:0x400000))/4];
 }
 auto *ptr=reinterpret_cast<uint32_t *>(setup_memptrs);
 m.regs[A8XX_CP_RB_RPTR]=(fault&&coh_fault==3)?target-1:target;
 m.regs[A8XX_CP_RB_RPTR_BV]=(fault&&coh_fault==5)?8192:target;
 m.regs[A8XX_CP_SCRATCH_GLOBAL(2)]=(fault&&coh_fault==7)?0:n+2;
 m.regs[A8XX_RBBM_INT_0_MASK]=(fault&&coh_fault==6)?1:0;
 ptr[0]=(fault&&coh_fault==4)?target-1:target;ptr[1]=(fault&&coh_fault==2)?n+3:n+2;
 if(fault&&coh_fault==8)setup_scratch[(n?0x200:0x100)/4]^=1;
}
static void initCoh(){
 initMW();a6ci_coherence_requested=1;coh_enabled=1;coh_leaf=coh_v4=coh_rounds=coh_fault=coh_fault_round=0;
 coh_report={};coh_report.active=2;
 for(unsigned n=0;n<1024;++n)coh_source[0][n]=n<16?Ace6CoherenceV4Pattern(n):0;
 memset(coh_source[1],0x69,sizeof coh_source[1]);
}
int main(){
 legacyMWMain();initCoh();assert(!a6ci_work()&&m.s.phase==2&&m.s.coherence.phase==3&&
  m.s.coherence.done==9&&m.s.coherence.total_kicks==9&&coh_rounds==8&&coh_leaf==2&&
  mw_stopped&&!resident&&shutdowns==1&&memory_stopped&&secure_memory_stopped&&!a6ci_gpu_window.active);
 assert(!Ace6CpInitCanReturn(&m.s)&&!Ace6CoherenceCommandsCanReturn(&m.s.coherence)&&Ace6CpInitCanPowerDown(&m.s));
 const unsigned count=m.op;unsigned faults=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initCoh();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&
   !Ace6CpInitCanReturn(&m.s)&&!Ace6CpInitCanPowerDown(&m.s)&&a6ci_gpu_window.active&&ace6_gx_lease.held_oob&&!free_calls);
  const unsigned before=m.op;assert(a6ci_work()&&m.op==before);faults++;
 }
 for(unsigned round=0;round<9;++round)for(unsigned fault=1;fault<=12;++fault){
  initCoh();coh_fault=fault;coh_fault_round=round;assert(a6ci_work()&&m.s.phase==4&&resident&&
   !shutdowns&&!free_calls&&!Ace6CpInitCanReturn(&m.s));
 }
 initCoh();assert(!a6ci_work());
 mw_memory_report.coherence_retired=1;mw_memory_report.immutable_checked=229040;mw_memory_report.mutable_bytes=336;
 coh_report.phase=4;coh_report.active=0;coh_report.padding_checked=24576;
 assert(!a6mw_retire(1)&&Ace6CpInitCanReturn(&m.s)&&m.s.coherence.retired&&m.s.memwrite.retired);
 puts("PASS: actual CP/ring sequential V4 + eight V9a adapter; fixed PM4 interpreted by register model, fence 2..10 / BR 127..3279, per-round pointer/mask/register/data checks; halt before live-leaf removal and ZAP shutdown; return blocked until native retirement; legacy profiles pass; no hardware");
 printf("COHERENCE operation faults=%u round controls=108\n",faults);return 0;
}
