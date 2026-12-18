/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FRAMEBUFFER_CLIENT_WIRE_H
#define ACE6_FRAMEBUFFER_CLIENT_WIRE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Existing MiniIOMobileFramebuffer SwapEnd layout, not the diagnostic GPU
 * scanout lease. Serialization alone does not prove presentation or vblank. */
enum { Ace6FbSwapBegin=4, Ace6FbSwapEnd=5, Ace6FbSwapWait=6,
 Ace6FbGetID=7, Ace6FbGetDisplaySize=8, Ace6FbSwapCancel=52,
 Ace6FbSwapBytes=0x46c };
struct Ace6FramebufferSwap { uint8_t bytes[Ace6FbSwapBytes]; };
static_assert(sizeof(Ace6FramebufferSwap)==0x46c,"Darwin framebuffer swap wire");
inline bool Ace6FramebufferBuildSwap(Ace6FramebufferSwap *out,uint64_t swap,
 uint32_t surface,uint32_t source_width,uint32_t source_height,
 uint32_t display_width,uint32_t display_height){
 if(!out)return false;
 memset(out,0,sizeof *out);
 if(!swap||swap>UINT32_MAX||!surface||!source_width||!source_height||
  !display_width||!display_height||source_width>16384||source_height>16384||
  display_width>16384||display_height>16384)return false;
 const uint32_t id=uint32_t(swap),enabled=1;
 const int32_t src[4]={0,0,int32_t(source_width),int32_t(source_height)};
 const int32_t dst[4]={0,0,int32_t(display_width),int32_t(display_height)};
 memcpy(out->bytes+0x50,&id,4);memcpy(out->bytes+0x54,&surface,4);
 memcpy(out->bytes+0x64,src,sizeof src);memcpy(out->bytes+0xa4,&enabled,4);
 memcpy(out->bytes+0xc4,dst,sizeof dst);memcpy(out->bytes+0x104,&enabled,4);
 return true;
}
#endif
