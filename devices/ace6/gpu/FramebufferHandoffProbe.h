/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FRAMEBUFFER_HANDOFF_PROBE_H
#define ACE6_FRAMEBUFFER_HANDOFF_PROBE_H
#include "FramebufferClientWire.h"
/* Admission probe only. Valid SwapEnd is deliberately deferred until an
 * asynchronous presenter completion and lease handoff can both be proven. */
class Ace6FramebufferHandoffProbe final {
 uint32_t width_=0,height_=0,surface_=0,frames_=0;
 uint64_t last_swap_=0,word_checks_=0,hash_=0;
 bool failed_=false;
 bool frame(IOSurfaceRef rendered,uint64_t expected_hash){
  io_service_t service=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceMatching("IOMobileFramebuffer"));
  if(!service)return false;
  io_connect_t port=IO_OBJECT_NULL;
  const auto opened=IOServiceOpen(service,mach_task_self(),0,&port);IOObjectRelease(service);
  if(opened||!port)return false;
  bool ok=false;IOSurfaceRef alias=nullptr;bool locked=false;
  do {
   uint64_t mode[2]{};uint32_t count=2;
   if(IOConnectCallScalarMethod(port,Ace6FbGetDisplaySize,nullptr,0,mode,&count)||count!=2||
    !mode[0]||!mode[1]||mode[0]>16384||mode[1]>16384)break;
   if(frames_&&(mode[0]!=width_||mode[1]!=height_))break;
   width_=uint32_t(mode[0]);height_=uint32_t(mode[1]);
   uint64_t id=0;count=1;
   if(IOConnectCallScalarMethod(port,Ace6FbGetID,nullptr,0,&id,&count)||count!=1||id!=1)break;
   /* This request must fail before enqueueing; do not infer support from the
    * framebuffer's permissive fallback for unknown selectors. */
   uint8_t short_swap[Ace6FbSwapBytes-1]{};
   if(IOConnectCallStructMethod(port,Ace6FbSwapEnd,short_swap,sizeof short_swap,nullptr,nullptr)!=kIOReturnBadArgument)break;
   uint64_t swap=0;count=1;
   if(IOConnectCallScalarMethod(port,Ace6FbSwapBegin,nullptr,0,&swap,&count)||count!=1||swap<=last_swap_)break;
   /* Every successful Begin is cancelled, including a later validation error. */
   if(IOConnectCallScalarMethod(port,Ace6FbSwapCancel,&swap,1,nullptr,nullptr))break;
   last_swap_=swap;
   const uint32_t sid=IOSurfaceGetID(rendered);if(!sid||(frames_&&sid!=surface_))break;
   Ace6FramebufferSwap wire{};
   if(!Ace6FramebufferBuildSwap(&wire,swap,sid,uint32_t(IOSurfaceGetWidth(rendered)),
    uint32_t(IOSurfaceGetHeight(rendered)),width_,height_))break;
   alias=IOSurfaceLookup(sid);if(!alias||IOSurfaceGetID(alias)!=sid||
    IOSurfaceGetWidth(alias)!=1272||IOSurfaceGetHeight(alias)!=2800||
    IOSurfaceGetBytesPerRow(alias)!=5088||IOSurfaceGetAllocSize(alias)!=14270464)break;
   if(IOSurfaceLock(alias,kIOSurfaceLockReadOnly,nullptr))break;locked=true;
   const auto *p=static_cast<const volatile uint32_t *>(IOSurfaceGetBaseAddress(alias));if(!p)break;
   uint64_t hash=0xcbf29ce484222325ULL;
   for(size_t n=0;n<3561600;++n){uint32_t value=p[n];for(unsigned c=0;c<4;++c)hash=(hash^((value>>(c*8))&255))*0x100000001b3ULL;}
   if(hash!=expected_hash)break;
   for(size_t n=3561600;n<14270464/4;++n)if(p[n]!=0x5a5a5a5a){failed_=true;break;}
   if(failed_)break;
   surface_=sid;hash_=hash;word_checks_+=3561600;++frames_;ok=true;
  }while(false);
  if(locked&&IOSurfaceUnlock(alias,kIOSurfaceLockReadOnly,nullptr))ok=false;
  if(alias)CFRelease(alias);
  if(IOServiceClose(port))ok=false;
  return ok;
 }
public:
 bool verify(IOSurfaceRef rendered,uint64_t expected_hash){if(failed_||!frame(rendered,expected_hash)){failed_=true;return false;}return true;}
 bool record()const{
  if(failed_||frames_!=4||word_checks_!=14246400)return false;
  std::printf("ACE6 FRAMEBUFFER HANDOFF READY frames=4 width=%u height=%u surface=%u last-swap=%llu alias-pixels=%llu last-fnv=%llx malformed-rejected=4 cancelled=4 submitted=0 driver-auto=1\n",
   width_,height_,surface_,(unsigned long long)last_swap_,(unsigned long long)word_checks_,(unsigned long long)hash_);
  return true;
 }
};
#endif
