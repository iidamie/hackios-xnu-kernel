/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SMMU_ADAPTER_H
#define ACE6_NATIVE_VM_SMMU_ADAPTER_H
#include "NativeVmBinding.h"
/* Policy for the native VM's existing, owned CB0. It does not program roots,
 * enable a bank, route streams, power hardware or clear fault status. The
 * platform supplies its real MMIO and exclusive diagnostic-thread lease.
 * Binding this policy alone neither acquires that lease nor proves hardware. */
struct Ace6NativeVmAccess {
 void *cookie;const ArmSmmu4KIo *raw;
 int (*thread)(void *);
 int (*owned)(void *,uint64_t,size_t);
 /* Fresh exclusive ownership and no live walker may refer to this new pool. */
 int (*inactive)(void *,uint64_t,size_t);
 int (*masters_stopped)(void *);
 int (*roots_retired)(void *,uint64_t);
};
struct Ace6NativeVmSmmuReport {
 unsigned bound,live_checks,denied,reads,writes32,writes64,barriers;
 unsigned fault_calls,faulted,fault_failed;
 uint32_t last_offset,last_value;
};
class Ace6NativeVmSmmuAdapter final {
 Ace6NativeVmAccess access_{};ArmSmmu4KIo io_{};NativeAdrenoSmmuProgrammer programmer_{};
 ArmSmmu4KContextImage want_{};Ace6NativeVmSmmuReport report_{};
 uint64_t table_pa_=0,aperture_=0;size_t table_bytes_=0;
 bool configured_=false;
 bool owner()const{return report_.bound&&access_.thread(access_.cookie)==1&&
  access_.owned(access_.cookie,table_pa_,table_bytes_)==1;}
 int deny(){report_.denied++;return -1;}
 int read(size_t off,uint32_t *value){
  if(!value||off>0x3fffc||(off&3))return -1;
  report_.last_offset=(uint32_t)off;report_.reads++;
  const int rc=access_.raw->read32(access_.raw->cookie,off,value);
  if(!rc)report_.last_value=*value;return rc;
 }
 static bool routes(unsigned bank,const ArmSmmu4KStream *s,size_t n){
  return bank==0&&s&&n==2&&s[0].slot==0&&s[0].sid==0&&s[1].slot==3&&s[1].sid==1;
 }
 static int tlbRead(void *p,size_t off,uint32_t *v){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||!v||
   (off!=0x207f4&&off!=0x20058&&off!=0x20060&&off!=0x20064&&off!=0x20068))return s.deny();
  return s.read(off,v);
 }
 static int tlbWrite32(void *p,size_t off,uint32_t value){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||!((off==0x20610&&value==1)||
   (off==0x207f0&&value==UINT32_MAX)))return s.deny();
  s.report_.writes32++;return s.access_.raw->write32(s.access_.raw->cookie,off,off==0x207f0?1:value);
 }
 static int tlbWrite64(void *p,size_t off,uint64_t value){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||off!=0x20620||
   (value>>48)!=1||(value&UINT64_C(0x0000ffff00000000))||
   (value&UINT64_C(0xffffffff))>=s.aperture_/4096)return s.deny();
  s.report_.writes64++;return s.access_.raw->write64(s.access_.raw->cookie,off,value);
 }
 static int barrier(void *p){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls)return s.deny();
  s.report_.barriers++;return s.access_.raw->barrier(s.access_.raw->cookie);
 }
 static IOReturn verify(void *p,unsigned bank,const ArmSmmu4KStream *streams,size_t count){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return routes(bank,streams,count)&&s.live(s.table_pa_,s.table_bytes_)?kIOReturnSuccess:kIOReturnNotReady;
 }
 static IOReturn fault(void *p,unsigned bank,const ArmSmmu4KStream *streams,size_t count){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!routes(bank,streams,count)||!s.owner()||s.report_.fault_calls)return kIOReturnNotReady;
  s.report_.fault_calls=1;
  for(unsigned i=0;i<2;++i){const unsigned slot=i?3:0;uint32_t smr=0,value=0;
   if(s.read(0x800+4*slot,&smr)||s.read(0xc00+4*slot,&value)||
    smr!=(0x80000000u|(i?1u:0u))||
    ((value&0x030303ff)!=0x300&&(value&0x030303ff)!=0x20300)){s.report_.fault_failed=1;continue;}
   if((value&0x030303ff)!=0x20300){s.report_.writes32++;
    if(s.access_.raw->write32(s.access_.raw->cookie,0xc00+4*slot,0x20300)){s.report_.fault_failed=1;continue;}}
   if(s.access_.raw->barrier(s.access_.raw->cookie)||s.read(0xc00+4*slot,&value)||
    (value&0x030303ff)!=0x20300)s.report_.fault_failed=1;else s.report_.faulted|=1u<<i;
  }
  return !s.report_.fault_failed&&s.report_.faulted==3?kIOReturnSuccess:kIOReturnIOError;
 }
 static int proofLive(void *p,uint64_t pa,size_t bytes){return static_cast<Ace6NativeVmSmmuAdapter *>(p)->live(pa,bytes)?1:0;}
 static int proofInactive(void *p,uint64_t pa,size_t bytes){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return s.configured_&&!s.report_.bound&&pa==s.table_pa_&&bytes==s.table_bytes_&&
   s.access_.thread(s.access_.cookie)==1&&s.access_.owned(s.access_.cookie,pa,bytes)==1&&s.access_.inactive(s.access_.cookie,pa,bytes)==1;
 }
 static int proofStop(void *p){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return s.owner()&&s.access_.masters_stopped(s.access_.cookie)==1;}
 static int proofRoots(void *p,uint64_t pa){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||pa!=s.table_pa_||s.access_.roots_retired(s.access_.cookie,pa)!=1)return 0;
  const unsigned offsets[]={0x20000,0x20020,0x20024,0x20028,0x2002c};
  for(unsigned off:offsets){uint32_t v=1;if(s.read(off,&v)||v)return 0;}
  const unsigned slots[]={0,3};
  for(unsigned slot:slots){uint32_t v=0;if(s.read(0xc00+4*slot,&v)||(v&0x030303ff)!=0x20300)return 0;}
  return 1;
 }
