/* Actual native16 backing service and pinned firmware. CP/MMIO are peers. */
#include "FixedWriteContract.h"
struct NopMemoryPeer {
 NativeAdrenoRing ring;Ace6CpCommandDoorbell gate;Ace6CpInitLease lease{};
 bool seeding=true,masters=false,roots=false;
 unsigned rounds=1;
 uint32_t *data=nullptr,*words=nullptr,*fences=nullptr;
 static int owner(void *){return 1;}static int resident(void *){return 1;}
 static int ib(void *,uint64_t va,uint32_t bytes){return va==0xff0000&&bytes==8;}
 static int root(void *p){return static_cast<NopMemoryPeer *>(p)->roots;}
 static int master(void *p){return static_cast<NopMemoryPeer *>(p)->masters;}
 static int raw(void *p,uint32_t reg,uint32_t value){auto &s=*static_cast<NopMemoryPeer *>(p);assert(Ace6CpInitWriteAllowed(&s.lease,reg,value));return 0;}
 static int read(void *,uint32_t reg,uint32_t *value){*value=reg==A8XX_CP_APERTURE_CNTL_HOST?0:reg==A8XX_GBIF_HALT_ACK?3:1;return 0;}
 static int barrier(void *){return 0;}static uint64_t now(void *){return 1;}static int delay(void *,uint32_t){return 0;}
 static int doorbell(void *p,uint32_t reg,uint32_t value){auto &s=*static_cast<NopMemoryPeer *>(p);return s.seeding?0:s.gate.write(reg,value);}
 Ace6CpControlOps ops{this,read,raw,barrier,now,delay};
 void prepare(unsigned count=1){
  rounds=count;
  prepareMemWrite();data=static_cast<uint32_t *>(a6cp_backing.data().mapping());words=data+0x24000/4;fences=data+0x2c000/4;
  NativeAdrenoRingIo io{this,doorbell,read,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  assert(!ring.attach(&io,&cache,words,0x8000,A830_GPU_VA_RING,fences,0x4000,A830_GPU_VA_MEMPTRS));
  uint32_t prefix[23]{},at=0;assert(!Ace6MemWriteExpected(prefix));assert(!ring.submitRaw(prefix,10,&at)&&!ring.submitRaw(prefix+10,2,&at)&&!ring.submit(prefix+12,4,&at));
  fences[0]=23;fences[1]=1;uint32_t seen=0;assert(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);seeding=false;
  lease.phase=1;lease.step=30;lease.init_done=1;lease.exec_done=1;lease.secure_done=1;lease.post.done=1;lease.memwrite.phase=2;lease.memwrite.completed=1;
  if(rounds){lease.command_goal_fence=Ace6FixedFinalFence(rounds);lease.command_goal_wptr=Ace6FixedFinalWptr(rounds);}
  else{lease.command_dynamic_goal=Ace6CpDesktopTarget;lease.command_goal_fence=1;lease.command_goal_wptr=23;}
  assert(!gate.begin(&lease,&ops,{this,owner,resident,ib,root},words,fences));
 }
 int capture(){const Ace6CpNopProofs proofs{this,owner,master,nullptr};return hakios_ace6_gpu_cp_memory_nop_begin(&lease,&gate,&proofs,1);}
 void executeStop(){
  uint32_t header=0,seq=0;assert(AdrenoPM4Type7(A8XX_PM4_CP_INDIRECT_BUFFER,3,&header)==AdrenoPM4Success);
  uint32_t payload[4]={header,0xff0000,0,2};for(unsigned n=0;n<rounds;++n){assert(!ring.submitFramed(payload,4,&seq)&&seq==n+2&&ring.writeIndex()==Ace6FixedFinalWptr(n+1));
   fences[0]=ring.writeIndex();fences[1]=seq;fences[3]=seq;uint32_t seen=0;assert(ring.wait(seq,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);assert(!gate.completed());}
  assert(!gate.drain()&&!Ace6CpInitStop(&ops,&lease)&&!gate.stopped());
 }
 void stopMemory(){
  assert(!hakios_ace6_gpu_cp_memory_nop_stopped(lease.command_goal_wptr,lease.command_goal_fence,0,1));
  assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
  assert(!ring.detach());masters=true;roots=true;
 }
};
int main(int argc,char **argv){
 assert(!legacyMemWriteMain(argc,argv));
 {NopMemoryPeer p;p.prepare(0);assert(!p.capture());p.executeStop();p.stopMemory();
  assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.memwrite_fence==1&&a6cp_report.memwrite_rptr==23&&hakios_ace6_gpu_cp_memory_can_return());no_live();}
 {NopMemoryPeer p;p.prepare(0);assert(!p.capture());p.executeStop();p.fences[3]=1;
  assert(hakios_ace6_gpu_cp_memory_nop_stopped(23,1,0,1)!=0&&!hakios_ace6_gpu_cp_memory_can_return());}
 puts("PASS: desktop with no user submit retires exactly the seed; wrong framed shadow retains resources");
 {NopMemoryPeer p;p.prepare(8);assert(!p.capture());p.executeStop();p.stopMemory();assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.memwrite_fence==9&&a6cp_report.memwrite_rptr==419&&a6cp_report.nop_checked==229376);no_live();}
 for(unsigned off:{0u,0x24000u,0x24688u,0x2c004u,0x2c00cu,0x30000u,0x37fffu}){NopMemoryPeer p;p.prepare(8);assert(!p.capture());p.executeStop();p.stopMemory();reinterpret_cast<uint8_t *>(p.data)[off]^=1;assert(hakios_ace6_gpu_cp_memory_release(1)!=0&&a6cp_report.active==2);}
 puts("PASS: repeated command backing retirement fence 9 WPTR 419; seven final firmware/ring/fence/power-up/padding corruptions retain; software CP only");
 {NopMemoryPeer p;p.prepare();assert(!p.capture());p.executeStop();p.stopMemory();assert(!hakios_ace6_gpu_cp_memory_release(1));
  assert(a6cp_report.nop_checked==0x38000&&a6cp_report.nop_stopped&&a6cp_report.memwrite_fence==2&&a6cp_report.memwrite_rptr==97&&a6cp_report.immutable_checked==229360&&hakios_ace6_gpu_cp_memory_can_return());no_live();}
 unsigned controls=0;
 for(unsigned off:{0u,111887u,0x1c000u,0x23000u,0x30000u,0x30fffu,0x37fffu}){NopMemoryPeer p;p.prepare();reinterpret_cast<uint8_t *>(p.data)[off]^=1;assert(p.capture()!=0&&a6cp_report.phase==4&&a6cp_report.active==2);controls++;}
 for(unsigned off:{0u,111887u,0x1c000u,0x23000u,0x24000u,0x24100u,0x2bfffu,0x2c000u,0x2c004u,0x2c00cu,0x2c010u,0x2ffffu,0x30000u,0x31000u,0x34000u,0x37fffu}){
  NopMemoryPeer p;p.prepare();assert(!p.capture());p.executeStop();p.stopMemory();reinterpret_cast<uint8_t *>(p.data)[off]^=1;
  assert(hakios_ace6_gpu_cp_memory_release(1)!=0&&a6cp_report.phase==4&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_can_return());controls++;}
 {NopMemoryPeer p;p.prepare();assert(!p.capture());p.executeStop();p.stopMemory();p.masters=false;
  assert(hakios_ace6_gpu_cp_memory_release(1)!=0&&a6cp_report.active==2);controls++;}
 {NopMemoryPeer p;p.prepare();assert(!p.capture());p.executeStop();p.stopMemory();p.roots=false;
  assert(hakios_ace6_gpu_cp_memory_release(1)!=0&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_can_return());controls++;}
 {NopMemoryPeer p;p.prepare();assert(!p.capture());p.executeStop();assert(hakios_ace6_gpu_cp_memory_nop_stopped(96,2,0,1)!=0&&a6cp_report.active==2);controls++;}
 resetService();puts("PASS: actual native16 backing service fixed-NOP capture/stop/release with pinned firmware and committed power-up proof, final native acquire, full readback, gate retirement then backing free; all prior memory profiles preserved; software CP only");
 printf("NOP MEMORY controls=%u\n",controls);return 0;
}
