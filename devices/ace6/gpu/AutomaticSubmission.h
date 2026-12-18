/* SPDX-License-Identifier: MIT */
#ifndef ACE6_AUTOMATIC_SUBMISSION_H
#define ACE6_AUTOMATIC_SUBMISSION_H
#include "TurnipSubmitCapture.h"
#include "RuntimeSubmissionPlan.h"
#include "ClientCommandWindowPool.h"
#include "CompletedSubmitDependency.h"
#include "OwnedFenceTimeline.h"
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" void hakios_tl(const char *,...);
extern "C" uint64_t ace6_gpu_submission_us(void);
#endif
/* Single in-order diagnostic queue. Per-submit snapshots and planning happen
 * here, not in a host capture script. Shader ISA is supplied by the trusted
 * Vulkan compiler; the supported command/descriptor subset is explicit. */
class Ace6AutomaticSubmission final {
public:
 // Match UniXNU NativeAdrenoPublish's render-server object budget. Keep
 // the planner, CPU views and capture tokens on the same slot boundary.
 enum : unsigned {MaxTrackedObjects=Ace6RuntimeSubmissionPlan::MaxBuffers};
 static_assert(size_t(MaxTrackedObjects)==size_t(NativeAdrenoClientMaxObjects));
private:
 NativeAdrenoMemory gpu_,mirror_;NativeAdrenoVm *vm_=nullptr;uint64_t handle_=0;
 void *cookie_=nullptr;int (*owner_)(void *)=nullptr;int (*stopped_)(void *)=nullptr;
 NativeAdrenoMemory *scanout_=nullptr;void *scanout_cookie_=nullptr;
 int (*scanout_owned_)(void *,const NativeAdrenoMemory *)=nullptr;
 Ace6ClientCommandWindowPool *pool_=nullptr;Ace6ClientCommandWindowPool::Lease lease_{};
 const void *task_=nullptr;int (*idle_)(void *)=nullptr;uint64_t lease_job_=0;
 NativeAdrenoMemory *owners_[MaxTrackedObjects]{};
 uint64_t jobs_[MaxTrackedObjects]{};
 Ace6RuntimeBo records_[MaxTrackedObjects]{};
 unsigned count_=0,peak_objects_=0;
 size_t mirror_used_=0;
 NativeAdrenoSubmitBuffer roots_[NativeAdrenoAbiMaxBuffers]{};Ace6RuntimeSubmissionPlan plan_;
 Ace6OwnedFenceTimeline timeline_;
 unsigned phase_=0,code_=0;bool active_=false,snapshot_=false,wide_=false;uint32_t completed_fence_=1;uint32_t *diagnostic_=nullptr;
 bool owner()const{return owner_&&owner_(cookie_)==1;}
 bool reserved()const{if(!pool_)return true;Ace6ClientCommandWindow w{};
  return pool_->usable(lease_,task_)&&pool_->describe(lease_,task_,&w)&&w.user_start==plan_.userStart()&&w.bytes==plan_.userBytes()&&w.private_start==plan_.privateStart();}
 IOReturn bad(unsigned code){if(!code_)code_=code;if(pool_)pool_->quarantine(lease_,task_);note(0xffff,code);return kIOReturnNotReady;}
 void note(unsigned stage,unsigned reason=0,uint64_t a=0,uint64_t b=0,uint64_t c=0){if(!diagnostic_)return;const uint32_t v[]={stage,reason,uint32_t(a),uint32_t(a>>32),uint32_t(b),uint32_t(b>>32),uint32_t(c),uint32_t(c>>32),submits,fence,held,retired,waits,timed_waits,code_,verified()?1u:0u};for(unsigned n=0;n<16;++n)__atomic_store_n(diagnostic_+n,v[n],__ATOMIC_RELEASE);
  /* A later successful wait must not erase the previous submit refusal.
   * Keep reason/where/detail/count and a bounded snapshot window separately.
   * Global fixed diagnostics add 16 words. Pages 12..15 hold the texture,
   * 16..17 the rejection, 18..22 its context, and 23 the texture marker. */
  if(stage==200||stage==201){
   __atomic_store_n(diagnostic_+48,0,__ATOMIC_RELEASE);
   for(unsigned n=1;n<8;++n)__atomic_store_n(diagnostic_+48+n,v[n],__ATOMIC_RELEASE);
   for(unsigned n=0;n<20;++n)__atomic_store_n(diagnostic_+56+n,0,__ATOMIC_RELEASE);
   __atomic_store_n(diagnostic_+76,0,__ATOMIC_RELEASE);
   __atomic_store_n(diagnostic_+48,stage,__ATOMIC_RELEASE);
  }
 }
 void writeOwnerMissDiagnostic(){
  const auto &m=plan_.ownerMiss();if(!diagnostic_||!m.kind)return;
  const uint32_t v[]={0x4f574e52u,m.kind,uint32_t(m.va),uint32_t(m.va>>32),uint32_t(m.bytes),uint32_t(m.bytes>>32),
   uint32_t(m.previous.handle),uint32_t(m.previous.handle>>32),uint32_t(m.previous.iova),uint32_t(m.previous.iova>>32),
   uint32_t(m.previous.bytes),uint32_t(m.previous.bytes>>32),uint32_t(m.next.handle),uint32_t(m.next.handle>>32),
   uint32_t(m.next.iova),uint32_t(m.next.iova>>32),uint32_t(m.next.bytes),uint32_t(m.next.bytes>>32),m.previous_index,m.next_index};
  for(unsigned n=0;n<20;++n)__atomic_store_n(diagnostic_+56+n,v[n],__ATOMIC_RELEASE);
 }
 // Only for our page-aligned private RAM, never MMIO. Read all words of
 // each line before branching so independent WC reads can overlap.
 static bool samePages(const void *device,const void *mirror,size_t bytes){
  if(!bytes||(bytes&63u)||((uintptr_t(device)|uintptr_t(mirror))&7u))return false;
  typedef uint64_t Word __attribute__((may_alias));
  const auto *g=static_cast<const volatile Word *>(device);
  const auto *m=static_cast<const Word *>(mirror);
  for(size_t n=0;n<bytes/8;n+=8){
   const Word a=g[n],b=g[n+1],c=g[n+2],d=g[n+3];
   const Word e=g[n+4],f=g[n+5],h=g[n+6],i=g[n+7];
   if(((a^m[n])|(b^m[n+1])|(c^m[n+2])|(d^m[n+3])|
       (e^m[n+4])|(f^m[n+5])|(h^m[n+6])|(i^m[n+7]))!=0)return false;
  }
  return true;
 }
 bool same()const{if(!snapshot_||!gpu_.mapping()||!mirror_.mapping())return false;const auto *g=static_cast<const uint32_t *>(gpu_.mapping());const auto *m=static_cast<const uint32_t *>(mirror_.mapping());
  if(wide_&&!pool_){
   for(unsigned b=0;b<count_;++b)if(records_[b].roles&1){
    const size_t first=plan_.snapshotOffset(b)/4;
    if(!samePages(g+first,m+first,size_t(records_[b].bytes)))return false;
   }
   return true;
  }
  const volatile uint32_t *words=g;
  if(!wide_){for(unsigned n=0;n<plan_.userBytes()/4;++n)if(words[n]!=m[n])return false;return true;}
  for(unsigned b=0;b<count_;++b)if(records_[b].roles&1){
   const size_t first=plan_.snapshotOffset(b)/4,last=first+size_t(records_[b].bytes)/4;
   for(size_t n=first;n<last;++n)if(words[n]!=m[n])return false;
  }
  return true;
 }
 // The planner calls this once on first use, after validating ownership,
 // permissions and packed capacity, before reading the immutable BO.
 static void freezePacked(void *context,unsigned index,uint32_t offset){
  auto &queue=*static_cast<Ace6AutomaticSubmission *>(context);
  auto *destination=static_cast<unsigned char *>(queue.mirror_.mapping());
  memcpy(destination+offset,queue.owners_[index]->mapping(),queue.records_[index].bytes);
  // Record even a subsequently refused plan. Relocations only write frozen BOs.
  const size_t end=offset+size_t(queue.records_[index].bytes);
  if(queue.mirror_used_<end)queue.mirror_used_=end;
 }

public:
 bool boundClient(NativeAdrenoVm *vm,Ace6ClientCommandWindowPool *pool,
  Ace6ClientCommandWindowPool::Lease lease,const void *task)const{
  return pool&&pool_==pool&&lease_.pool==lease.pool&&lease_.token==lease.token&&task_==task&&ready(vm);
 }
 enum : unsigned {DiagnosticWords=80};
 unsigned submits=0,completed=0,waits=0,timed_waits=0,held=0,retired=0,rejections=0,total_nodes=0,total_relocations=0;
 unsigned descriptor_tables=0,texture_descriptors=0,sampler_descriptors=0,memory_writes=0,timestamp_reads=0,memory_copies=0,query_barriers=0,indirect_tables=0,gmem_textures=0,tiled_textures=0,typed_descriptors=0;
 unsigned imported_jobs=0,imported_reads=0,imported_writes=0,imported_acquired=0;
 unsigned mutable_rgba16_completed=0,tiled_tail_completed=0;
 uint64_t peak_mapped_bytes=0,peak_window_end=0;
 uint32_t fence=0;uint64_t copied_bytes=0;
 uint64_t cleared_bytes=0,vm_clean_bytes=0;
 unsigned desktop_submit_retired=0,desktop_worker_retired=0;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
 struct Times {uint64_t previous,clear,objects,plan,cache,copy,verify,submit,finish;};
 Times times{};
 void reportTimes()const{
  if(!submits)return;
  hakios_tl("ACE6 DESKTOP MAPPINGS peak=%u capacity=%u mapped-bytes=%llu window-end=%llu\n",
   peak_objects_,unsigned(MaxTrackedObjects),peak_mapped_bytes,peak_window_end);
  hakios_tl("ACE6 DESKTOP AUTONOMOUS worker=%u submit=%u total=%u\n",
   desktop_worker_retired,desktop_submit_retired,completed);
  const auto &t=times;
  hakios_tl("ACE6 DESKTOP SUBMIT US n=%u previous=%llu clear=%llu objects=%llu plan=%llu cache=%llu copy=%llu verify=%llu submit=%llu finish=%llu\n",
   submits,t.previous/submits,t.clear/submits,t.objects/submits,t.plan/submits,t.cache/submits,t.copy/submits,
   t.verify/submits,t.submit/submits,t.finish/submits);
  hakios_tl("ACE6 DESKTOP SUBMIT BYTES n=%u cleared=%llu copied=%llu vm-clean=%llu\n",
   submits,cleared_bytes,copied_bytes,vm_clean_bytes);
 }
#endif
 uint32_t userStart()const{return plan_.userStart();}uint32_t privateBytes()const{return plan_.snapshotCapacity();}
 /* Internal caller provides at least DiagnosticWords words. */
 void watch(uint32_t *p){diagnostic_=p;note(0);}
 unsigned code()const{return code_;}unsigned boCount()const{return count_;}bool outstanding()const{return active_||held!=retired;}
 bool ownsLatestFence(uint64_t requested)const{return submits&&fence>=2&&requested==fence;}
 bool ownsFence(uint64_t requested)const{return timeline_.owns(requested);}
 bool fenceCompleted(uint64_t requested)const{return !code_&&timeline_.completed(requested);}
 uint32_t completedFence()const{return completed_fence_;}
 bool verified()const{return submits&&completed==submits&&!outstanding()&&!code_;}
 uint64_t commandIova()const{return plan_.root_count?plan_.roots[0]:plan_.privateStart();}
 size_t commandBytes()const{return plan_.root_count?plan_.root_bytes[0]:0;}
 bool canReturn()const{return !code_&&!outstanding()&&(phase_==0||phase_==3)&&!gpu_.backed()&&!mirror_.backed();}
 bool ready(NativeAdrenoVm *vm)const{uint64_t va=0;size_t bytes=0;unsigned permissions=0;return phase_==2&&!code_&&owner()&&reserved()&&vm==vm_&&!vm_->poisoned()&&handle_&&gpu_.writeCombined()&&gpu_.mapping()&&mirror_.mapping()&&!vm_->describe(handle_,&va,&bytes,&permissions)&&va==plan_.privateStart()&&bytes==privateBytes()&&permissions==1;}
 bool matches(NativeAdrenoVm *vm,uint64_t va,size_t bytes)const{if(!ready(vm)||!snapshot_)return false;for(unsigned n=0;n<plan_.root_count;++n)if(va==plan_.roots[n]&&bytes==plan_.root_bytes[n])return same();return false;}
 // One immutable image is shared by every root. Check its complete contents
 // once per doorbell attempt, after proving the exact ordered root list.
 bool matchesBatch(NativeAdrenoVm *vm,const uint32_t *payload,unsigned count)const{
  if(!ready(vm)||!snapshot_||!payload||count!=plan_.root_count)return false;
  for(unsigned n=0;n<count;++n){const auto *p=payload+4*n;
   if(((uint64_t(p[2])<<32)|p[1])!=plan_.roots[n]||uint64_t(p[3])*4!=plan_.root_bytes[n])return false;
  }
  return same();
 }
 uint64_t handle()const{return phase_==2&&!code_?handle_:0;}
 /* The display owner alone binds one already-imported device object, with a
  * live exclusive lease. Never inferred from a user VA or physical address.
  * The owner retains descriptor/spans until unbind succeeds after real idle. */
 IOReturn bindScanoutTarget(NativeAdrenoMemory *memory,void *cookie,int (*owned)(void *,const NativeAdrenoMemory *)){
  if(!ready(vm_)||outstanding()||scanout_||!memory||!memory->scanout()||memory->imported()||
   !memory->backed()||memory->quarantined()||!memory->spanCount()||memory->mapping()||!owned||owned(cookie,memory)!=1)return kIOReturnNotReady;
  if(memory->holdForDevice())return kIOReturnNotReady;
  scanout_=memory;scanout_cookie_=cookie;scanout_owned_=owned;return 0;
 }
 IOReturn unbindScanoutTarget(NativeAdrenoMemory *memory,int (*idle)(void *),void *cookie){
  if(!ready(vm_)||outstanding()||!memory||memory!=scanout_||!idle||idle(cookie)!=1||
   !scanout_owned_||scanout_owned_(scanout_cookie_,memory)!=1)return kIOReturnNotReady;
  if(memory->retireAfterQuiescence())return bad(14);
  scanout_=nullptr;scanout_cookie_=nullptr;scanout_owned_=nullptr;return 0;
 }
private:
 int prepareConfigured(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),bool wide,const Ace6ClientCommandWindow *window){
  if(phase_||!vm||!owns||!stopped||owns(cookie)!=1||
    (stopped(cookie)!=1&&(!window||!idle_||idle_(cookie)!=1)))return -1;
  phase_=1;wide_=wide;
  if(window){
   if(!plan_.configureWindow(window->user_start,window->bytes,window->private_start))return -1;
  }else if(wide_&&!plan_.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,
                                                Ace6PackedPrivateStart,Ace6WideSnapshotBytes))return -1;
  vm_=vm;cookie_=cookie;owner_=owns;stopped_=stopped;
  const size_t capacity=privateBytes();
  mirror_used_=capacity;
  if(gpu_.allocate(capacity,36,false,capacity)||gpu_.makeWriteCombined()||
     mirror_.allocate(capacity,36,false,capacity)||!gpu_.mapping()||!mirror_.mapping()||
     vm_->mapClient(&gpu_,plan_.privateStart(),1,0,2,&handle_)||!handle_){bad(1);return -1;}
  phase_=2;return 0;
 }
