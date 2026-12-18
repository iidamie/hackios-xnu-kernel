// SPDX-License-Identifier: MIT
#define main Ace6TurnoverUnusedMain
#include "leased-turnover-probe.cpp"
#undef main
#include <spawn.h>
#include <sys/wait.h>
#include <cstdlib>
#include "LeasedWorkloadContract.h"
extern char **environ;
struct ExitMessage {uint64_t window,fence;uint32_t pid;};
static bool dataIntact(const Port &p,uint32_t value){
 __sync_synchronize();const auto *words=reinterpret_cast<const volatile uint32_t *>(p.address[1]);
 for(unsigned n=0;n<4096;++n)if(words[n]!=(n?0:value))return false;
 return true;
}
int main(int argc,char **argv){
 setvbuf(stdout,nullptr,_IONBF,0);
 if(argc==6){
  const int fd=std::atoi(argv[2]),gate=std::atoi(argv[4]);
  const unsigned round=unsigned(std::atoi(argv[3]));const uint64_t survivor=std::strtoull(argv[5],nullptr,16);
  Port p;uint64_t fence=0;
  if(round>=Ace6LeasedExitRounds||!p.open()||p.info.va_start==survivor)_exit(11);
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};NativeAdrenoAbiBoMapReply mapped{};
  if(call(p.c,2,&alloc,sizeof alloc,&bo,sizeof bo))_exit(12);
  NativeAdrenoAbiBoMap wrong{bo.handle,survivor,3,0,2,0};NativeAdrenoAbiBoFree free{bo.handle};
  if(call(p.c,3,&wrong,sizeof wrong,&mapped,sizeof mapped)!=kIOReturnBadArgument||call(p.c,4,&free,sizeof free,nullptr,0))_exit(13);
  if(p.submit(0xa1730000+round,&fence)||fence!=39+2*round)_exit(14);
  ExitMessage m{p.info.va_start,fence,unsigned(getpid())};
  if(write(fd,&m,sizeof m)!=sizeof m)_exit(15);
  unsigned signal=0;if(read(gate,&signal,sizeof signal)!=sizeof signal||signal!=1)_exit(16);
  // Survivor has registered its waiting queue. No user completion or close.
  _exit(0);
 }
 auto fail=[](const char *where){std::printf("ACE6 LEASE EXIT FAILED stage=%s\n",where);return 1;};
 Port survivor;if(!survivor.open()||survivor.info.va_start!=0x54000000)return fail("survivor-open");
 const uint32_t survivorPid=unsigned(getpid());uint32_t value=0;
 uint32_t pids[Ace6LeasedExitRounds]{};unsigned totalBusy=0;
 for(unsigned round=0;round<Ace6LeasedExitRounds;++round){
  int pipes[2]{},gate[2]{};if(pipe(pipes)||pipe(gate))return fail("pipe");
  char fd[16]{},number[16]{},control[16]{},window[24]{};
  std::snprintf(fd,sizeof fd,"%d",pipes[1]);std::snprintf(number,sizeof number,"%u",round);
  std::snprintf(control,sizeof control,"%d",gate[0]);std::snprintf(window,sizeof window,"%llx",(unsigned long long)survivor.info.va_start);
  char *args[]={argv[0],const_cast<char *>("--child"),fd,number,control,window,nullptr};
  posix_spawn_file_actions_t actions;if(posix_spawn_file_actions_init(&actions))return fail("actions");
  posix_spawn_file_actions_addclose(&actions,pipes[0]);posix_spawn_file_actions_addclose(&actions,gate[1]);
  pid_t child=0;const int spawned=posix_spawn(&child,argv[0],&actions,nullptr,args,environ);
  posix_spawn_file_actions_destroy(&actions);close(pipes[1]);close(gate[0]);if(spawned)return fail("spawn");
  ExitMessage m{};if(read(pipes[0],&m,sizeof m)!=sizeof m||m.pid!=unsigned(child)||m.window!=0x54800000||m.fence!=39+2*round)return fail("message");
  for(unsigned j=0;j<round;++j)if(pids[j]==m.pid)return fail("pid-reuse");
  pids[round]=m.pid;close(pipes[0]);
  if(!dataIntact(survivor,value))return fail("survivor-before-exit");
  const uint32_t nextValue=0xb1730000+round;uint64_t fence=0;
  if(survivor.submit(nextValue,&fence)!=kIOReturnBusy)return fail("queued-before-exit");
  ++totalBusy;
  unsigned signal=1;if(write(gate[1],&signal,sizeof signal)!=sizeof signal)return fail("gate");close(gate[1]);
  int status=0;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return fail("waitpid");
  if(!dataIntact(survivor,value))return fail("survivor-after-exit");
  NativeAdrenoAbiDeviceInfo live{};
  if(call(survivor.c,15,nullptr,0,&live,sizeof live)||live.va_start!=survivor.info.va_start||live.va_size!=survivor.info.va_size)return fail("survivor-live");
  NativeAdrenoAbiSubmit invalid{};NativeAdrenoAbiSubmitReply denied{};bool rejected=false;
  for(unsigned n=0;n<256;++n){
   const auto result=call(survivor.c,5,&invalid,sizeof invalid,&denied,sizeof denied);
   if(result==kIOReturnUnsupported){rejected=true;break;}
   if(result!=kIOReturnBusy)return fail("reject-without-poison");++totalBusy;usleep(1000);
  }
  if(!rejected)return fail("reject-timeout");
  bool submitted=false;
  for(unsigned n=0;n<256;++n){
   const auto result=survivor.submit(nextValue,&fence);
   if(!result){submitted=true;break;}if(result!=kIOReturnBusy)return fail("survivor-submit");
   ++totalBusy;usleep(1000);
  }
  if(!submitted||fence!=40+2*round||!survivor.wait(fence,nextValue))return fail("survivor-complete");
  value=nextValue;
  std::printf("ACE6 LEASE EXIT ROUND round=%u child=%u window=54800000 survivor=%u survivor-window=54000000 jobs=2 fences=%u,%u child-no-wait=1 survivor-words=12288 reused=1 rejected-before-success=1 queued-before-exit=1\n",round,m.pid,survivorPid,39+2*round,40+2*round);
 }
 if(!survivor.close())return fail("survivor-close");
 std::printf("ACE6 LEASE EXIT PASS rounds=4 jobs=8 first-fence=39 last-fence=46 child-no-wait=4 survivor=%u survivor-words=49152 zero-words=40960 reused=4 rejected-before-success=4 queued-before-exit=4 busy=%u\n",survivorPid,totalBusy);
 execl("/redwood/lib/ace6-metal-system-probe","/redwood/lib/ace6-metal-system-probe",static_cast<char *>(nullptr));
 return fail("exec");
}