public:
 Ace6NativeVmSmmuAdapter()=default;
 Ace6NativeVmSmmuAdapter(const Ace6NativeVmSmmuAdapter&)=delete;
 Ace6NativeVmSmmuAdapter&operator=(const Ace6NativeVmSmmuAdapter&)=delete;
 int prepareAccess(const Ace6NativeVmAccess &access,uint64_t pa,size_t bytes,uint64_t aperture){
  if(configured_||!pa||!bytes||((pa|bytes)&16383)||pa>=(UINT64_C(1)<<36)||
   bytes>(UINT64_C(1)<<36)-pa||!aperture||(aperture&4095)||aperture>(UINT64_C(1)<<32)||
   !access.raw||access.raw->register_bytes!=0x40000||!access.raw->read32||!access.raw->write32||
   !access.raw->write64||!access.raw->barrier||!access.thread||!access.owned||!access.inactive||
   !access.masters_stopped||!access.roots_retired)return -1;
  access_=access;table_pa_=pa;table_bytes_=bytes;aperture_=aperture;configured_=true;return 0;
 }
 int bind(const Ace6NativeVmAccess &access,const ArmSmmu4KContextConfig *c,uint64_t pa,size_t bytes,uint64_t aperture,uint32_t id1){
  if(!configured_||access.cookie!=access_.cookie||access.raw!=access_.raw||
   pa!=table_pa_||bytes!=table_bytes_||aperture!=aperture_||
   report_.bound||!c||!c->lower||!c->lower_tables||c->upper||c->upper_tables||
   c->asid!=1||c->coherent_walk||c->stall_on_fault||c->continue_after_fault||
   c->lower->input_bits!=39||c->lower->output_bits!=36||c->lower->table_physical!=pa||
   !pa||!bytes||((pa|bytes)&16383)||!aperture||(aperture&4095)||aperture>(UINT64_C(1)<<32)||
   !access.raw||access.raw->register_bytes!=0x40000||!access.raw->read32||!access.raw->write32||
   !access.raw->write64||!access.raw->barrier||!access.thread||!access.owned||
   !access.masters_stopped||!access.roots_retired||ArmSmmu4KEncodeContext(c,&want_))return -1;
  want_.tcr&=~(3u<<30);want_.ttbr1=0;want_.sctlr=0x27;want_.mair0=0xf404ff44;
  io_={this,0x40000,tlbRead,nullptr,tlbWrite32,tlbWrite64,barrier};
  programmer_={this,&io_,c->id0,id1,c->id2,nullptr,nullptr,nullptr,verify,fault,nullptr,true};
  report_.bound=1;return 0;
 }
 bool live(uint64_t pa,size_t bytes){
  report_.live_checks++;if(!owner()||report_.fault_calls||pa!=table_pa_||bytes!=table_bytes_)return false;
  const unsigned offs[]={0x1000,0x1800,0x20000,0x20010,0x20030,0x20038,0x2003c,0x20020,0x20024,0x20028,0x2002c};
  const uint32_t expected[]={want_.cbar,want_.cba2r,want_.sctlr,want_.tcr2,want_.tcr,want_.mair0,want_.mair1,
   (uint32_t)want_.ttbr0,(uint32_t)(want_.ttbr0>>32),0,0};
  for(unsigned i=0;i<sizeof offs/sizeof *offs;++i){uint32_t value=0;if(read(offs[i],&value))return false;
   if(offs[i]==0x20010){if((value^expected[i])&~(value&~expected[i]&0x60u))return false;}
   else if(value!=expected[i])return false;
  }
  for(unsigned i=0;i<2;++i){const unsigned slot=i?3:0;uint32_t smr=0,s2cr=0;
   if(read(0x800+slot*4,&smr)||read(0xc00+slot*4,&s2cr)||
    smr!=(0x80000000u|(i?1u:0u))||(s2cr&0x030303ff)!=0x300)return false;
  }return true;
 }
 Ace6NativeVmProofs proofs(){return {this,proofInactive,proofLive,proofStop,proofRoots};}
 const NativeAdrenoSmmuProgrammer *programmer()const{return report_.bound?&programmer_:nullptr;}
 const ArmSmmu4KContextImage &expected()const{return want_;}
 const Ace6NativeVmSmmuReport &report()const{return report_;}
};
#endif
