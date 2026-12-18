/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
/* Best-effort saved-state observations only. No cross-field atomicity or
 * hardware completion is implied; these values never authorize cleanup. */
static inline int Ace6GpuDiagnosticFormat(unsigned page,const uint32_t v[4],char *out,unsigned bytes)
{
 if(page<4||page>158||!v||!out||!bytes||bytes>56)return 0;
 int n=snprintf(out,bytes,"a=%x b=%x c=%x d=%x",v[0],v[1],v[2],v[3]);
 return n>=0&&(unsigned)n<bytes;
}
