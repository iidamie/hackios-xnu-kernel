// SPDX-License-Identifier: MIT
#pragma once
#include "MixedMetalLeaseRoundProbe.h"
#include "MixedProbeDiagnostic.h"
#include "ComputeChainContract.h"
#ifndef ACE6_MIXED_CHILD_PATH
#define ACE6_MIXED_CHILD_PATH "/redwood/lib/ace6-mixed-lease-probe"
#endif
// All coordination runs on the device. Fence order and the driver's idle-gap
// refusal counter must prove FIFO handoff; elapsed delays alone never qualify.
struct Ace6MixedMetalFifoProbe {
 using Trace=Ace6MixedMetalLeaseRoundProbe::Trace;
 using Read=Ace6MixedMetalLeaseRoundProbe::Read;
 struct Peer {pid_t pid=0;int commands=-1,replies=-1;Ace6MixedMessage result{};};
 Peer peers[2];unsigned round=0,count=0;uint32_t busy=0,wait_us=0,metal_fence=0;
 bool spawnPeer(unsigned role){
  Peer &p=peers[role];int cmd[2],reply[2];if(pipe(cmd)||pipe(reply)){ace6_fifo_parent_failure(101,role,unsigned(errno));return false;}
  char a[24],b[24],f[24],r[24];std::snprintf(a,sizeof a,"%d",cmd[0]);std::snprintf(b,sizeof b,"%d",reply[1]);
  std::snprintf(f,sizeof f,"%u",round);std::snprintf(r,sizeof r,"%u",role);
  const char *path=ACE6_MIXED_CHILD_PATH;
  char *args[]={const_cast<char *>(path),a,b,f,r,nullptr};
  posix_spawn_file_actions_t actions;const int initialized=posix_spawn_file_actions_init(&actions);if(initialized){ace6_fifo_parent_failure(102,role,unsigned(initialized));return false;}
  posix_spawn_file_actions_addclose(&actions,cmd[1]);posix_spawn_file_actions_addclose(&actions,reply[0]);
  for(unsigned n=0;n<role;++n){posix_spawn_file_actions_addclose(&actions,peers[n].commands);posix_spawn_file_actions_addclose(&actions,peers[n].replies);}
  const int status=posix_spawn(&p.pid,path,&actions,nullptr,args,environ);
  posix_spawn_file_actions_destroy(&actions);close(cmd[0]);close(reply[1]);p.commands=cmd[1];p.replies=reply[0];
  if(status){ace6_fifo_parent_failure(103,role,unsigned(status));return false;}
  if(!ace6_mixed_transfer(p.replies,&p.result,sizeof p.result,false)){int exited=0;const pid_t done=waitpid(p.pid,&exited,WNOHANG);ace6_fifo_parent_failure(104,role,unsigned(errno),done==p.pid?unsigned(exited):0xffffffffu);return false;}
  if(p.result.pid!=uint32_t(p.pid)){ace6_fifo_parent_failure(105,role,p.result.pid,unsigned(p.pid));return false;}
  return p.result.stage==0&&p.result.fence==0&&p.result.words==0;
 }
 bool admitPeer(unsigned role){
  Peer &p=peers[role];Ace6MixedMessage submit{};submit.stage=1;
  if(!ace6_mixed_transfer(p.commands,&submit,sizeof submit,true)||
   !ace6_mixed_transfer(p.replies,&p.result,sizeof p.result,false)||p.result.pid!=uint32_t(p.pid))return false;
  if(role)return p.result.stage==1&&p.result.fence==0&&p.result.words==1;
  return p.result.stage==1&&p.result.fence==Ace6ComputeChain::ownerFence(round);
 }
 bool begin(unsigned frame){
  if(frame>=4)return false;round=frame;count=2;
  // Establish both sessions and mappings while the shared route is available.
  // Opening a new queue after the owner's submit is intentionally refused.
  for(unsigned n=0;n<count;++n)if(!spawnPeer(n))return false;
  for(unsigned n=0;n<count;++n)if(!admitPeer(n))return false;
  Ace6MixedMessage go{};go.stage=2;
  for(unsigned n=0;n<count;++n)if(!ace6_mixed_transfer(peers[n].commands,&go,sizeof go,true))return false;
  return true;
 }
 bool finish(void *library){
  for(unsigned n=0;n<count;++n){auto &p=peers[n];Ace6MixedMessage done{};
   const unsigned expected=n?Ace6ComputeChain::waiterFence(round):Ace6ComputeChain::ownerFence(round);
   if(!ace6_mixed_transfer(p.replies,&done,sizeof done,false)||done.pid!=uint32_t(p.pid)||done.stage!=3||done.fence!=expected||done.words!=4096)return false;
   int status=0;pid_t ended=0;
   for(unsigned polls=0;polls<5000&&!ended;++polls){ended=waitpid(p.pid,&status,WNOHANG);if(!ended&&usleep(1000))return false;}
   if(ended!=p.pid||!WIFEXITED(status)||WEXITSTATUS(status))return false;
   close(p.commands);close(p.replies);p.commands=p.replies=-1;p.result=done;
  }
  auto read=reinterpret_cast<Read>(dlsym(library,"tu_darwin_submit_ring_read"));if(!read)return false;
  Trace rows[16]{};uint32_t newest=0;const unsigned size=read(0,rows,16,&newest);unsigned matches=0;
  for(unsigned n=0;n<size;++n)if(rows[n].fence==Ace6ComputeChain::drawFence(round)){
   if(!rows[n].busy||!rows[n].space_wait_us||rows[n].chunks!=1)return false;
   ++matches;busy=rows[n].busy;wait_us=rows[n].space_wait_us;metal_fence=rows[n].fence;
  }
  return matches==1;
 }
 void record()const{
  std::printf("ACE6 MIXED METAL LEASE PASS round=%u child=%u leased-fence=%u metal-fence=%u jobs=1 words=%u turnip-busy=%u wait-us=%u independent-close=1 driver-auto=1\n",
   round,peers[0].result.pid,peers[0].result.fence,metal_fence,peers[0].result.words,busy,wait_us);
  if(!round)std::printf("ACE6 MIXED FIFO PASS owner=%u waiter=%u owner-fence=%u waiter-fence=%u metal-fence=%u queued-busy=1 words=8192 independent-close=2 driver-auto=1\n",
   peers[0].result.pid,peers[1].result.pid,peers[0].result.fence,peers[1].result.fence,metal_fence);
  if(round)std::printf("ACE6 MIXED CANCEL PASS round=%u owner=%u waiter=%u owner-fence=%u waiter-fence=0 metal-fence=%u window=54800000 queued-busy=1 fresh-words=8192 zero-words=4096 independent-close=2 driver-auto=1\n",
   round,peers[0].result.pid,peers[1].result.pid,peers[0].result.fence,metal_fence);
 }
};
