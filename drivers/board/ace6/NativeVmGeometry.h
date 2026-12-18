/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_GEOMETRY_H
#define ACE6_NATIVE_VM_GEOMETRY_H
#include <stdint.h>
/* Board-owned VA geometry, independent of the RAM allocation window. The wide
 * client area avoids the CP slices and 12 MiB GMEM aperture. A separate upper
 * range is left for future private command snapshots; no mapping is implied. */
enum {Ace6WideVmAperture=0x80000000u,Ace6WideClientStart=0x10000000u,
 Ace6WideClientBytes=0x20000000u,Ace6WideTableBytes=0x404000u,
 Ace6WideTablePages=1027u,Ace6WideSpanCapacity=65536u,Ace6WideAutoBytes=0x10000000u,
 Ace6WidePrivateStart=0x30000000u,Ace6WidePrivateDelta=0x20000000u};
#ifdef __cplusplus
struct Ace6ClientCommandWindow {uint32_t user_start=0,bytes=0,private_start=0;};
static inline bool Ace6ClientCommandWindowValid(const Ace6ClientCommandWindow &w){
 return w.bytes&&!((w.user_start|w.bytes|w.private_start)&16383u)&&
  w.user_start>=Ace6WideClientStart&&w.private_start>=Ace6WideClientStart&&
  uint64_t(w.user_start)+w.bytes<=w.private_start&&
  uint64_t(w.private_start)+w.bytes<=Ace6WideVmAperture;
}
#endif
static inline int Ace6NativeVmGeometry(uint64_t leaves,uint32_t bytes,unsigned *l2,unsigned *l3){
 if(!l2||!l3||!((leaves==4096&&bytes==49152)||
   (leaves==Ace6WideVmAperture/4096&&bytes==Ace6WideTableBytes)))return 0;
 *l3=(unsigned)((leaves+511)/512);*l2=(*l3+511)/512;return 1;
}
#endif
