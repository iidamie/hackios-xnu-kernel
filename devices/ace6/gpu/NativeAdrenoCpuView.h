/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_ADRENO_CPU_VIEW_H
#define ACE6_NATIVE_ADRENO_CPU_VIEW_H
#include "NativeAdrenoMemory.h"
/* Build a CPU mapping view over every native page owned by a BO.
 * GPU spans intentionally keep the ABI's 4 KiB granularity. */
static inline int Ace6NativeAdrenoCpuView(const NativeAdrenoMemory *memory,
 const NativeAdrenoPhysicalSpan **spans,size_t *count,size_t *bytes)
{
 if(spans)*spans=nullptr;
 if(count)*count=0;
 if(bytes)*bytes=0;
 if(!memory||!spans||!count||!bytes||!memory->backed()||!memory->mapping()||
  memory->quarantined()||memory->imported()||memory->scanout()||
  !memory->bytes()||(memory->bytes()&4095))return -1;
 const size_t n=memory->cpuSpanCount(),total=memory->cpuViewBytes();
 const auto *p=memory->cpuSpans();
 if(!n||!p||!total||(total&16383))return -1;
 size_t covered=0;
 for(size_t i=0;i<n;++i){
  if(p[i].offset!=covered||!p[i].bytes||(p[i].physical&16383)||
   (p[i].bytes&16383)||p[i].physical>UINT64_MAX-p[i].bytes||
   covered>total||p[i].bytes>total-covered)return -1;
  covered+=p[i].bytes;
 }
 if(covered!=total||memory->bytes()>total)return -1;
 *spans=p;*count=n;*bytes=total;return 0;
}
#endif
