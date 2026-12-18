/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
static inline int Ace6GccQueryFormat(unsigned page,const uint32_t v[7],char *out,unsigned bytes)
{
    if(!v||!out||!bytes||bytes>56||page>3)return 0;
    int n=-1;
    if(page==0)n=snprintf(out,bytes,"p=%u h=%u own=%x bor=%x rc=%d c=%u",v[0],v[1],v[2],v[3],(int32_t)v[4],v[5]);
    if(page==1)n=snprintf(out,bytes,"b=%x on=%x off=%x v=%x w=%x",v[0],v[1],v[2],v[3],v[4]);
    if(page==2)n=snprintf(out,bytes,"add=%x bor=%x l=%x b=%x q=%x",v[0],v[1],v[2],v[3],v[4]);
    if(page==3)n=snprintf(out,bytes,"peer=%x waits=%x seq=%x r=%x",v[4],v[0],v[1],v[2]);
    return n>=0&&(unsigned)n<bytes;
}