public:
 int prepare(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),bool wide=false){
  return prepareConfigured(vm,cookie,owns,stopped,wide,nullptr);
 }
 // Kernel VM owner only. Caller serializes all clients and retains the pool,
 // lease, task and real idle proof through retirement. No new ABI selector.
 int prepareClient(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),
   Ace6ClientCommandWindowPool *pool,Ace6ClientCommandWindowPool::Lease lease,const void *task,int (*idle)(void *)){
  Ace6ClientCommandWindow w{};
  if(phase_||pool_||!vm||!owns||!stopped||!idle||owns(cookie)!=1||
    (stopped(cookie)!=1&&idle(cookie)!=1)||!pool||
    !pool->admitting(lease,task)||!pool->describe(lease,task,&w))return -1;
  pool_=pool;lease_=lease;task_=task;idle_=idle;
  return prepareConfigured(vm,cookie,owns,stopped,true,&w);
 }
 IOReturn submit(NativeAdrenoUserClient &core,const Ace6CaptureMapping *maps,const NativeAdrenoAbiSubmit &request,NativeAdrenoSubmit &submit,uint32_t *out,int (*idle)(void *),void *idle_cookie){
  if(!out||!maps||!ready(vm_)||outstanding()||!idle||core.capacity()>MaxTrackedObjects)return kIOReturnNotReady;
  if(pool_&&!pool_->admitting(lease_,task_))return kIOReturnNotReady;
  Ace6OwnedFenceTimeline::Reservation ownership(timeline_);
  if(!ownership.ready())return kIOReturnNoResources;
  /* The previous private image is not overwritten until actual hardware idle,
   * even when the preceding fence was already observed. */
  if(idle(idle_cookie)!=1||(pool_&&idle_(cookie_)!=1)){note(201,1);return kIOReturnBusy;}note(1);
  if(!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue||
   request.wait_timeout_ns>100000000||(!request.wait_fence&&request.wait_timeout_ns)||
   (request.wait_fence&&!timeline_.completed(request.wait_fence))){++rejections;note(200,1);return kIOReturnUnsupported;}
  /* The previous image is immutable until its real completion and idle.
   * Verify it before reusing the candidate mirror or planner. From here the
   * candidate has never been submitted: a parse refusal may retire safely,
   * without comparing the old private image against new candidate bytes. */
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto start=ace6_gpu_submission_us();
#endif
  if(snapshot_&&!same())return bad(7);
  snapshot_=false;
  count_=0;
  const bool packed=wide_&&!pool_;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto checked=ace6_gpu_submission_us();
#endif
  // Zero the full mirror on first use. After that, the packed planner only
  // modifies the high-water range recorded by freezePacked, including gaps.
  const size_t clear_bytes=packed?mirror_used_:privateBytes();
  if(clear_bytes)memset(mirror_.mapping(),0,clear_bytes);
  mirror_used_=0;cleared_bytes+=clear_bytes;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto cleared=ace6_gpu_submission_us();
#endif
  uint64_t bytes_copied=0,mapped_bytes=0,window_end=0;
  for(size_t n=0;n<core.capacity();++n){const auto &b=maps[n];if(!b.handle)continue;auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned permissions=0;const uint64_t job=vm_->handleAt(b.iova);
   if(core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle)||!m||m->quarantined()||!m->spanCount()||m->bytes()!=b.bytes||b.iova<plan_.userStart()||b.iova-plan_.userStart()>=plan_.userBytes()||b.bytes>plan_.userBytes()-(b.iova-plan_.userStart())||vm_->describe(job,&va,&bytes,&permissions)||va!=b.iova||bytes!=b.bytes){++rejections;note(200,2,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   const bool external=m->imported()||m->scanout();
   if(m->scanout()&&(m!=scanout_||!scanout_owned_||scanout_owned_(scanout_cookie_,m)!=1||permissions!=3)){++rejections;note(200,4,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   if(external?((permissions&2)&&m->readOnly()):(!m->mapping()||!m->writeCombined())){++rejections;note(200,3,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   owners_[count_]=m;jobs_[count_]=job;records_[count_++]={b.handle,b.iova,b.bytes,permissions,0,external};
   mapped_bytes+=b.bytes;
   const uint64_t end=b.iova-plan_.userStart()+b.bytes;
   if(end>window_end)window_end=end;
   if(!external&&!packed){bytes_copied+=b.bytes;memcpy(static_cast<unsigned char *>(mirror_.mapping())+(b.iova-plan_.userStart()),m->mapping(),size_t(b.bytes));}
  }
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(packed&&peak_window_end<=Ace6FullMirrorBytes&&window_end>Ace6FullMirrorBytes)
   hakios_tl("ACE6 DESKTOP VA ABOVE 512M mapped=%llu end-offset=%llu objects=%u\n",
    (unsigned long long)mapped_bytes,(unsigned long long)window_end,count_);
#endif
  if(count_>peak_objects_)peak_objects_=count_;
  if(mapped_bytes>peak_mapped_bytes)peak_mapped_bytes=mapped_bytes;
  if(window_end>peak_window_end)peak_window_end=window_end;
  /* Queue-local dependency was proven above. The pure PM4 planner accepts
   * command roots only and must never infer fence ownership from a number. */
  auto executable=request;executable.wait_fence=0;executable.wait_timeout_ns=0;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto enumerated=ace6_gpu_submission_us();
#endif
  if(!plan_.build(records_,count_,mirror_.mapping(),executable,nullptr,this,packed?freezePacked:nullptr)){
   ++rejections;
   note(200,100+plan_.code(),plan_.where(),plan_.detail(),count_);
   if(diagnostic_&&plan_.where()<privateBytes()){
    __atomic_store_n(diagnostic_+48,0,__ATOMIC_RELEASE);
    if(plan_.rejectedTexture()&&plan_.where()<=privateBytes()-64){
     const auto *descriptor=static_cast<const uint32_t *>(mirror_.mapping())+plan_.where()/4;
     for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+32+k,descriptor[k],__ATOMIC_RELEASE);
     __atomic_store_n(diagnostic_+76,1,__ATOMIC_RELEASE);
    }
    uint32_t at=plan_.where()&~3u;at=at>=16?at-16:0;
    if(at>privateBytes()-64)at=privateBytes()-64;
    const auto *v=static_cast<const uint32_t *>(mirror_.mapping())+at/4;
    for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+56+k,v[k],__ATOMIC_RELEASE);
    for(unsigned k=16;k<20;++k)__atomic_store_n(diagnostic_+56+k,0,__ATOMIC_RELEASE);
    if(plan_.code()==2||plan_.code()==77)writeOwnerMissDiagnostic();
    if(plan_.code()==40&&plan_.where()<request.buffer_count){
     const auto &root=request.buffers[plan_.where()];
     const uint32_t meta[]={0x524f4f54u,plan_.where(),uint32_t(root.handle),uint32_t(root.handle>>32),
      uint32_t(root.iova),uint32_t(root.iova>>32),uint32_t(root.bytes),uint32_t(root.bytes>>32),
      Ace6RuntimeSubmissionPlan::MaxStreamBytes,request.buffer_count,0,0,0,0,0,0};
     for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+56+k,meta[k],__ATOMIC_RELEASE);
    }
    __atomic_store_n(diagnostic_+48,200,__ATOMIC_RELEASE);
   }
   return kIOReturnUnsupported;
  }
  /* An imported persistent scanout may be unused by an offscreen frame. It
   * remains pinned but cannot be read or executed; an actual use is write-only. */
  for(unsigned n=0;n<count_;++n)if(owners_[n]->scanout()&&records_[n].roles&&records_[n].roles!=4){++rejections;note(200,5,records_[n].iova,records_[n].roles,n);return kIOReturnUnsupported;}
  plan_.apply(mirror_.mapping());
  if(pool_){if(lease_job_==UINT64_MAX||!pool_->beginUse(lease_,task_,lease_job_+1))return bad(15);++lease_job_;}
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto planned=ace6_gpu_submission_us();
#endif
  for(unsigned n=0;n<count_;++n){
   if(vm_->holdJob(jobs_[n]))return bad(2);
   ++held;
   // NativeAdrenoSubmit calls vm_->cleanForSubmission before ringing the
   // doorbell. NativeAdrenoVm::needsSubmitMaintenance includes all noncoherent
   // read-only imports. Keep explicit maintenance for every writable mapping.
   if(packed&&owners_[n]->imported()&&!owners_[n]->scanout()&&records_[n].permissions==1&&!(records_[n].roles&4))
    vm_clean_bytes+=owners_[n]->bytes();
   else if(owners_[n]->publishForDevice(0,owners_[n]->bytes(),(records_[n].roles&4)!=0,false))return bad(3);
   if(records_[n].imported){++imported_jobs;if(records_[n].roles&2)++imported_reads;if(records_[n].roles&4)++imported_writes;}}
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto published=ace6_gpu_submission_us();
#endif
  if(wide_){
   for(unsigned n=0;n<count_;++n)if(records_[n].roles&1){
    const size_t offset=plan_.snapshotOffset(n);
    if(packed)bytes_copied+=records_[n].bytes;
    memcpy(static_cast<unsigned char *>(gpu_.mapping())+offset,
           static_cast<unsigned char *>(mirror_.mapping())+offset,size_t(records_[n].bytes));
   }
  }else memcpy(gpu_.mapping(),mirror_.mapping(),privateBytes());
  snapshot_=true;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto copied=ace6_gpu_submission_us();
#endif
  if(gpu_.publishForDevice(0,privateBytes(),false,false)||!same())return bad(4);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto verified_at=ace6_gpu_submission_us();
#endif
  for(unsigned n=0;n<plan_.root_count;++n)roots_[n]={handle_,plan_.roots[n],plan_.root_bytes[n]};
  active_=true;uint32_t next=0;note(10);const IOReturn status=submit.submit(roots_,plan_.root_count,0,&next);if(status||!next){note(10,uint32_t(status));return bad(5);}
  if(!ownership.publish(next))return bad(17);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  const auto submitted=ace6_gpu_submission_us();
#endif
  fence=next;++submits;copied_bytes+=bytes_copied;total_nodes+=plan_.nodes();total_relocations+=plan_.relocations();
  descriptor_tables+=plan_.descriptorTables();texture_descriptors+=plan_.texture_descriptors;sampler_descriptors+=plan_.sampler_descriptors;
  memory_writes+=plan_.memory_writes;
  timestamp_reads+=plan_.timestamp_reads;memory_copies+=plan_.memory_copies;
  query_barriers+=plan_.query_barriers;indirect_tables+=plan_.indirect_tables;gmem_textures+=plan_.gmem_textures;typed_descriptors+=plan_.typed_descriptors;
  tiled_textures+=plan_.tiled_textures;
  for(unsigned n=0;n<count_;++n)if(vm_->noteUse(jobs_[n],fence))return bad(6);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  times.previous+=checked-start;times.clear+=cleared-checked;times.objects+=enumerated-cleared;
  times.plan+=planned-enumerated;times.cache+=published-planned;times.copy+=copied-published;
  times.verify+=verified_at-copied;times.submit+=submitted-verified_at;times.finish+=ace6_gpu_submission_us()-submitted;
#endif
  *out=fence;note(11,0,count_,plan_.nodes(),plan_.relocations());return 0;
 }
 IOReturn wait(NativeAdrenoSubmit &submit,uint64_t requested,uint64_t ns,const NativeAdrenoRingClock &clock,int (*completion)(void *),void *cookie){
  if(code_||!owner()||!completion||!timeline_.owns(requested)||ns>100000000)return kIOReturnBadArgument;++waits;if(ns)++timed_waits;
  if(timeline_.completed(requested)){note(12);return 0;}if(!active_||requested!=fence)return kIOReturnBadArgument;
  const auto status=submit.wait(uint32_t(requested),&clock,uint32_t((ns+999)/1000));if(status){note(13,uint32_t(status));return status;}
  if(!same())return bad(7);if(completion(cookie))return bad(8);
  if(pool_&&idle_(cookie_)!=1)return kIOReturnBusy;
  for(unsigned n=0;n<count_;++n)if(owners_[n]->scanout()&&(!scanout_owned_||scanout_owned_(scanout_cookie_,owners_[n])!=1))return bad(13);
  /* Keep every job and pin through the actual fence and post-DMA physical
   * cache maintenance. An uncertain cache operation retains the whole job. */
  for(unsigned n=0;n<count_;++n)if(records_[n].imported&&(records_[n].roles&4)){
   if(owners_[n]->acquireDeviceWrites(0,owners_[n]->bytes()))return bad(12);++imported_acquired;}
  for(unsigned n=0;n<count_;++n){if(vm_->retireJobAfterCompletion(jobs_[n]))return bad(9);++retired;owners_[n]=nullptr;jobs_[n]=0;}
  if(pool_&&!pool_->completeAfterIdle(lease_,task_,lease_job_,true))return bad(16);
  if(!timeline_.complete(fence))return bad(17);
  // Count only retired submissions. Repeated waits return above.
  if(plan_.mutable_rgba16_textures){
   ++mutable_rgba16_completed;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(mutable_rgba16_completed==1)
    hakios_tl("ACE6 DESKTOP MUTABLE RGBA16 COMPLETE fence=%u textures=%u\n",fence,plan_.mutable_rgba16_textures);
#endif
  }
  if(plan_.tiled_tail_views){
   ++tiled_tail_completed;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(tiled_tail_completed==1)
    hakios_tl("ACE6 DESKTOP TILED TAIL COMPLETE fence=%u views=%u\n",fence,plan_.tiled_tail_views);
#endif
  }
  active_=false;completed_fence_=fence;++completed;note(16,0,completed,total_nodes,total_relocations);return 0;
 }
 IOReturn closeReady(NativeAdrenoSubmit &submit,const NativeAdrenoRingClock &clock,int (*completion)(void *),void *cookie){if(code_)return kIOReturnNotReady;return active_?wait(submit,fence,0,clock,completion,cookie):kIOReturnSuccess;}
 int retire(){
  if(!ready(vm_)||scanout_||!stopped_||outstanding()||!vm_->idle(handle_)||(snapshot_&&!same()))return -1;
  if(pool_){if(pool_->admitting(lease_,task_)||!idle_||idle_(cookie_)!=1)return -1;}
  else if(stopped_(cookie_)!=1)return -1;
  if(vm_->unmap(handle_)){bad(10);return -1;}handle_=0;if(gpu_.deviceReferences()||gpu_.release()||mirror_.release()){bad(11);return -1;}phase_=3;return 0;
 }
};
#endif
