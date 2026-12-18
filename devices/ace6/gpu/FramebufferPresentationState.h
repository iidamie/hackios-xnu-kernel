/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FRAMEBUFFER_PRESENTATION_STATE_H
#define ACE6_FRAMEBUFFER_PRESENTATION_STATE_H
#include <stdint.h>
/* All transitions require the framebuffer swap lock. No pointer to a user
 * client or task survives close. An abandoned queued request retains its slot
 * until the presenter drops its IOSurface references and completes it. */
enum { Ace6FbTrackedOpenType=0x46425032u, Ace6FbCompletionQuery=0x7200 };
class Ace6FramebufferPresentationState final {
public:
 enum Phase : uint32_t { Empty, Reserved, Queued, Done, Failed, Abandoned };
 uint64_t owner=0;uint32_t swap=0,surface=0;Phase phase=Empty;
 uint32_t samples=0,matched=0;uint64_t hash=0;
 bool begin(uint64_t client,uint32_t token){
  if(!client||!token||phase==Queued||phase==Abandoned||(owner&&owner!=client))return false;
  owner=client;swap=token;surface=samples=matched=0;hash=0;phase=Reserved;return true;
 }
 bool owns(uint64_t client,uint32_t token)const{return client&&owner==client&&swap==token;}
 bool enqueue(uint64_t client,uint32_t token,uint32_t sid,bool cpu_may_write,bool room){
  if(!owns(client,token)||phase!=Reserved||!sid||!cpu_may_write||!room)return false;
  surface=sid;phase=Queued;return true;
 }
 bool cancel(uint64_t client,uint32_t token){
  if(!owns(client,token)||phase==Queued||phase==Abandoned)return false;
  clear();return true;
 }
 void close(uint64_t client){if(owner!=client||!client)return;if(phase==Queued)phase=Abandoned;else if(phase!=Abandoned)clear();}
 bool complete(uint32_t token,bool wrote,uint32_t checks,uint32_t equal,uint64_t fnv){
  if(swap!=token||(phase!=Queued&&phase!=Abandoned))return false;
  if(phase==Abandoned){clear();return true;}
  samples=checks;matched=equal;hash=fnv;phase=wrote&&checks==16&&equal==checks&&fnv?Done:Failed;return true;
 }
private:
 void clear(){owner=0;swap=surface=samples=matched=0;hash=0;phase=Empty;}
};
#endif
