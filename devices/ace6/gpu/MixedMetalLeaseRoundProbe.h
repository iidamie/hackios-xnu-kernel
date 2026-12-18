// SPDX-License-Identifier: MIT
// Device-side coordination only. Real Turnip trace records must prove Busy;
// the scheduling delay is never accepted as evidence by itself.
#pragma once
#include <spawn.h>
#include <poll.h>
#include <sys/wait.h>
#include <cerrno>
extern char **environ;
struct Ace6MixedMessage { uint32_t pid,stage,fence,words; };
static bool ace6_mixed_transfer(int fd,void *data,size_t bytes,bool sending){
 auto *p=static_cast<unsigned char *>(data);
 while(bytes){
  pollfd descriptor{fd,short(sending?POLLOUT:POLLIN),0};
  int ready;do{ready=poll(&descriptor,1,5000);}while(ready<0&&errno==EINTR);
  if(ready!=1||!(descriptor.revents&(sending?POLLOUT:POLLIN)))return false;
  ssize_t n=sending?write(fd,p,bytes):read(fd,p,bytes);
  if(n<0&&errno==EINTR)continue;if(n<=0)return false;p+=n;bytes-=size_t(n);
 }return true;
}
struct Ace6MixedMetalLeaseRoundProbe {
 struct Trace {
  uint64_t ns;uint32_t seq,fence,sync_wait_us,call_us,space_wait_us;
  uint16_t busy;uint8_t chunks,buffers;
 };
 static_assert(sizeof(Trace)==32,"Turnip submit trace ABI");
 using Read=uint32_t(*)(uint32_t,Trace *,uint32_t,uint32_t *);
 pid_t child=0;int commands=-1,replies=-1;Ace6MixedMessage result{};
 uint32_t busy=0,wait_us=0,metal_fence=0,round=0;
 bool begin(unsigned frame){
  if(frame>=4)return false;round=frame;
  int cmd[2],reply[2];if(pipe(cmd)||pipe(reply))return false;
  char a[24],b[24],f[24];std::snprintf(f,sizeof f,"%u",round);std::snprintf(a,sizeof a,"%d",cmd[0]);std::snprintf(b,sizeof b,"%d",reply[1]);
  const char *path="/redwood/lib/ace6-mixed-lease-probe";
  char *args[]={const_cast<char *>(path),a,b,f,nullptr};
  posix_spawn_file_actions_t actions;
  if(posix_spawn_file_actions_init(&actions))return false;
  posix_spawn_file_actions_addclose(&actions,cmd[1]);
  posix_spawn_file_actions_addclose(&actions,reply[0]);
  const int status=posix_spawn(&child,path,&actions,nullptr,args,environ);
  posix_spawn_file_actions_destroy(&actions);close(cmd[0]);close(reply[1]);
  commands=cmd[1];replies=reply[0];
  if(status||!ace6_mixed_transfer(replies,&result,sizeof result,false)||
   result.pid!=uint32_t(child)||result.stage!=1||result.fence!=54+3*round)return false;
  Ace6MixedMessage go{};go.stage=2;
  return ace6_mixed_transfer(commands,&go,sizeof go,true);
 }
 bool finish(void *library){
  Ace6MixedMessage done{};
  if(!ace6_mixed_transfer(replies,&done,sizeof done,false)||done.pid!=uint32_t(child)||
   done.stage!=3||done.fence!=54+3*round||done.words!=4096)return false;
  int status=0;pid_t ended=0;
  for(unsigned polls=0;polls<5000&&!ended;++polls){
   ended=waitpid(child,&status,WNOHANG);if(!ended&&usleep(1000))return false;
  }
  if(ended!=child||!WIFEXITED(status)||WEXITSTATUS(status))return false;
  close(commands);close(replies);commands=replies=-1;
  auto read=reinterpret_cast<Read>(dlsym(library,"tu_darwin_submit_ring_read"));if(!read)return false;
  Trace rows[16]{};uint32_t newest=0;const unsigned count=read(0,rows,16,&newest);
  unsigned matches=0;
  for(unsigned n=0;n<count;++n)if(rows[n].fence==55+3*round){
   if(!rows[n].busy||!rows[n].space_wait_us||rows[n].chunks!=1)return false;
   ++matches;busy=rows[n].busy;wait_us=rows[n].space_wait_us;metal_fence=rows[n].fence;
  }
  if(matches!=1)return false;result=done;return true;
 }
 void record()const{
  std::printf("ACE6 MIXED METAL LEASE PASS round=%u child=%u leased-fence=%u metal-fence=%u jobs=1 words=%u turnip-busy=%u wait-us=%u independent-close=1 driver-auto=1\n",
   round,result.pid,result.fence,metal_fence,result.words,busy,wait_us);
 }
};
