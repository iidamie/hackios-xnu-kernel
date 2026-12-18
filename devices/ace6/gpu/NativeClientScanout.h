/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_SCANOUT_H
#define ACE6_NATIVE_CLIENT_SCANOUT_H
#include "NativeAdrenoUserClient.h"
#include "FrozenTurnipFill.h"
#ifndef ADRENO830_HOST_TEST
#include <IOKit/IOMemoryDescriptor.h>
#endif
/* Kernel-owned task mapping and display callbacks. All operations run on the
 * existing VM owner. The shell retains this record and the borrowed physical
 * descriptor until end succeeds, including client death and failed transport.
 * No physical address, descriptor, proof or task arrives in a wire record. */
struct Ace6NativeClientScanout {
 NativeAdrenoScanoutMapping mapping{};void *cookie=nullptr;
 int (*owned)(void *)=nullptr;
 int (*imported)(void *)=nullptr;
 int (*submitted)(void *,uint64_t)=nullptr;
 int (*completed)(void *,uint64_t,int)=nullptr;
 int (*unimported)(void *,int)=nullptr;
 int (*end)(void *,int,int)=nullptr;
};
class Ace6NativeScanoutSession final {
 const Ace6NativeClientScanout *display_=nullptr;NativeAdrenoMemory *target_=nullptr;
 uint64_t handle_=0,fence_=0;bool imported_=false,pending_=false,failed_=false;
 static int ownedTarget(void *p,const NativeAdrenoMemory *memory){
  auto &s=*static_cast<Ace6NativeScanoutSession *>(p);
  return !s.failed_&&s.target_==memory&&s.display_&&s.display_->owned(s.display_->cookie)==1;
 }
 IOReturn fail(){failed_=true;return kIOReturnNotReady;}
public:
 bool attached()const{return display_!=nullptr;}bool failed()const{return failed_;}
 bool valid(const Ace6NativeClientScanout *d,void *task)const{
  return d&&d->mapping.task==task&&task&&d->mapping.memory&&d->mapping.start&&
   d->mapping.bytes&&!((d->mapping.start|d->mapping.bytes)&16383)&&
   d->mapping.start<=UINT64_MAX-d->mapping.bytes&&d->mapping.memory->getLength()==d->mapping.bytes&&
   d->owned&&d->imported&&d->submitted&&d->completed&&d->unimported&&d->end&&d->owned(d->cookie)==1;
 }
 IOReturn attach(NativeAdrenoUserClient &core,const Ace6NativeClientScanout *d,void *task){
  if(display_||failed_||!valid(d,task))return kIOReturnBadArgument;
  display_=d;core.setScanout(&display_->mapping);return 0;
 }
 bool overlaps(const NativeAdrenoAbiBoImport &in)const{
  if(!display_||!in.bytes)return false;
  if(in.address>UINT64_MAX-in.bytes)return true;
  return in.address<display_->mapping.start+display_->mapping.bytes&&
   display_->mapping.start<in.address+in.bytes;
 }
 IOReturn import(NativeAdrenoUserClient &core,Ace6FrozenTurnipFill &queue,
                 const NativeAdrenoAbiBoImport &in,void *task,NativeAdrenoAbiBoAllocReply *out){
  if(failed_||!display_||handle_||imported_||in.address!=display_->mapping.start||in.bytes!=display_->mapping.bytes||
   display_->owned(display_->cookie)!=1)return kIOReturnBadArgument;
  if(display_->imported(display_->cookie))return fail();imported_=true;
  const auto status=core.importBo(&in,task,out);
  if(status){if(display_->unimported(display_->cookie,1))return fail();imported_=false;return status;}
  handle_=out->handle;target_=core.memoryOf(handle_);
  if(!target_||!target_->scanout()||queue.bindScanoutTarget(target_,this,ownedTarget))return fail();
  return 0;
 }
 IOReturn submitted(uint64_t fence){
  if(!display_||!handle_)return 0;
  if(failed_||pending_||!fence||fence<=fence_||display_->submitted(display_->cookie,fence))return fail();
  fence_=fence;pending_=true;return 0;
 }
 IOReturn completed(int (*idle)(void *),void *cookie){
  if(failed_)return kIOReturnNotReady;if(!pending_)return 0;
  if(!idle||idle(cookie)!=1||display_->completed(display_->cookie,fence_,1))return fail();
  pending_=false;return 0;
 }
 bool target(uint64_t handle)const{return handle_&&handle_==handle;}
 IOReturn unbind(Ace6FrozenTurnipFill &queue,int (*idle)(void *),void *cookie){
  if(failed_||pending_)return kIOReturnNotReady;if(!target_)return 0;
  if(queue.unbindScanoutTarget(target_,idle,cookie))return fail();target_=nullptr;return 0;
 }
 IOReturn released(){
  if(failed_||target_||pending_)return kIOReturnNotReady;
  if(imported_&&display_->unimported(display_->cookie,1))return fail();
  handle_=0;imported_=false;return 0;
 }
 IOReturn end(int mappings_revoked,int (*idle)(void *),void *cookie){
  if(!display_)return 0;
  if(failed_||target_||handle_||imported_||pending_||mappings_revoked!=1||!idle||idle(cookie)!=1||
   display_->end(display_->cookie,1,1))return fail();
  display_=nullptr;return 0;
 }
};
#endif
