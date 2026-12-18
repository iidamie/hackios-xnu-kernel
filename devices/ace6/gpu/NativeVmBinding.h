/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_BINDING_H
#define ACE6_NATIVE_VM_BINDING_H
#include "NativeAdrenoVm.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "CpBufferLayout.h"
#include <string.h>
/* Private owner for a native live topology. It never reinterprets a fixed
 * diagnostic table as a live arena and never programs a context or route.
 * The platform must expose these exact tables, then prove the live CB0 image.
 * Borrowed CP slices retain their parent data until full root retirement. */
struct Ace6NativeVmLayout {
 uint64_t aperture,client_start,client_bytes;
 size_t span_capacity;
};
struct Ace6NativeVmProofs {
 void *cookie;
 int (*inactive)(void *,uint64_t,size_t);
 int (*live)(void *,uint64_t,size_t);
 int (*masters_stopped)(void *);
 int (*roots_cleared)(void *,uint64_t);
};
struct Ace6NativeVmReport {
 unsigned phase,code,prepared,attached,mapped,unmapped,detached,retired;
 unsigned kernel_objects,kernel_leaves,table_pages,holds;
 unsigned fault_attempted,fault_failed;
 uint64_t table_pa,data_pa,aperture;
};
class Ace6NativeVmBinding final {
 NativeAdrenoMemory *tables_=nullptr,*data_=nullptr;
 NativeAdrenoMemory kernel_[6];uint64_t handles_[6]{};
 NativeAdrenoVm vm_;
 ArmSmmu4KLiveArena arena_{};ArmSmmu4KLiveState state_{};
 ArmSmmu4KLiveVisibility visibility_{};ArmSmmu4KContextConfig context_{};
 Ace6NativeVmProofs proofs_{};Ace6NativeVmLayout layout_{};
 Ace6NativeVmReport report_{};
 NativeAdrenoSmmuProgrammer programmer_{};bool has_programmer_=false;
 int bad(unsigned code){
  if(!report_.code)report_.code=code;report_.phase=5;
  if(has_programmer_&&!vm_.poisoned()&&!report_.fault_attempted){
   static const ArmSmmu4KStream routes[2]={{0,0},{3,1}};
   report_.fault_attempted=1;
   report_.fault_failed=programmer_.fault(programmer_.cookie,0,routes,2)!=kIOReturnSuccess;
  }
  // A failed operation never drops the parent references or retries a map.
  if(tables_&&tables_->backed())tables_->quarantine();
  if(data_&&data_->backed())data_->quarantine();
  return -1;
 }
 bool live()const{return tables_&&proofs_.live&&proofs_.live(proofs_.cookie,report_.table_pa,tables_->bytes())==1;}
public:
 Ace6NativeVmBinding()=default;
 Ace6NativeVmBinding(const Ace6NativeVmBinding&)=delete;
 Ace6NativeVmBinding&operator=(const Ace6NativeVmBinding&)=delete;
 const Ace6NativeVmReport &report()const{return report_;}
 ArmSmmu4KContextConfig *context(){return report_.phase==1&&report_.prepared?&context_:nullptr;}
 const Ace6NativeVmLayout &layout()const{return layout_;}
 const ArmSmmu4KLiveState &state()const{return state_;}
 /* Kernel-only access. Each user client must setScope() to layout's window. */
 NativeAdrenoVm *vm(){if(report_.phase!=2)return nullptr;if(!live()){bad(10);return nullptr;}return &vm_;}
 bool canReturn()const{return (report_.phase==0||report_.phase==4)&&!report_.holds&&!vm_.attached();}
 int prepare(NativeAdrenoMemory *tables,NativeAdrenoMemory *data,
  const Ace6NativeVmLayout &layout,uint32_t id0,uint32_t id2,const Ace6NativeVmProofs &proofs){
  if(report_.phase||!tables||!data||tables==data||!proofs.inactive||!proofs.live||!proofs.masters_stopped||!proofs.roots_cleared||
   !tables->backed()||!data->backed()||!tables->mapping()||!data->mapping()||
   tables->quarantined()||data->quarantined()||tables->writeCombined()||!data->writeCombined()||
   tables->spanCount()!=1||data->spanCount()!=1||!data->descriptor()||
   tables->spans()[0].offset||data->spans()[0].offset||
   tables->bytes()!=tables->backingBytes()||data->bytes()!=Ace6CpBackingBytes||data->backingBytes()!=data->bytes()||
   tables->spans()[0].bytes!=tables->bytes()||data->spans()[0].bytes!=data->bytes()||
   ((tables->spans()[0].physical|data->spans()[0].physical|tables->bytes())&16383)||
   !layout.aperture||(layout.aperture&4095)||layout.aperture>(UINT64_C(1)<<32)||
   !layout.client_bytes||layout.client_start<0x800000||
   ((layout.client_start|layout.client_bytes)&4095)||layout.client_start>layout.aperture||
   layout.client_bytes>layout.aperture-layout.client_start||layout.span_capacity<7||layout.span_capacity>262144)
   return -1;
  for(const auto &r:Ace6CpRanges)if(r.iova>=layout.client_start||r.bytes>layout.client_start-r.iova||
    r.offset>Ace6CpBackingBytes||r.bytes>Ace6CpBackingBytes-r.offset)return -1;
  if(layout.client_start<0x4c00000&&0x4000000<layout.client_start+layout.client_bytes)return -1;
  const uint64_t tp=tables->spans()[0].physical,dp=data->spans()[0].physical;
  if(tp>=(UINT64_C(1)<<36)||tables->bytes()>(UINT64_C(1)<<36)-tp||
   dp>=(UINT64_C(1)<<36)||data->bytes()>(UINT64_C(1)<<36)-dp||
   (tp<dp+data->bytes()&&dp<tp+tables->bytes())||proofs.inactive(proofs.cookie,tp,tables->bytes())!=1)return -1;
  tables_=tables;data_=data;layout_=layout;proofs_=proofs;
  report_.phase=1;report_.table_pa=tp;report_.data_pa=dp;report_.aperture=layout.aperture;
  if(tables_->holdForDevice())return bad(1);report_.holds|=1;
  if(data_->holdForDevice())return bad(1);report_.holds|=2;
  arena_={{39,36,tp,(size_t)(layout.aperture/4096)},0,layout.aperture,0,
   static_cast<volatile uint64_t *>(tables_->mapping()),tables_->bytes()/4096,nullptr,0};
  if(ArmSmmu4KLivePrepare(&arena_,&state_)||state_.tables.leaf_pages||
   tables_->publishForDevice(0,state_.tables.table_pages*4096,false)||
   NativeAdrenoBindSmmuVisibility(tables_,&visibility_))return bad(2);
  ArmSmmu4KLiveResult audit{};
  if(ArmSmmu4KLiveAudit(&arena_,&state_,nullptr,0,&audit))return bad(2);
  context_={&arena_.config,nullptr,&state_.tables,nullptr,id0,id2,1,0,0,0};
  ArmSmmu4KContextImage image{};
  if(ArmSmmu4KEncodeContext(&context_,&image))return bad(2);
  report_.table_pages=(unsigned)state_.tables.table_pages;report_.prepared=1;return 0;
 }
 int attach(const NativeAdrenoSmmuProgrammer *programmer){
  if(report_.phase!=1||!report_.prepared||!programmer||!programmer->io||!programmer->verify||
   !programmer->fault||programmer->id0!=context_.id0||programmer->id2!=context_.id2)return -1;
  programmer_=*programmer;has_programmer_=true;
  if(!live())return bad(3);
  static const ArmSmmu4KStream routes[2]={{0,0},{3,1}};
  const NativeAdrenoSmmuBinding binding={programmer,&context_,0,0x20000,routes,2};
  const NativeAdrenoVmRegion lower={tables_,&arena_,&state_};
  if(vm_.attach(binding,&lower,nullptr,layout_.span_capacity,1024))return bad(4);
  report_.attached=1;
  if(vm_.reserveWindow(0,0x100000))return bad(4);
  // A bounded diagnostic aperture may stop below GMEM. Larger profiles reserve it.
  if(layout_.aperture>0x4000000){const uint64_t tail=layout_.aperture-0x4000000;
   if(vm_.reserveWindow(0x4000000,tail<0xc00000?tail:0xc00000))return bad(4);
  }
  for(unsigned i=0;i<6;++i){const auto &r=Ace6CpRanges[i];
   if(!live()||kernel_[i].importDevice(data_->descriptor(),r.offset,r.bytes)||
    kernel_[i].spanCount()!=1||kernel_[i].spans()[0].physical!=report_.data_pa+r.offset||
    vm_.map(&kernel_[i],0,r.iova,r.permissions,0,2,&handles_[i]))return bad(5);
   report_.kernel_objects++;report_.kernel_leaves+=r.bytes/4096;
  }
  if(vm_.objectCount()!=6||vm_.mappedBytes()!=46*4096||vm_.spanCount()!=6)return bad(5);
  report_.mapped=1;report_.phase=2;return 0;
 }
 int detachAfterStop(){
  if(report_.phase!=2)return -1;
  if(!live()||vm_.poisoned())return bad(6);
  /* Refusal before mutation: clients/jobs must retire first; the caller may
   * finish them and invoke this stage once quiescence is actually proved. */
  if(proofs_.masters_stopped(proofs_.cookie)!=1||vm_.objectCount()!=6||vm_.spanCount()!=6)return -1;
  for(uint64_t handle:handles_)if(!vm_.idle(handle))return -1;
  for(unsigned i=6;i>0;--i){
   if(!live()||vm_.unmap(handles_[i-1]))return bad(7);
   handles_[i-1]=0;report_.unmapped++;
  }
  if(vm_.objectCount()||vm_.spanCount()||vm_.mappedBytes()||vm_.detach())return bad(7);
  report_.detached=1;report_.phase=3;return 0;
 }
 int retireAfterRootsCleared(){
  if(report_.phase!=3||!report_.detached||vm_.attached())return -1;
  if(proofs_.masters_stopped(proofs_.cookie)!=1||proofs_.roots_cleared(proofs_.cookie,report_.table_pa)!=1)return -1;
  ArmSmmu4KLiveResult audit{};
  if(ArmSmmu4KLiveAudit(&arena_,&state_,nullptr,0,&audit))return bad(8);
  for(unsigned i=6;i>0;--i){if(kernel_[i-1].deviceReferences()||kernel_[i-1].release())return bad(9);}
  if(data_->retireAfterQuiescence())return bad(9);report_.holds&=~2u;
  if(tables_->retireAfterQuiescence())return bad(9);report_.holds&=~1u;
  report_.retired=1;report_.phase=4;return 0;
 }
};
#endif
