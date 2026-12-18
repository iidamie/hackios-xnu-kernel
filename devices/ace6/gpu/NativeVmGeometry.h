/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_GEOMETRY_H
#define ACE6_NATIVE_VM_GEOMETRY_H
#include <stdint.h>
/* Board-owned VA geometry, independent of the RAM allocation window. The wide
 * client area avoids the CP slices and 12 MiB GMEM aperture. Only immutable
 * command, shader and descriptor BOs need space in the private snapshot. */
enum {Ace6WideVmAperture=0x80000000u,Ace6WideClientStart=0x10000000u,
 Ace6WideClientBytes=0x40000000u,Ace6WideTableBytes=0x404000u,
 Ace6WideTablePages=1027u,Ace6WideSpanCapacity=81920u,
 Ace6FullMirrorBytes=0x20000000u,Ace6WidePrivateStart=0x30000000u,Ace6WidePrivateDelta=0x20000000u,
 /* UniXNU NativeAdrenoPublish.h gives the render server 1 GiB in a 2 GiB
  * aperture. Keep the board's admission probes and leased clients in place.
  * Only packed queues can use this layout, with a separate 128 MiB mirror. */
 Ace6WideAutoBytes=Ace6WideClientBytes,Ace6WideSnapshotBytes=0x08000000u,
 Ace6AdmissionStart=0x50000000u,Ace6AdmissionEnd=0x52000000u,
 Ace6LeasedWindowStart=0x54000000u,Ace6LeasedWindowEnd=0x56000000u,
 Ace6PackedPrivateStart=0x58000000u};
#ifdef __cplusplus
static_assert(Ace6WideClientStart+Ace6FullMirrorBytes<=Ace6WidePrivateStart,"client overlaps full mirror");
static_assert(Ace6WidePrivateStart+Ace6FullMirrorBytes<=Ace6AdmissionStart,"full mirror overlaps probes");
static_assert(Ace6WideClientStart+Ace6WideAutoBytes<=Ace6AdmissionStart,"renderer overlaps probes");
static_assert(Ace6AdmissionEnd<=Ace6LeasedWindowStart,"probes overlap leases");
static_assert(Ace6LeasedWindowEnd<=Ace6PackedPrivateStart,"leases overlap packed snapshot");
static_assert(Ace6PackedPrivateStart+Ace6WideSnapshotBytes<=Ace6WideVmAperture,"snapshot outside aperture");
static_assert(Ace6WideSpanCapacity*16384u>=Ace6WideAutoBytes+Ace6WideSnapshotBytes+
              (Ace6LeasedWindowEnd-Ace6LeasedWindowStart)+(Ace6AdmissionEnd-Ace6AdmissionStart)+0x100000u,
              "insufficient native16 spans for client, snapshot, leases, probes and CP");
struct Ace6ClientCommandWindow {uint32_t user_start=0,bytes=0,private_start=0;};
static inline bool Ace6ClientCommandWindowValid(const Ace6ClientCommandWindow &w,uint32_t packed_bytes=0){
 return w.bytes&&!((w.user_start|w.bytes|w.private_start|packed_bytes)&16383u)&&
  w.user_start>=Ace6WideClientStart&&w.private_start>=Ace6WideClientStart&&
  uint64_t(w.user_start)+w.bytes<=w.private_start&&
  uint64_t(w.private_start)+(packed_bytes?packed_bytes:w.bytes)<=Ace6WideVmAperture;
}
#endif
static inline int Ace6NativeVmGeometry(uint64_t leaves,uint32_t bytes,unsigned *l2,unsigned *l3){
 if(!l2||!l3||!((leaves==4096&&bytes==49152)||
   (leaves==Ace6WideVmAperture/4096&&bytes==Ace6WideTableBytes)))return 0;
 *l3=(unsigned)((leaves+511)/512);*l2=(*l3+511)/512;return 1;
}
#endif
