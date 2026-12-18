// SPDX-License-Identifier: MIT
// Two real processes, separate IOServiceOpen rights and CPU/GPU memory leases.
// Each process submits through its own published automatic queue.
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <spawn.h>
#include <sys/sysctl.h>
#include "FifoProbeDiagnosticWire.h"
#include "NativeAdrenoABI.h"
#include "LeasedClientWire.h"
#include "LeasedSubmitRetry.h"
#include "LeasedWorkloadContract.h"
#include "LeasedBulkCopy.h"
struct Message {
 uint64_t va=0,bytes=0;
 uint32_t pid=0,stage=0,fence=0,busy=0,jobs=0,retried=0,dependencies=0,negative=0,implicit=0,checks=0,autonomous=0,historical=0,old_dependencies=0;
 uint32_t admission_jobs=0,bulk_checks=0;
 uint32_t fences[Ace6LeasedBurstRounds+2]{};
};
extern char **environ;
static uint32_t last_method,last_status;
static bool transfer(int fd,void *data,size_t bytes,bool sending){
 auto *p=static_cast<unsigned char *>(data);
 while(bytes){ssize_t n=sending?write(fd,p,bytes):read(fd,p,bytes);
  if(n<0&&errno==EINTR)continue;if(n<=0)return false;p+=n;bytes-=size_t(n);}return true;
}
static kern_return_t call(io_connect_t c,uint32_t method,const void *in,size_t ni,void *out,size_t no){
 size_t bytes=no;const auto s=IOConnectCallStructMethod(c,method,in,ni,out,&bytes);
 last_method=method;last_status=uint32_t(s);
 return !s&&bytes!=no?kIOReturnBadArgument:s;
}
static int child(unsigned index,int commands,int replies){
 auto fail=[&](const char *stage){unsigned tag=216;for(const char *p=stage;*p;++p)tag=tag*33u+unsigned(*p);
  const Ace6FifoProbeDiagnostic note{216,index,last_status,tag,unsigned(getpid())};
  (void)sysctlbyname("kern.hakios.ace6_fifo_probe",nullptr,nullptr,const_cast<Ace6FifoProbeDiagnostic *>(&note),sizeof note);
  std::printf("ACE6 LEASE PROCESS FAILED child=%u stage=%s method=%u status=%x tag=%x\n",index,stage,last_method,last_status,tag);std::fflush(stdout);return 1;};
 io_service_t service=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(!service)return fail("service");
 io_connect_t c=0;const auto opened=IOServiceOpen(service,mach_task_self(),ACE6_LEASED_CLIENT_TYPE,&c);IOObjectRelease(service);
 if(opened||!c)return fail("open");
 NativeAdrenoAbiDeviceInfo info{};
 if(call(c,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof info)||info.va_size!=0x400000)return fail("info");
 NativeAdrenoAbiBoAlloc alloc{Ace6LeasedBulk::DataBytes,12,0};NativeAdrenoAbiBoAllocReply bo{};
 if(call(c,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&bo,sizeof bo))return fail("alloc");
 NativeAdrenoAbiBoMap map{bo.handle,info.va_start,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};
 if(call(c,NativeAdrenoMethodBoMap,&map,sizeof map,&mapped,sizeof mapped))return fail("gpu-map");
 NativeAdrenoAbiBoCpuMap cpu{bo.handle};NativeAdrenoAbiBoCpuMapReply view{};
 if(call(c,NativeAdrenoMethodBoCpuMap,&cpu,sizeof cpu,&view,sizeof view))return fail("cpu-lease");
 mach_vm_address_t address=0;mach_vm_size_t bytes=0;
 if(IOConnectMapMemory64(c,view.token,mach_task_self(),&address,&bytes,kIOMapAnywhere|kIOMapWriteCombineCache)||
  !address||bytes!=Ace6LeasedBulk::DataBytes)return fail("cpu-map");
 auto *words=reinterpret_cast<volatile uint32_t *>(address);
 for(unsigned n=0;n<Ace6LeasedBulk::DataBytes/4;++n)words[n]=(0x16800000u+index*0x10000u)^n;
 NativeAdrenoAbiBoAlloc command_alloc{Ace6LeasedBulk::CommandBytes,12,0};NativeAdrenoAbiBoAllocReply command_bo{};
 if(call(c,NativeAdrenoMethodBoAlloc,&command_alloc,sizeof command_alloc,&command_bo,sizeof command_bo))return fail("command-alloc");
 NativeAdrenoAbiBoMap command_map{command_bo.handle,info.va_start+Ace6LeasedBulk::DataBytes,1,0,2,0};
 if(call(c,NativeAdrenoMethodBoMap,&command_map,sizeof command_map,&mapped,sizeof mapped))return fail("command-gpu-map");
 NativeAdrenoAbiBoCpuMap command_cpu{command_bo.handle};NativeAdrenoAbiBoCpuMapReply command_view{};
 if(call(c,NativeAdrenoMethodBoCpuMap,&command_cpu,sizeof command_cpu,&command_view,sizeof command_view))return fail("command-cpu-lease");
 mach_vm_address_t command_address=0;mach_vm_size_t command_bytes=0;
 if(IOConnectMapMemory64(c,command_view.token,mach_task_self(),&command_address,&command_bytes,kIOMapAnywhere|kIOMapWriteCombineCache)||
  !command_address||command_bytes!=Ace6LeasedBulk::CommandBytes)return fail("command-cpu-map");
 auto *code=reinterpret_cast<volatile uint32_t *>(command_address);
 NativeAdrenoAbiBoAllocReply destination_bo{};
 if(call(c,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&destination_bo,sizeof destination_bo))return fail("destination-alloc");
 NativeAdrenoAbiBoMap destination_map{destination_bo.handle,command_map.iova+Ace6LeasedBulk::CommandBytes,3,0,2,0};
 if(call(c,NativeAdrenoMethodBoMap,&destination_map,sizeof destination_map,&mapped,sizeof mapped))return fail("destination-gpu-map");
 NativeAdrenoAbiBoCpuMap destination_cpu{destination_bo.handle};NativeAdrenoAbiBoCpuMapReply destination_view{};
 if(call(c,NativeAdrenoMethodBoCpuMap,&destination_cpu,sizeof destination_cpu,&destination_view,sizeof destination_view))return fail("destination-cpu-lease");
 mach_vm_address_t destination_address=0;mach_vm_size_t destination_bytes=0;
 if(IOConnectMapMemory64(c,destination_view.token,mach_task_self(),&destination_address,&destination_bytes,kIOMapAnywhere|kIOMapWriteCombineCache)||
  !destination_address||destination_bytes!=Ace6LeasedBulk::DataBytes)return fail("destination-cpu-map");
 auto *destination_words=reinterpret_cast<volatile uint32_t *>(destination_address);
 for(unsigned n=0;n<Ace6LeasedBulk::DataBytes/4;++n)destination_words[n]=Ace6LeasedBulk::initial(index+2,n);
 // Canonical type-7 CP_MEM_WRITE with three payload words; the driver parses
 // it and relocates its destination into this task's reserved VA window.
 code[0]=0x703d8003u;code[1]=uint32_t(info.va_start+4096);code[2]=0;code[3]=0xa1670000u+index;
 // A second root copies 64 bits: the GPU-written word and its source guard.
 // Both addresses
 // are relocated by the driver; CP waits for source and destination writes.
 code[16]=0x70738005u;code[17]=0x60000000u;
 code[18]=uint32_t(info.va_start+8192);code[19]=0;
 code[20]=uint32_t(info.va_start+4096);code[21]=0;
 // Existing root 1 chains to an owned immutable bulk command region.
 code[22]=0x70bf8003u;code[23]=uint32_t(command_map.iova+Ace6LeasedBulk::CodeOffset);
 code[24]=0;code[25]=Ace6LeasedBulk::StreamWords;
 if(!Ace6LeasedBulk::encode(code,uint32_t(info.va_start),uint32_t(destination_map.iova)))return fail("rectangle-encode");
 __sync_synchronize();
 Message own{info.va_start,info.va_size,uint32_t(getpid()),1};
 if(!transfer(replies,&own,sizeof own,true))return fail("ready");
 Message other{};if(!transfer(commands,&other,sizeof other,false)||other.va==own.va||other.pid==own.pid)return fail("peer");
 // Unmapped allocations must also respect the sibling's entire VA window.
 NativeAdrenoAbiBoAllocReply denied{};
 if(call(c,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&denied,sizeof denied))return fail("negative-alloc");
 NativeAdrenoAbiBoMap bad{denied.handle,other.va,3,0,2,0};
 if(call(c,NativeAdrenoMethodBoMap,&bad,sizeof bad,&mapped,sizeof mapped)!=kIOReturnBadArgument)return fail("peer-range");
 bad.iova=own.va+own.bytes;
 if(call(c,NativeAdrenoMethodBoMap,&bad,sizeof bad,&mapped,sizeof mapped)!=kIOReturnBadArgument)return fail("private-range");
 NativeAdrenoAbiBoFree drop_denied{denied.handle};
 if(call(c,NativeAdrenoMethodBoFree,&drop_denied,sizeof drop_denied,nullptr,0))return fail("negative-free");
 NativeAdrenoAbiSubmit submit{};submit.buffer_count=2;submit.buffers[0]={command_bo.handle,command_map.iova,16};
 submit.buffers[1]={command_bo.handle,command_map.iova+64,40};
 // Exercise the ABI's entire root array in one real ring submission.
 // The first two roots preserve the write/copy chain. Each remaining root
 // writes its own checked word, including root 127 at the array boundary.
 submit.buffer_count=NativeAdrenoAbiMaxBuffers;
 for(unsigned root=2;root<NativeAdrenoAbiMaxBuffers;++root){
  const unsigned at=32+(root-2)*4;
  code[at]=0x703d8003u;code[at+1]=uint32_t(info.va_start+12288+(root-2)*4);
  code[at+2]=0;code[at+3]=0xd2100000u+index*0x10000u+root;
  submit.buffers[root]={command_bo.handle,command_map.iova+at*4,16};
 }
 uint32_t pending=0,slot_values[Ace6LeasedBurstRounds]{},written=0;
 auto verify=[&](){__sync_synchronize();for(unsigned n=0;n<8192;++n){
  uint32_t expected=(0x16800000u+index*0x10000u)^n;
  for(unsigned slot=0;slot<Ace6LeasedBurstRounds;++slot)if(written&(1u<<slot)){
   if(n==1024+slot*4||n==2048+slot*4)expected=slot_values[slot];
   if(n==2049+slot*4)expected=(0x16800000u+index*0x10000u)^(1025+slot*4);
  }
  if(written&&n>=3072&&n<3072+NativeAdrenoAbiMaxBuffers-2)
   expected=0xd2100000u+index*0x10000u+(n-3072+2);
  if(words[n]!=expected)return false;
 }return Ace6LeasedBulk::verify(words,index,false)&&Ace6LeasedBulk::verifySeparateDestination(destination_words,index,written!=0);};
 auto submit_job=[&](bool notify_busy=false,bool older=false){NativeAdrenoAbiSubmitReply reply{};__sync_synchronize();
  submit.wait_fence=older?own.fences[0]:own.fence;submit.wait_timeout_ns=submit.wait_fence?100000000:0;
  bool notified=false,notify_failed=false;
  Ace6LeasedSubmitRetryReport report{};
  const auto status=Ace6LeasedSubmitWithRetry(submit,reply,
   [&](const NativeAdrenoAbiSubmit &request,NativeAdrenoAbiSubmitReply &out){
    const auto status=call(c,NativeAdrenoMethodSubmit,&request,sizeof request,&out,sizeof out);
    if(status==kIOReturnBusy&&notify_busy&&!notified){
     own.stage=11;notified=true;notify_failed=!transfer(replies,&own,sizeof own,true);
     Message gate{};
     if(!notify_failed)notify_failed=!transfer(commands,&gate,sizeof gate,false)||gate.stage!=16;
    }
    return status;},
   [](){return usleep(1000);},256,report);
  own.busy+=report.busy;if(report.busy)++own.retried;
  if(status||notify_failed||(notify_busy&&!notified)||own.jobs>=Ace6LeasedBurstRounds+2)return false;
  if(submit.wait_fence)++own.dependencies;
  if(older)++own.old_dependencies;
  if(pending)++own.implicit;
  const unsigned slot=(code[1]-uint32_t(info.va_start+4096))/16;
  if(slot>=Ace6LeasedBurstRounds)return false;
  written|=1u<<slot;slot_values[slot]=code[3];
  pending=uint32_t(reply.fence);own.fence=pending;own.fences[own.jobs++]=pending;return true;};
 auto wait_job=[&](){NativeAdrenoAbiWaitFence wait{pending,100000000};
  if(!pending)return false;
  // Existing NativeAdreno ABI only: no completion-enable, custom wait or
  // status-query extension. Kernel retirement publishes data before return.
  if(call(c,NativeAdrenoMethodWaitFence,&wait,sizeof wait,nullptr,0))return false;
  ++own.autonomous;
  pending=0;if(!verify())return false;own.checks+=8192;++own.bulk_checks;return true;};
 own.stage=2;if(!transfer(replies,&own,sizeof own,true))return fail("isolated");
 for(;;){
  Message command{};if(!transfer(commands,&command,sizeof command,false))return fail("command");
  if(command.stage==3)break;
  if(command.stage==10){if(pending||!submit_job())return fail("submit");}
  else if(command.stage==11){
   if(pending||!submit_job(true)||!wait_job())return fail("busy-retry");
   command.stage=15;
  }
  else if(command.stage==12){
   if(!wait_job())return fail("wait-data");
   // Child 1 is already waiting. Try to overtake it after acknowledging our
   // own completed job; FIFO admission must refuse even though GPU is idle.
   NativeAdrenoAbiSubmitReply reply{};
   if(call(c,NativeAdrenoMethodSubmit,&submit,sizeof submit,&reply,sizeof reply)!=kIOReturnBusy)return fail("fair-overtake");
   ++own.busy;
  }
  else if(command.stage==13){code[3]=0xb1670000u+index;
   code[1]=uint32_t(info.va_start+4096);code[18]=uint32_t(info.va_start+8192);code[20]=code[1];
   NativeAdrenoAbiSubmit invalid=submit;NativeAdrenoAbiSubmitReply denied_reply{};
   // The parent's ordered first submissions give the sibling fence 2.
   // An old OWNED fence is now supported; a sibling's fence still is not.
   const uint64_t bad_fences[]={UINT64_MAX,2,0};
   for(auto bad_fence:bad_fences){invalid.wait_fence=bad_fence;invalid.wait_timeout_ns=100000000;
    if(call(c,NativeAdrenoMethodSubmit,&invalid,sizeof invalid,&denied_reply,sizeof denied_reply)!=kIOReturnUnsupported)return fail("dependency-negative");
    ++own.negative;
   }
   if(pending||!submit_job()||!wait_job())return fail("after-peer-close");}
  else if(command.stage==14){
   if(pending)return fail("burst-pending");
   const Ace6LeasedSubmitAdmissionConfig admission{1000000000ull};
   if(call(c,Ace6LeasedSubmitAdmissionConfigure,&admission,sizeof admission,nullptr,0))return fail("admission-enable");
   const unsigned prior_busy=own.busy,prior_retried=own.retried;
   for(unsigned n=0;n<Ace6LeasedBurstRounds;++n){
    code[3]=0xc1680000u+index*0x10000u+n;
    code[1]=uint32_t(info.va_start+4096+n*16);
    code[18]=uint32_t(info.va_start+8192+n*16);code[20]=code[1];
    // Distinct destination slots retain every result. Submit itself waits
    // for the prior owned fence; only the final job uses WaitFence.
    if(!submit_job(false,n==8))return fail("burst-dependent-submit");
    ++own.admission_jobs;
    if(n==8){
     NativeAdrenoAbiWaitFence older{own.fences[0],0};
     if(call(c,NativeAdrenoMethodWaitFence,&older,sizeof older,nullptr,0))return fail("historical-while-newer");
     ++own.autonomous;++own.historical;
    }
   }
   if(!wait_job())return fail("burst-final-wait");
   if(own.busy!=prior_busy||own.retried!=prior_retried)return fail("admission-user-retry");
   const unsigned historical_indices[]={0,1,7,14};
   for(unsigned j:historical_indices){
    NativeAdrenoAbiWaitFence older{own.fences[j],0};
    if(call(c,NativeAdrenoMethodWaitFence,&older,sizeof older,nullptr,0))return fail("historical-wait");
    ++own.autonomous;++own.historical;
   }
  }
  else return fail("command-stage");
  own.stage=command.stage;if(!transfer(replies,&own,sizeof own,true))return fail("job-reply");
 }
 if(pending||!verify())return fail("words");
 NativeAdrenoAbiDeviceInfo live{};
 if(call(c,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&live,sizeof live)||live.va_start!=own.va||live.va_size!=own.bytes)return fail("live-info");
 if(IOConnectUnmapMemory64(c,view.token,mach_task_self(),address)||
  IOConnectUnmapMemory64(c,command_view.token,mach_task_self(),command_address)||
  IOConnectUnmapMemory64(c,destination_view.token,mach_task_self(),destination_address))return fail("unmap");
 NativeAdrenoAbiBoCpuUnmap destination_unmap{destination_bo.handle,destination_view.token,0};NativeAdrenoAbiBoFree destination_free{destination_bo.handle};
 if(call(c,NativeAdrenoMethodBoCpuUnmap,&destination_unmap,sizeof destination_unmap,nullptr,0)||
  call(c,NativeAdrenoMethodBoFree,&destination_free,sizeof destination_free,nullptr,0))return fail("destination-free");
 NativeAdrenoAbiBoCpuUnmap command_unmap{command_bo.handle,command_view.token,0};NativeAdrenoAbiBoFree command_free{command_bo.handle};
 if(call(c,NativeAdrenoMethodBoCpuUnmap,&command_unmap,sizeof command_unmap,nullptr,0)||
  call(c,NativeAdrenoMethodBoFree,&command_free,sizeof command_free,nullptr,0))return fail("command-free");
 NativeAdrenoAbiBoCpuUnmap unmap{bo.handle,view.token,0};NativeAdrenoAbiBoFree free{bo.handle};
 if(call(c,NativeAdrenoMethodBoCpuUnmap,&unmap,sizeof unmap,nullptr,0)||
  call(c,NativeAdrenoMethodBoFree,&free,sizeof free,nullptr,0)||IOServiceClose(c))return fail("close");
 own.stage=4;if(!transfer(replies,&own,sizeof own,true))return fail("closed");
 return 0;
}
int main(int argc,char **argv){
 setvbuf(stdout,nullptr,_IONBF,0);
 if(argc==5)return child(unsigned(std::strtoul(argv[2],nullptr,10)),int(std::strtoul(argv[3],nullptr,10)),int(std::strtoul(argv[4],nullptr,10)));
 for(unsigned n=0;;++n){io_service_t s=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));
  if(s){IOObjectRelease(s);break;}if(n>=600)return 2;usleep(100000);}
 int commands[2][2]{},replies[2][2]{};pid_t children[2]{};
 for(unsigned n=0;n<2;++n)if(pipe(commands[n])||pipe(replies[n]))return 3;
 for(unsigned n=0;n<2;++n){
  char index[16]{},cmd[16]{},reply[16]{};
  std::snprintf(index,sizeof index,"%u",n);std::snprintf(cmd,sizeof cmd,"%d",commands[n][0]);std::snprintf(reply,sizeof reply,"%d",replies[n][1]);
  char *args[]={argv[0],const_cast<char *>("--child"),index,cmd,reply,nullptr};
  posix_spawn_file_actions_t actions;if(posix_spawn_file_actions_init(&actions))return 4;
  for(unsigned j=0;j<2;++j){posix_spawn_file_actions_addclose(&actions,commands[j][1]);posix_spawn_file_actions_addclose(&actions,replies[j][0]);
   if(j!=n){posix_spawn_file_actions_addclose(&actions,commands[j][0]);posix_spawn_file_actions_addclose(&actions,replies[j][1]);}}
  const int status=posix_spawn(children+n,argv[0],&actions,nullptr,args,environ);posix_spawn_file_actions_destroy(&actions);if(status)return 4;
 }
 for(unsigned n=0;n<2;++n){close(commands[n][0]);close(replies[n][1]);}
 Message ready[2]{},isolated[2]{};
 for(unsigned n=0;n<2;++n)if(!transfer(replies[n][0],ready+n,sizeof(Message),false)||ready[n].stage!=1)return 5;
 if(ready[0].pid==ready[1].pid||ready[0].va==ready[1].va)return 6;
 for(unsigned n=0;n<2;++n)if(!transfer(commands[n][1],ready+(1-n),sizeof(Message),true))return 7;
 for(unsigned n=0;n<2;++n)if(!transfer(replies[n][0],isolated+n,sizeof(Message),false)||isolated[n].stage!=2)return 8;
 auto command=[&](unsigned n,unsigned stage,Message *out){Message request{};request.stage=stage;
  return transfer(commands[n][1],&request,sizeof request,true)&&transfer(replies[n][0],out,sizeof *out,false)&&out->stage==stage;};
 Message a{},b{},after{},burst[2]{},closed[2]{};uint32_t fences[3]{};
 if(!command(0,10,&a))return 12;fences[0]=a.fence;
 Message retry_gate{};retry_gate.stage=16;
 if(!command(1,11,&b)||!command(0,12,&a)||!transfer(commands[1][1],&retry_gate,sizeof retry_gate,true)||
  !transfer(replies[1][0],&b,sizeof b,false)||b.stage!=15)return 13;
 fences[1]=b.fence;
 Message start{};start.stage=14;
 for(unsigned n=0;n<2;++n)if(!transfer(commands[n][1],&start,sizeof start,true))return 17;
 for(unsigned n=0;n<2;++n)if(!transfer(replies[n][0],burst+n,sizeof(Message),false)||
  burst[n].stage!=14||burst[n].jobs!=Ace6LeasedBurstRounds+1)return 18;
 for(unsigned n=0;n<2;++n){Message command{};command.stage=3,command.pid=uint32_t(getpid());
  if(!transfer(commands[n][1],&command,sizeof command,true)||!transfer(replies[n][0],&command,sizeof command,false)||command.stage!=4)return 9;
  int status=0;if(waitpid(children[n],&status,0)!=children[n]||!WIFEXITED(status)||WEXITSTATUS(status))return 10;
  closed[n]=command;
  close(commands[n][1]);close(replies[n][0]);
  if(n==0){
   Message request{};request.stage=13;
   if(!transfer(commands[1][1],&request,sizeof request,true)||!transfer(replies[1][0],&after,sizeof after,false)||after.stage!=13)return 15;
   fences[2]=after.fence;
  }
 }
 if(fences[0]!=2||fences[1]!=3||fences[2]!=Ace6LeasedProcessLastFence)return 16;
 bool seen[Ace6LeasedProcessLastFence+1]{};
 unsigned busy=0,retried=0;
 for(unsigned n=0;n<2;++n){
  if(closed[n].jobs!=Ace6LeasedBurstRounds+1+n)return 19;
  busy+=closed[n].busy;retried+=closed[n].retried;
  for(unsigned j=0;j<closed[n].jobs;++j){
   const uint32_t f=closed[n].fences[j];
   if(f<2||f>Ace6LeasedProcessLastFence||seen[f]||(j&&f<=closed[n].fences[j-1]))return 20;
   seen[f]=true;
  }
 }
 for(unsigned f=2;f<=Ace6LeasedProcessLastFence;++f)if(!seen[f])return 21;
 if(!busy||!retried)return 22;
 if(closed[0].dependencies+closed[1].dependencies!=33||closed[0].negative+closed[1].negative!=3)return 23;
 if(closed[0].implicit+closed[1].implicit!=30||closed[0].checks+closed[1].checks!=40960||closed[0].autonomous+closed[1].autonomous!=15)return 24;
 if(closed[0].historical+closed[1].historical!=10||closed[0].old_dependencies+closed[1].old_dependencies!=2)return 25;
 if(closed[0].admission_jobs+closed[1].admission_jobs!=32)return 26;
 if(closed[0].bulk_checks+closed[1].bulk_checks!=5)return 27;
 std::printf("ACE6 GPU BULK COPY PASS jobs=35 bytes-per-job=262144 submitted-bytes=9175040 packets-per-job=33024 readbacks=5 source-words=327680 destination-words=327680 guard-words=61440 driver-auto=1\n");
 std::printf("ACE6 GPU RECTANGLE COPY PASS width=1024 rows=256 source-pitch=1032 destination-pitch=1040 offset-align=4 head-tail-dwords=512 row-padding-preserved=1 jobs=35 readbacks=5\n");
 std::printf("ACE6 GPU RECTANGLE BATCH PASS regions=3 rows=64,128,64 source-row-order=192,64,0 destination-row-order=0,64,192 atomic-validation=1 jobs=35 readbacks=5\n");
 std::printf("ACE6 GPU CROSS BUFFER PASS source-bo=1 destination-bo=1 distinct-objects=1 source-preserved=1 destination-seed-distinct=1 full-destination-check=1 jobs=35 readbacks=5\n");
 std::printf("ACE6 GPU MEMORY ARITHMETIC PASS widths=32,64 elements=64 stages=2 sources=2,3 subtract=1 copy-dependent=1 chained=1 cpu-intermediate=0 jobs=35 readbacks=5\n");
 std::printf("ACE6 GPU REDUCTION PASS widths=32,64 elements=64 levels=6 packets-per-job=126 arithmetic-dependent=1 all-levels-checked=1 cpu-intermediate=0 jobs=35 readbacks=5\n");
 std::printf("ACE6 GPU BLOCKING ADMISSION PASS producers=2 burst-jobs=32 user-busy=0 user-retries=0 driver-wait=1 native-submit=1\n");
 std::printf("ACE6 GPU MULTI ROOT PASS jobs=35 roots=128 extra-writes=4410 copies=35 dependencies=33 chained=30 negative=3 word-checks=40960 retained-slots=32 historical-waits=10 older-dependencies=2 driver-auto=1 native-waits=15 completion-extensions=0 user-polls=0\n");
 for(unsigned n=0;n<2;++n){
  std::printf("ACE6 LEASE PROCESS QUEUE child=%u pid=%u jobs=%u busy=%u retried=%u fences=",
   n,closed[n].pid,closed[n].jobs,closed[n].busy,closed[n].retried);
  for(unsigned j=0;j<closed[n].jobs;++j)std::printf("%s%u",j?",":"",closed[n].fences[j]);
  std::printf("\n");
 }
 std::printf("ACE6 LEASE PROCESS PASS pids=%u,%u windows=%llx,%llx bytes=4194304 words=16384 independent-close=1 gpu-submit=1 jobs=%u first-fences=2,3 last-fence=%u busy=%u retried=%u gpu-words=%u burst-rounds=%u fair-overtake=1\n",
  ready[0].pid,ready[1].pid,(unsigned long long)ready[0].va,(unsigned long long)ready[1].va,
  Ace6LeasedProcessJobs,fences[2],busy,retried,closed[0].checks+closed[1].checks,Ace6LeasedBurstRounds);
 execl("/redwood/lib/ace6-leased-turnover-probe","/redwood/lib/ace6-leased-turnover-probe",static_cast<char *>(nullptr));
 return 11;
}
