/* SPDX-License-Identifier: MIT */
/* The framebuffer/physical memory are software peers for testing the actual
 * IOKit acquire/map/session/retirement bridge. No panel or GPU runs here. */
#include "DisplayLease.h"
#include "DisplayClientWire.h"
struct HostDisplayDescriptor final:IOMemoryDescriptor {
 uint64_t getLength()override{return 65536;}
 uint64_t getPhysicalSegment(size_t offset,size_t *length,unsigned)override{
  CHECK(offset<65536);*length=65536-offset;return 0xfc800000+offset;
 }
};
static HostDisplayDescriptor host_display_memory;
static Ace6ScanoutLease host_display_lease;
static void *host_display_owner;
static unsigned host_display_submits,host_display_completes,host_display_ends;
static bool host_display_end_fail;
extern "C" int Ace6DisplayLeaseBegin(void *p,Ace6DisplayLeaseInfo *info){
 uint64_t sequence=0;Ace6ScanoutLease::Mode mode{0xfc800000,65536,65536,128,128,512};
 if(!host_display_lease.begin(p,mode,&sequence))return -1;
 host_display_owner=p;*info={sequence,mode,&host_display_memory};return 0;
}
extern "C" int Ace6DisplayLeaseImport(void *p,uint64_t s,uint64_t o,uint64_t n){return host_display_lease.import(p,s,o,n)?0:-1;}
extern "C" int Ace6DisplayLeaseSubmit(void *p,uint64_t s,uint64_t f){if(!host_display_lease.submit(p,s,f))return -1;++host_display_submits;return 0;}
extern "C" int Ace6DisplayLeaseComplete(void *p,uint64_t s,uint64_t f,int idle){if(!host_display_lease.complete(p,s,f,idle==1))return -1;++host_display_completes;return 0;}
extern "C" int Ace6DisplayLeaseUnimport(void *p,uint64_t s,int retired){return host_display_lease.unimport(p,s,retired==1)?0:-1;}
extern "C" int Ace6DisplayLeaseOwned(void *p,uint64_t s){return p==host_display_owner&&p&&s==host_display_lease.sequence()&&!host_display_lease.cpuMayWrite();}
extern "C" int Ace6DisplayLeaseEnd(void *p,uint64_t s,int revoked,int idle){
 if(host_display_end_fail||!host_display_lease.retire(p,s,revoked==1,idle==1)||!host_display_lease.restored(p,s,true))return -1;
 host_display_owner=nullptr;++host_display_ends;return 0;
}
