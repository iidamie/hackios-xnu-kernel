/* SPDX-License-Identifier: MIT */
#include "NativeClientIokit.h"
#include "NativeVmGeometry.h"
#include "NativeClientSession.h"
#include "ClientAdmissionProbe.h"
#include "LeasedClientWire.h"
#include "NativeClientExecutor.h"
#include "DisplayLease.h"
#include "DisplayClientWire.h"
#include "DesktopRenderWire.h"
#ifdef ACE6_CLIENT_IOKIT_HOST
#include "NativeClientIokitHost.h"
#else
#include <IOKit/IOUserClient.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSSet.h>
#include <libkern/c++/OSCollectionIterator.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/mount.h>
#include <sys/proc.h>
#include <sys/vnode.h>
#endif
class Ace6NativeVmDiagnosticService;class Ace6NativeVmDiagnosticClient;
extern "C" void hakios_tl(const char *,...);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" int hakios_ace6_gpu_fill_diagnostic(unsigned, uint32_t [4]);
#endif
namespace {
struct Publication {
 IOLock *calls=nullptr,*events=nullptr;thread_t owner=nullptr;
 Ace6NativeClientExecutor channel;Ace6NativeClientIokitPlatform platform{};
 Ace6NativeVmDiagnosticService *service=nullptr;Ace6NativeVmDiagnosticClient *active=nullptr;
 Ace6NativeVmDiagnosticClient *leased[2]{};
 Ace6ClientCommandWindowPool leased_pool;
 Ace6ClientCommandWindowPool::Slot leased_slots[2]{};
 uint32_t leased_opens=0,leased_closes=0,leased_peak=0,leased_queries=0,leased_deaths=0;
 uint32_t leased_submits=0,leased_completed=0,leased_busy=0,leased_queues_retired=0,leased_held=0,leased_retired=0;
 uint32_t autonomous_completed=0,autonomous_dispatch_retired=0;
 uint32_t completion_waits=0,completion_sleeps=0,completion_timeouts=0;
 uint32_t native_wait_calls=0,native_wait_completed=0,native_wait_enabled=0;
 uint32_t dependent_submits=0,dependent_waits=0,dependent_completed=0;
 uint32_t historical_waits=0,historical_dependencies=0;
 uint32_t admission_calls=0,admission_completed=0,admission_sleeps=0,admission_timeouts=0;
 uint32_t completion_poll_ticks=0,admission_epoch_retries=0;
 uint32_t last_timeout_method=0,last_timeout_status=0;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
 uint32_t desktop_method=0,desktop_polls=0,desktop_wait_timeouts=0;
 uint64_t desktop_since=0;
#endif
 uint32_t published=0,closing=0,finished=0,lost=0,opens=0,closes=0,map_calls=0,map_denied=0,maps_revoked=0,views_created=0,views_closed=0,task_holds=0,task_drops=0,deaths=0;
 unsigned request_event=0,reply_event=0,completion_event=0;uint32_t initialized=0;
 NativeAdrenoRing *command_ring=nullptr;NativeAdrenoVm *command_vm=nullptr;
 Ace6FrozenNopIb *fixed_ib=nullptr;uint32_t fixed_retired=0;
 uint32_t write_verified=0,device_info_queries=0;
 uint32_t bo_allocs=0,bo_maps=0,bo_frees=0,submit_attempts=0,bo_imports=0;
 Ace6NativeClientCommandProofs command_proofs{};uint32_t command_stopped=0;
 uint32_t command_scope_ended=0;
 const volatile uint32_t *command_memptrs=nullptr;uint64_t command_iova=0,command_fence_iova=0;size_t command_bytes=0;
} g;
int serviceBeforeDispatch(void *);
void add(uint32_t *p){__atomic_add_fetch(p,1,__ATOMIC_RELAXED);}
uint32_t get(const uint32_t *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
bool desktopRenderCaller(task_t task){
#ifdef ACE6_CLIENT_IOKIT_HOST
 (void)task;return false;
#else
 uint32_t enabled=0,profile=0;
 if(!PE_parse_boot_argn("ace6_desktop_metal",&enabled,sizeof enabled)||enabled!=1||
    !PE_parse_boot_argn("ace6_gpu_client",&profile,sizeof profile)||profile!=18)return false;
 // MiniAMFI exposes the embedded entitlement without enforcing a signature
 // policy. Bind this capability to the executable on the read-only system
 // mount as well, using the kernel's view of the path.
 auto *proc=current_proc();if(!proc)return false;
 auto executable=proc_getexecutablevnode(proc);if(!executable)return false;
 auto *mount=vnode_mount(executable);
 vnode_t expected=nullptr;
 const bool identity=mount&&vfs_isrdonly(mount)&&(vfs_flags(mount)&MNT_ROOTFS)&&
  !vnode_lookup("/usr/libexec/backboardd",0,&expected,vfs_context_kernel())&&expected==executable;
 if(expected)vnode_put(expected);
 vnode_put(executable);
 if(!identity){hakios_tl("ACE6 DESKTOP RENDER OPEN refused=system-image-identity\n");return false;}
 auto entitlement=IOUserClient::copyClientEntitlement(task,"com.apple.backboardd");
 const bool allowed=entitlement==kOSBooleanTrue;
 if(entitlement)entitlement->release();
 if(!allowed)hakios_tl("ACE6 DESKTOP RENDER OPEN refused=entitlement\n");
 return allowed;
#endif
}
bool desktopRenderMethod(uint32_t method){
 switch(method){
 case NativeAdrenoMethodQuery:case NativeAdrenoMethodGetDeviceInfo:
 case NativeAdrenoMethodBoAlloc:case NativeAdrenoMethodBoImport:case NativeAdrenoMethodBoMap:
 case NativeAdrenoMethodBoFree:case NativeAdrenoMethodBoCpuMap:case NativeAdrenoMethodBoCpuUnmap:
 case NativeAdrenoMethodSubmit:case NativeAdrenoMethodWaitFence:
 case NativeAdrenoMethodSetMetadata:case NativeAdrenoMethodGetMetadata:return true;
 default:return false;
 }
}
void lose(){__atomic_store_n(&g.lost,1,__ATOMIC_RELEASE);}
uint64_t nowUs(void *){uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
int onOwner(void *){return current_thread()==g.owner;}
void taskHold(task_t task){task_reference(task);add(&g.task_holds);}
void taskDrop(task_t task){task_deallocate(task);add(&g.task_drops);}
int holdTask(void *,void *task){if(!task||task==kernel_task)return -1;taskHold(static_cast<task_t>(task));return 0;}
void dropTask(void *,void *task){taskDrop(static_cast<task_t>(task));}
int wakeOwner(void *){IOLockLock(g.events);IOLockWakeup(g.events,&g.request_event,false);IOLockUnlock(g.events);return 0;}
void notifyDone(void *){IOLockLock(g.events);IOLockWakeup(g.events,&g.reply_event,false);IOLockUnlock(g.events);}
void notifyCompletion(){IOLockLock(g.events);add(&g.completion_event);IOLockWakeup(g.events,&g.completion_event,false);IOLockUnlock(g.events);}
int waitDone(void *,uint64_t limit){
 const uint64_t now=nowUs(nullptr);if(now>=limit)return -1;AbsoluteTime deadline=0;
 clock_interval_to_deadline((uint32_t)(limit-now),kMicrosecondScale,&deadline);
 IOLockLock(g.events);int result=0;const uint32_t state=g.channel.state();
 if(state!=4&&state!=6)result=IOLockSleepDeadline(g.events,&g.reply_event,deadline,THREAD_UNINT)==THREAD_TIMED_OUT?-1:0;
 IOLockUnlock(g.events);return result;
}
int execute(void *,void (*fn)(void *),void *argument){if(onOwner(nullptr)){fn(argument);return 0;}const int result=g.channel.run(fn,argument,2000000);if(result)hakios_tl("ACE6 EXECUTOR FAILURE reason=%u observed-state=%u state=%u deadline-us=2000000 retained=1\n",g.channel.failure(),g.channel.failureState(),g.channel.state());return result;}
unsigned leasedCount(){return unsigned(g.leased[0]!=nullptr)+unsigned(g.leased[1]!=nullptr);}
bool commandIdentity(){return g.command_ring&&g.command_ring->attached()&&
 g.command_ring->memptrs()==g.command_memptrs&&g.command_ring->ringIova()==g.command_iova&&
 g.command_ring->memptrsIova()==g.command_fence_iova&&g.command_ring->ringBytes()==g.command_bytes;}
NativeAdrenoVm *liveVm(void *){
 if(!onOwner(nullptr)||!g.platform.live_vm)return nullptr;
 if(g.command_ring&&(get(&g.finished)||get(&g.command_scope_ended)))return nullptr;
 auto *vm=g.platform.live_vm(g.platform.cookie);
 if(g.command_ring&&(!commandIdentity()||g.command_ring->poisoned()||vm!=g.command_vm||
  get(&g.command_stopped)||g.command_proofs.running(g.command_proofs.cookie)!=1))return nullptr;
 return vm;
}
}

/* The descriptor guards the actual makeMapping entry, after IOUserClient
 * applies user-supplied flags. clientMemoryForType options alone cannot
 * constrain target tasks/cache mode. Reference requests may only look up an
 * already-owned map (IOConnectUnmapMemory64); unique/static aliases are refused.
 * Every resulting map is independently retained until revocation. */
class Ace6NativeVmDiagnosticView final : public IOGeneralMemoryDescriptor {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticView);
 IOLock *lock_=nullptr;OSSet *maps_=nullptr;task_t task_=nullptr;bool closed_=true;
 IOMemoryMap *uncertain_=nullptr;
public:
 bool initialize(task_t task,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes){
  if(!task||task==kernel_task||!spans||!count||count>bytes/16384||count>Ace6WideClientBytes/16384||!bytes||(bytes&16383))return false;
  lock_=IOLockAlloc();maps_=OSSet::withCapacity(2);if(!lock_||!maps_)return false;
  IOAddressRange *ranges=IONewData(IOAddressRange,count);if(!ranges)return false;size_t covered=0;bool valid=true;
  for(size_t i=0;i<count;++i){if(spans[i].offset!=covered||!spans[i].bytes||((spans[i].physical|spans[i].bytes)&16383)||
   spans[i].physical>UINT64_MAX-spans[i].bytes||covered>bytes||spans[i].bytes>bytes-covered){valid=false;break;}
   ranges[i]={spans[i].physical,spans[i].bytes};covered+=spans[i].bytes;}
  const bool ok=valid&&covered==bytes&&IOGeneralMemoryDescriptor::initWithOptions(ranges,(UInt32)count,0,nullptr,
   static_cast<IOOptionBits>(kIODirectionInOut)|kIOMemoryTypePhysical64|kIOMemoryMapperNone,nullptr);
  IODeleteData(ranges,IOAddressRange,count);if(!ok||getLength()!=bytes)return false;
  task_=task;taskHold(task_);closed_=false;add(&g.views_created);return true;
 }
 IOMemoryMap *makeMapping(IOMemoryDescriptor *owner,task_t task,IOVirtualAddress address,IOOptionBits options,IOByteCount offset,IOByteCount length) override {
  add(&g.map_calls);if(!lock_){add(&g.map_denied);return nullptr;}IOLockLock(lock_);
  auto *incoming=reinterpret_cast<IOMemoryMap *>(address);
  const bool reference=(options&kIOMapReference)!=0;
  const IOOptionBits allowed=kIOMap64Bit|kIOMapAnywhere|(reference?kIOMapReference:kIOMapCacheMask);
  if(closed_||uncertain_||owner!=this||task!=task_||current_task()!=task_||!(options&kIOMap64Bit)||
   (options&~allowed)||(!reference&&(options&kIOMapCacheMask)!=kIOMapWriteCombineCache)||offset||length||!incoming||
   incoming->getAddressTask()!=task_||incoming->getSize()!=getLength()||(!reference&&maps_->getCount()>=16)){
   add(&g.map_denied);if(incoming&&(options&kIOMap64Bit))incoming->release();IOLockUnlock(lock_);return nullptr;}
  if(reference){
   /* The unmap RPC asks for a reference, not a new VM alias. Resolve it
    * against our retained maps with the exact address, rather than the
    * superclass's broader compatible/Anywhere lookup. */
   IOMemoryMap *found=nullptr;auto *iterator=OSCollectionIterator::withCollection(maps_);
   if(iterator){while(auto *object=iterator->getNextObject()){
    auto *candidate=OSDynamicCast(IOMemoryMap,object);
    if(candidate&&candidate->getAddress()&&candidate->getAddress()==incoming->getAddress()&&
       candidate->getAddressTask()==task_&&candidate->getSize()==getLength()&&
       candidate->getMemoryDescriptor()==this&&
       (candidate->getMapOptions()&kIOMapCacheMask)==kIOMapWriteCombineCache){found=candidate;found->retain();break;}
   }iterator->release();}
   if(!found)add(&g.map_denied);incoming->release();IOLockUnlock(lock_);return found;
  }
  IOMemoryMap *map=IOGeneralMemoryDescriptor::makeMapping(owner,task,address,options,offset,length);
  if(map&&!maps_->setObject(map)){
   if(map->unmap()){uncertain_=map;closed_=true;lose();}else map->release();map=nullptr;
  }
  IOLockUnlock(lock_);return map;
 }
 IOReturn revoke(){
  if(!lock_)return kIOReturnSuccess;IOLockLock(lock_);
  if(uncertain_){IOLockUnlock(lock_);return kIOReturnNotReady;}
  const bool was_open=!closed_;closed_=true;
  while(maps_&&maps_->getCount()){
   auto *map=OSDynamicCast(IOMemoryMap,maps_->getAnyObject());if(!map){lose();IOLockUnlock(lock_);return kIOReturnNotReady;}
   map->retain();const IOReturn status=map->unmap();if(status){map->release();lose();IOLockUnlock(lock_);return status;}
   add(&g.maps_revoked);maps_->removeObject(map);map->release();
  }
  if(task_){taskDrop(task_);task_=nullptr;}if(was_open)add(&g.views_closed);IOLockUnlock(lock_);return kIOReturnSuccess;
 }
 void free() override {
  if(revoke()){lose();return;}if(maps_){maps_->release();maps_=nullptr;}if(lock_){IOLockFree(lock_);lock_=nullptr;}IOGeneralMemoryDescriptor::free();
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticView,IOGeneralMemoryDescriptor);

class Ace6NativeVmDiagnosticClient final : public IOUserClient {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticClient);
 Ace6NativeClientSession *session_=nullptr;task_t owner_=nullptr;uint32_t closing_=0;
 // NativeAdrenoPublish allocates CPU views on demand. IOUserClient itself
 // must stay within XNU's fixed-size allocator classes.
 using ViewPtr=Ace6NativeVmDiagnosticView *;
 ViewPtr *views_=nullptr;
 Ace6NativeVmDiagnosticView *display_view_=nullptr;IOMemoryMap *display_map_=nullptr;
 Ace6DisplayLeaseInfo display_info_{};Ace6NativeClientScanout display_binding_{};
 bool display_leased_=false;
 bool leased_client_=false,leased_held_=false,leased_uncertain_=false,desktop_render_=false;
 size_t viewCapacity() const {
  return desktop_render_?size_t(Ace6AutomaticSubmission::MaxTrackedObjects):NativeAdrenoClientMinObjects;
 }
 unsigned desktop_failures_logged_=0;
 bool desktop_submit_busy_logged_=false;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
 unsigned desktop_submits_logged_=0,desktop_waits_logged_=0;
 uint64_t desktop_last_wait_logged_=0;
 uint32_t desktop_window_failures_=0,desktop_backing_failures_=0;
 static void logDesktopAllocation(void *v,const char *stage,IOReturn status,
  uint64_t requested,uint64_t window,uint64_t pool,uint64_t other,uint64_t imported,
  size_t live,size_t capacity){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  auto &failures=strcmp(stage,"window")==0?self->desktop_window_failures_:self->desktop_backing_failures_;
  const uint32_t count=++failures;
  if(count&&(count&(count-1))==0)
   hakios_tl("ACE6 DESKTOP BO stage=%s failure=%u status=%x bytes=%llu window=%llu pool=%llu other=%llu imported=%llu objects=%lu/%lu\n",
    stage,count,status,(unsigned long long)requested,(unsigned long long)window,
    (unsigned long long)pool,(unsigned long long)other,(unsigned long long)imported,
    (unsigned long)live,(unsigned long)capacity);
 }
#endif
 bool died_=false;
 bool autonomous_completion_=false;uint32_t autonomous_retired_=0;
 bool admission_enabled_=false,admission_pending_=false,admission_cancelled_=false;
 uint64_t admission_budget_us_=100000;
 Ace6AutomaticSubmission *leased_queue_=nullptr;
 Ace6ClientCommandWindowPool::Lease lease_{};
 IOReturn leased_result_=kIOReturnNotReady;
 static void openLeased(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  if(g.platform.leased_gpu&&(!g.platform.leased_route||!g.platform.leased_route->available())){
   s->leased_result_=kIOReturnBusy;return;
  }
  if(!onOwner(nullptr)||!g.platform.device_info||!g.leased_pool.acquire(s->owner_,0x400000,&s->lease_))return;
  s->leased_held_=true;Ace6ClientCommandWindow window{};
  if(!g.leased_pool.describe(s->lease_,s->owner_,&window))return;
  Ace6NativeClientEnvironment env={s,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,nullptr},
   nullptr,g.platform.device_info};
  env.window_pool=&g.leased_pool;env.window_lease=s->lease_;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(s->desktop_render_)env.allocation_failure=logDesktopAllocation;
#endif
  if(g.platform.leased_gpu){
   if(!g.platform.leased_route||!g.command_ring||!g.command_proofs.idle||!g.command_proofs.stopped||
    !g.platform.leased_route->available())return;
   s->leased_queue_=new Ace6AutomaticSubmission;if(!s->leased_queue_)return;
   if(s->leased_queue_->prepareClient(liveVm(nullptr),nullptr,onOwner,
    +[](void *){return g.command_proofs.stopped(g.command_proofs.cookie);},
    &g.leased_pool,s->lease_,s->owner_,+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}))return;
   env.automatic_queue=s->leased_queue_;env.automatic_route=g.platform.leased_route;
   env.object_capacity=s->viewCapacity();
   env.command_idle=+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);};
   env.command_completed=+[](void *){return g.platform.leased_route->completed();};
   env.clock.idle=+[](void *){
#ifdef ACE6_CLIENT_IOKIT_HOST
    std::this_thread::yield();
#else
    __asm__ volatile("yield" ::: "memory");
#endif
    return 0;};
  }
  s->leased_result_=s->session_->open(s->owner_,env,window.user_start,window.bytes,s->leased_queue_?g.command_ring:nullptr);
  if(s->leased_result_&&s->session_->canReturn()){
   if(g.leased_pool.closeAdmission(s->lease_,s->owner_)&&
    (!s->leased_queue_||!s->leased_queue_->retire())&&g.leased_pool.releaseAfterUnmap(s->lease_,s->owner_,true,true))s->leased_held_=false;
  }
 }
 static void releaseLeased(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);s->leased_result_=kIOReturnNotReady;
  if(onOwner(nullptr)&&s->session_->canReturn()&&
   (!s->leased_queue_||s->leased_queue_->canReturn())&&
   g.leased_pool.releaseAfterUnmap(s->lease_,s->owner_,true,true)){
   if(s->leased_queue_){
    if(s->died_)hakios_tl("ACE6 LEASE EXIT RETIRED jobs=%u completed=%u held=%u retired=%u outstanding=%u queue-safe=%u\n",
     s->leased_queue_->submits,s->leased_queue_->completed,s->leased_queue_->held,s->leased_queue_->retired,s->leased_queue_->outstanding(),s->leased_queue_->canReturn());
    g.leased_submits+=s->leased_queue_->submits;g.leased_completed+=s->leased_queue_->completed;
    g.leased_held+=s->leased_queue_->held;g.leased_retired+=s->leased_queue_->retired;++g.leased_queues_retired;
   }
   s->leased_held_=false;s->leased_result_=0;
  }
 }
 IOReturn endDisplay(){
  if(!display_leased_)return 0;
  if(display_view_){const auto status=display_view_->revoke();if(status)return status;
   if(display_map_){display_map_->release();display_map_=nullptr;}display_view_->release();display_view_=nullptr;}
  if(Ace6DisplayLeaseEnd(this,display_info_.sequence,1,1))return kIOReturnNotReady;
  display_leased_=false;return 0;
 }
 IOReturn acquireDisplay(Ace6DisplayClientInfo *out){
  if(!out||display_leased_||display_view_||!g.fixed_ib||!g.fixed_ib->automaticMode()||!g.command_proofs.idle)return kIOReturnNotReady;
#ifdef ACE6_CLIENT_IOKIT_HOST
  if(!host_scanout_enabled)return kIOReturnUnsupported;
#else
  uint32_t enabled=0;if(!PE_parse_boot_argn("ace6_gpu_scanout",&enabled,sizeof enabled)||enabled!=1)return kIOReturnUnsupported;
#endif
  if(Ace6DisplayLeaseBegin(this,&display_info_))return kIOReturnNotReady;display_leased_=true;
  const auto &mode=display_info_.mode;
  display_view_=new Ace6NativeVmDiagnosticView;
  const NativeAdrenoPhysicalSpan span{0,mode.physical,size_t(mode.mapped_bytes)};
  /* Match the existing console's VM_WIMG_WCOMB mapping exactly. Creating a
   * Device-memory alias of its Normal-NC pages would change the memory type. */
  if(!display_view_||!display_view_->initialize(owner_,&span,1,size_t(mode.mapped_bytes)))goto failed;
  display_map_=display_view_->createMappingInTask(owner_,0,kIOMapAnywhere|kIOMapWriteCombineCache);
  if(!display_map_||!display_map_->getAddress()||display_map_->getSize()!=mode.mapped_bytes)goto failed;
  display_binding_={{owner_,display_map_->getAddress(),mode.mapped_bytes,display_info_.memory},this,
   [](void *p){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseOwned(s,s->display_info_.sequence);},
   [](void *p){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseImport(s,s->display_info_.sequence,0,s->display_info_.mode.mapped_bytes);},
   [](void *p,uint64_t f){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseSubmit(s,s->display_info_.sequence,f);},
   [](void *p,uint64_t f,int idle){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseComplete(s,s->display_info_.sequence,f,idle);},
   [](void *p,int retired){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseUnimport(s,s->display_info_.sequence,retired);},
   [](void *p,int revoked,int idle){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return revoked==1&&idle==1?int(s->endDisplay()):int(kIOReturnNotReady);}};
  {const auto status=session_->bindScanout(owner_,&display_binding_);
   if(status){if(session_->transportLost()){lose();return status;}goto failed;}}
  *out={Ace6DisplayClientVersion,Ace6DisplayBGRX8888,display_info_.sequence,display_map_->getAddress(),mode.mapped_bytes,mode.bytes,mode.width,mode.height,mode.stride,0};return 0;
failed:
  if(endDisplay())lose();return kIOReturnNotReady;
 }
 unsigned write_counted_=0;
 void observeWrite(){if(session_){const unsigned count=session_->fixedWritesVerified();while(write_counted_<count){++write_counted_;add(&g.write_verified);}}}
 static IOReturn makeView(void *p,void *task,uint32_t token,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(p);if(!onOwner(nullptr)||task!=self->owner_||!token||token>self->viewCapacity())return kIOReturnBadArgument;
  if(!self->views_){
#ifdef ACE6_CLIENT_IOKIT_HOST
   self->views_=new ViewPtr[self->viewCapacity()]{};
#else
   self->views_=IONewZero(ViewPtr,self->viewCapacity());
#endif
   if(!self->views_)return kIOReturnNoMemory;
  }
  if(self->views_[token-1])return kIOReturnSuccess;
  auto *view=new Ace6NativeVmDiagnosticView;if(!view)return kIOReturnNoMemory;
  if(!view->initialize(self->owner_,spans,count,bytes)){view->release();return kIOReturnNoMemory;}self->views_[token-1]=view;return 0;
 }
 static IOReturn dropViews(void *p,void *task,uint32_t token){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(p);if(!onOwner(nullptr)||task!=self->owner_||token>self->viewCapacity())return kIOReturnBadArgument;
  if(!self->views_)return 0;
  const size_t first=token?token-1:0, end=token?token:self->viewCapacity();
  for(size_t i=first;i<end;++i)if(self->views_[i]){
   const IOReturn status=self->views_[i]->revoke();if(status)return status;self->views_[i]->release();self->views_[i]=nullptr;}
  return 0;
 }
public:
 bool initWithTask(task_t task,void *security,UInt32 type,OSDictionary *properties) override {
  if(!IOUserClient::initWithTask(task,security,type,properties))return false;owner_=task;session_=new Ace6NativeClientSession;return session_!=nullptr;
 }
 Ace6ClientAdmissionProbe *admission_probe_=nullptr;
 static void probeAdmission(void *v){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  if(g.platform.leased_route&&!g.platform.leased_route->available()){self->leased_result_=kIOReturnBusy;return;}
  self->leased_result_=0;
  const Ace6NativeClientEnvironment env={self,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,nullptr},
   g.platform.leased_route?+[](void *){return g.platform.leased_route->completed();}:nullptr,g.platform.device_info,nullptr,
   g.command_proofs.idle?+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}:nullptr};
  if(!self->admission_probe_->run(self->owner_,env,g.platform.leased_route?g.command_ring:nullptr,g.platform.leased_route,
   g.platform.leased_route?+[](void *){return g.command_proofs.stopped(g.command_proofs.cookie);}:nullptr)){
   hakios_tl("ACE6 IOCLIENT LEASE ADMISSION BLOCKED stage=%u jobs=%u\n",self->admission_probe_->stage(),self->admission_probe_->gpuJobs());lose();return;}
  hakios_tl("ACE6 IOCLIENT LEASE ADMISSION PASS; two live sessions, scoped maps, independent close, all mappings retired.\n");
  if(g.platform.leased_route)hakios_tl("ACE6 IOCLIENT LEASE GPU PASS jobs=%u fences=%u,%u,%u words=12288 sessions=2 independent-close=1 all-retired=1\n",
   self->admission_probe_->gpuJobs(),self->admission_probe_->fence(0),self->admission_probe_->fence(1),self->admission_probe_->fence(2));
 }
 IOReturn openSession(){
  if(leased_client_){
   if(execute(this,openLeased,this)){leased_uncertain_=true;lose();return kIOReturnNotReady;}
   if(leased_result_&&!safe())lose();return leased_result_;
  }
  if(g.platform.leased_admission_probe){
   admission_probe_=new Ace6ClientAdmissionProbe;
   if(!admission_probe_||execute(this,probeAdmission,this)){lose();return kIOReturnNotReady;}
   if(leased_result_==kIOReturnBusy){delete admission_probe_;admission_probe_=nullptr;return kIOReturnBusy;}
   if(get(&g.lost)||!admission_probe_->canReturn()){lose();return kIOReturnNotReady;}
   delete admission_probe_;admission_probe_=nullptr;
  }
  Ace6NativeClientEnvironment env={this,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,g.fixed_ib&&g.fixed_ib->fillMode()?+[](void *){
#ifdef ACE6_CLIENT_IOKIT_HOST
 std::this_thread::yield();
#else
 __asm__ volatile("yield" ::: "memory");
#endif
 return 0;}:nullptr},g.command_proofs.completed?+[](void *){return g.command_proofs.completed(g.command_proofs.cookie);}:nullptr,g.platform.device_info,g.platform.capture,g.command_proofs.idle?+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}:nullptr};
  env.command_available=g.command_proofs.available?+[](void *){return g.command_proofs.available(g.command_proofs.cookie);}:nullptr;
  env.drain_desktop_fence=desktop_render_;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(desktop_render_){
   env.object_capacity=viewCapacity();
   env.allocation_failure=logDesktopAllocation;
  }
#endif
  return session_->open(owner_,env,g.platform.device_info?g.platform.device_info->va_start:0x800000,g.platform.device_info?g.platform.device_info->va_size:0x800000,g.command_ring,g.fixed_ib);}
 void leasedClient(){leased_client_=true;}
 void desktopRenderClient(){desktop_render_=true;}
 bool isLeasedClient()const{return leased_client_;}
 bool desktopPending()const{
  return desktop_render_&&session_&&!get(&closing_)&&g.fixed_ib&&g.fixed_ib->automaticMode()&&
   g.fixed_ib->fill()->outstanding();
 }
 IOReturn serviceDesktop(){
  if(!desktopPending())return 0;
  const auto status=session_->pollDesktopCompletion();
  return status==kIOReturnBusy?0:status;
 }
 // Only inspect client state while g.calls excludes methods and close.
 bool needsCompletionPoll()const{return admission_pending_||
  (autonomous_completion_&&leased_queue_&&leased_queue_->outstanding());}
 // g.calls excludes client methods and close while the VM owner polls.
 IOReturn serviceCompletion(){
  if(!autonomous_completion_||get(&closing_)||!leased_queue_||!leased_queue_->outstanding())return 0;
  const auto status=session_->pollAutomaticCompletion();
  if(!status&&!leased_queue_->outstanding()){++autonomous_retired_;++g.autonomous_completed;notifyCompletion();}
  return status==kIOReturnBusy||status==kIOReturnTimeout?0:status;
 }
 bool safe()const{return !leased_uncertain_&&!leased_held_&&(!leased_queue_||leased_queue_->canReturn())&&!admission_probe_&&session_&&session_->canReturn();}
 IOReturn drain(){
  __atomic_store_n(&closing_,1,__ATOMIC_RELEASE);if(!session_)return 0;(void)session_->seal();
  const IOReturn status=session_->shutdown();
  if(status==kIOReturnBusy){__atomic_store_n(&closing_,0,__ATOMIC_RELEASE);return status;}
  if(status||!session_->canReturn()||display_leased_||display_view_||display_map_){lose();return status?status:kIOReturnNotReady;}
  if(leased_held_){
   if(execute(this,releaseLeased,this)){leased_uncertain_=true;lose();return kIOReturnNotReady;}
   if(leased_result_){lose();return leased_result_;}
  }
  observeWrite();notifyCompletion();return 0;
 }
 // Called with g.calls held. Sleep releases it so the VM owner can retire
 // DMA and other clients can submit/close. events is acquired before dropping
 // calls: completion cannot slip between the predicate and sleep registration.
 IOReturn waitCompletion(const Ace6LeasedCompletionWaitRequest &request,Ace6LeasedCompletionStatus *out){
  if(current_task()!=owner_)return kIOReturnNotPermitted;
  if(!leased_client_||!leased_queue_||!autonomous_completion_)return kIOReturnUnsupported;
  if(!request.fence||request.timeout_ns>100000000)return kIOReturnBadArgument;
  const uint64_t limit=nowUs(nullptr)+(request.timeout_ns+999)/1000;
  ++g.completion_waits;
  for(;;){
   if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
   if(!leased_queue_->ownsFence(request.fence))return kIOReturnBadArgument;
   if(leased_queue_->fenceCompleted(request.fence)){
    *out={leased_queue_->fence,leased_queue_->completedFence(),autonomous_retired_,0,1};return 0;
   }
   const uint64_t now=nowUs(nullptr);
   if(now>=limit){++g.completion_timeouts;return kIOReturnTimeout;}
   AbsoluteTime deadline=0;clock_interval_to_deadline(uint32_t(limit-now),kMicrosecondScale,&deadline);
   IOLockLock(g.events);++g.completion_sleeps;IOLockUnlock(g.calls);
   (void)IOLockSleepDeadline(g.events,&g.completion_event,deadline,THREAD_UNINT);
   IOLockUnlock(g.events);IOLockLock(g.calls);
   // Spurious wakeups and timeout races always recheck the owned timeline.
  }
 }
 static void cancelAdmission(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  s->admission_cancelled_=onOwner(nullptr)&&g.platform.leased_route&&
   g.platform.leased_route->cancelWait(s->leased_queue_);
 }
 // g.calls held, copied request only. A Busy result published no work.
 // Sleep on the RPC caller, allowing the VM worker to acknowledge DMA and
 // serve peers. Retry validation and FIFO binding on that worker each time.
 IOReturn submitAdmission(const NativeAdrenoAbiSubmit &request,void *out,size_t bytes){
  if(admission_pending_)return kIOReturnBusy;
  admission_pending_=true;++g.admission_calls;
  const uint64_t limit=nowUs(nullptr)+admission_budget_us_;IOReturn status=kIOReturnNotReady;
  for(;;){
   if(get(&closing_)||get(&g.closing)||get(&g.lost)){status=kIOReturnNotReady;break;}
   const uint32_t epoch=get(&g.completion_event);
   status=session_->call(current_task(),NativeAdrenoMethodSubmit,&request,sizeof request,out,bytes);
   if(status!=kIOReturnBusy)break;
   const uint64_t now=nowUs(nullptr);
   if(now>=limit){++g.admission_timeouts;status=kIOReturnTimeout;break;}
   AbsoluteTime deadline=0;clock_interval_to_deadline(uint32_t(limit-now),kMicrosecondScale,&deadline);
   IOLockLock(g.events);
   // The worker can retire another queue during this RPC's before-action.
   // Do not sleep through that notification after observing Busy.
   if(epoch!=get(&g.completion_event)){++g.admission_epoch_retries;IOLockUnlock(g.events);continue;}
   ++g.admission_sleeps;IOLockUnlock(g.calls);
   (void)IOLockSleepDeadline(g.events,&g.completion_event,deadline,THREAD_UNINT);
   IOLockUnlock(g.events);IOLockLock(g.calls);
  }
  if(!status)++g.admission_completed;
  else if(!get(&g.lost)&&!get(&closing_)&&!get(&g.closing)){
   // An expired/refused request must not leave a stale FIFO reservation.
   // Executor uncertainty retains the session and blocks safe return.
   admission_cancelled_=false;
   if(execute(this,cancelAdmission,this)||!admission_cancelled_){
    leased_uncertain_=true;lose();status=kIOReturnNotReady;
   }else notifyCompletion();
  }
  admission_pending_=false;return status;
 }
 IOReturn externalMethod(uint32_t method,IOExternalMethodArguments *args,IOExternalMethodDispatch *,OSObject *,void *) override {
  if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
  if(desktop_render_&&!desktopRenderMethod(method))return kIOReturnUnsupported;
  if(!args||args->scalarInputCount||args->scalarOutputCount||args->asyncWakePort||args->structureInputDescriptor||args->structureOutputDescriptor)return kIOReturnBadArgument;
  if(method==Ace6DisplayMethodAcquire){
   if(leased_client_)return kIOReturnUnsupported;
   if(args->structureInputSize||args->structureOutputSize!=sizeof(Ace6DisplayClientInfo)||!args->structureOutput)return kIOReturnBadArgument;
   IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
   if(current_task()!=owner_)status=kIOReturnNotPermitted;
   else if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
    Ace6DisplayClientInfo info{};status=acquireDisplay(&info);if(!status)memcpy(args->structureOutput,&info,sizeof info);}
   IOLockUnlock(g.calls);return status;
  }
  IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
  if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
   // A userspace native WaitFence must not occupy the VM owner until DMA
   // completes. Kernel-owner diagnostic calls retain the synchronous path:
   // the owner cannot sleep waiting for its own completion service.
   if(method==NativeAdrenoMethodWaitFence&&leased_queue_&&!onOwner(nullptr)){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(args->structureInputSize!=sizeof(NativeAdrenoAbiWaitFence)||!args->structureInput||args->structureOutputSize)status=kIOReturnBadArgument;
    else{NativeAdrenoAbiWaitFence request{};memcpy(&request,args->structureInput,sizeof request);
     if(request.timeout_ns>100000000||!leased_queue_->ownsFence(request.fence))status=kIOReturnBadArgument;
     else{++g.native_wait_calls;
      if(!autonomous_completion_){autonomous_completion_=true;++g.native_wait_enabled;}
      Ace6LeasedCompletionStatus out{};
      status=waitCompletion({request.fence,request.timeout_ns},&out);
      if(!status){++g.native_wait_completed;
       if(!leased_queue_->ownsLatestFence(request.fence))++g.historical_waits;}
     }
    }
   }else if(method==NativeAdrenoMethodSubmit&&leased_queue_&&!onOwner(nullptr)){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(args->structureInputSize!=sizeof(NativeAdrenoAbiSubmit)||!args->structureInput||
      args->structureOutputSize!=sizeof(NativeAdrenoAbiSubmitReply)||!args->structureOutput)status=kIOReturnBadArgument;
    else{
     NativeAdrenoAbiSubmit request{};memcpy(&request,args->structureInput,sizeof request);
     if(request.wait_timeout_ns>100000000||(!request.wait_fence&&request.wait_timeout_ns)||
       (request.wait_fence&&!leased_queue_->ownsFence(request.wait_fence)))status=kIOReturnUnsupported;
     else{
      status=0;
      // An unfinished predecessor must not pin the VM owner in callInner.
      // Only the caller sleeps. After wake, the session still validates the
      // complete request and reacquires its fair turn on the shared ring.
      if(request.wait_fence&&!leased_queue_->fenceCompleted(request.wait_fence)){
       if(!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue)status=kIOReturnUnsupported;
       else{
        autonomous_completion_=true;++g.dependent_waits;Ace6LeasedCompletionStatus out{};
        status=waitCompletion({request.wait_fence,request.wait_timeout_ns},&out);
        if(!status)++g.dependent_completed;
       }
      }
      if(!status){
       const bool historical=request.wait_fence&&!leased_queue_->ownsLatestFence(request.wait_fence);
       status=admission_enabled_?submitAdmission(request,args->structureOutput,args->structureOutputSize):
        session_->call(current_task(),method,&request,sizeof request,args->structureOutput,args->structureOutputSize);
       if(!status&&request.wait_fence)++g.dependent_submits;
       if(!status&&historical)++g.historical_dependencies;
      }
     }
    }
   }else if(method==0x7304){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_||onOwner(nullptr))status=kIOReturnUnsupported;
    else if(args->structureInputSize!=sizeof(uint64_t)||!args->structureInput||args->structureOutputSize)status=kIOReturnBadArgument;
    else if(admission_pending_||leased_queue_->outstanding())status=kIOReturnBusy;
    else{uint64_t budget=0;memcpy(&budget,args->structureInput,sizeof budget);
     if(!budget||budget>2000000000ull)status=kIOReturnBadArgument;
     else{admission_budget_us_=(budget+999)/1000;admission_enabled_=true;autonomous_completion_=true;status=0;}}
   }else if(method==Ace6LeasedSubmitAdmissionEnable){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_||onOwner(nullptr))status=kIOReturnUnsupported;
    else if(args->structureInputSize||args->structureOutputSize)status=kIOReturnBadArgument;
    else if(admission_pending_||leased_queue_->outstanding())status=kIOReturnBusy;
    else{admission_enabled_=true;autonomous_completion_=true;status=0;}
   }else if(method==Ace6LeasedCompletionWait){
    if(args->structureInputSize!=sizeof(Ace6LeasedCompletionWaitRequest)||!args->structureInput||
       args->structureOutputSize!=sizeof(Ace6LeasedCompletionStatus)||!args->structureOutput)status=kIOReturnBadArgument;
    else{Ace6LeasedCompletionWaitRequest request{};memcpy(&request,args->structureInput,sizeof request);
     Ace6LeasedCompletionStatus out{};status=waitCompletion(request,&out);if(!status)memcpy(args->structureOutput,&out,sizeof out);}
   }else if(method==Ace6LeasedCompletionEnable||method==Ace6LeasedCompletionQuery){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_)status=kIOReturnUnsupported;
    else if(args->structureInputSize)status=kIOReturnBadArgument;
    else if(method==Ace6LeasedCompletionEnable){
     if(args->structureOutputSize)status=kIOReturnBadArgument;
     else if(leased_queue_->outstanding())status=kIOReturnBusy;
     else{autonomous_completion_=true;status=0;}
    }else if(args->structureOutputSize!=sizeof(Ace6LeasedCompletionStatus)||!args->structureOutput)status=kIOReturnBadArgument;
    else{const Ace6LeasedCompletionStatus out{leased_queue_->fence,leased_queue_->completedFence(),autonomous_retired_,unsigned(leased_queue_->outstanding()),unsigned(autonomous_completion_)};
     memcpy(args->structureOutput,&out,sizeof out);status=0;}
   }else{
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
    if(desktop_render_){
     __atomic_store_n(&g.desktop_since,nowUs(nullptr),__ATOMIC_RELAXED);
     __atomic_store_n(&g.desktop_method,method+1,__ATOMIC_RELEASE);
    }
#endif
    status=session_->call(current_task(),method,args->structureInput,args->structureInputSize,args->structureOutput,args->structureOutputSize);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
    if(desktop_render_)__atomic_store_n(&g.desktop_method,0,__ATOMIC_RELEASE);
#endif
   }
  }
  if(status==kIOReturnTimeout){g.last_timeout_method=method;g.last_timeout_status=uint32_t(status);
   if(!desktop_render_||method!=NativeAdrenoMethodWaitFence)
    hakios_tl("ACE6 CLIENT TIMEOUT method=%u status=%x admission=%u completion=%u\n",method,unsigned(status),g.admission_timeouts,g.completion_timeouts);}
  if(desktop_render_&&method==NativeAdrenoMethodWaitFence&&status==kIOReturnTimeout&&
     current_task()==owner_&&args->structureInput&&args->structureInputSize==sizeof(NativeAdrenoAbiWaitFence)){
   NativeAdrenoAbiWaitFence request{};
   memcpy(&request,args->structureInput,sizeof request);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   // Turnip uses timeout=0 for a normal non-blocking fence query.
   if(!request.timeout_ns)add(&g.desktop_polls);
   else add(&g.desktop_wait_timeouts);
#endif
   if(request.timeout_ns)hakios_tl("ACE6 DESKTOP FENCE TIMEOUT fence=%llu budget_ns=%llu\n",request.fence,request.timeout_ns);
  }
  if(desktop_render_&&method==NativeAdrenoMethodSubmit&&status==kIOReturnBusy){
   if(!desktop_submit_busy_logged_){
    desktop_submit_busy_logged_=true;
    hakios_tl("ACE6 DESKTOP SUBMIT RETRY reason=busy\n");
   }
  }else if(desktop_render_&&status&&status!=kIOReturnTimeout&&desktop_failures_logged_<12){
   ++desktop_failures_logged_;
   hakios_tl("ACE6 DESKTOP RPC FAILURE method=%u status=%x\n",method,unsigned(status));
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(method==NativeAdrenoMethodBoAlloc&&current_task()==owner_&&args->structureInput&&
      args->structureInputSize==sizeof(NativeAdrenoAbiBoAlloc)){
    NativeAdrenoAbiBoAlloc request{};
    memcpy(&request,args->structureInput,sizeof request);
    hakios_tl("ACE6 DESKTOP ALLOC FAILURE bytes=%llu align_log2=%u contiguous=%u status=%x\n",
     request.bytes,request.align_log2,request.contiguous,unsigned(status));
   }
   // The fixed queue preserves its PM4 rejection independently of later waits.
   if(method==NativeAdrenoMethodSubmit&&status==kIOReturnUnsupported){
    uint32_t reason[4]{},detail[4]{};
    if(hakios_ace6_gpu_fill_diagnostic(16,reason)&&reason[0]==200&&
       hakios_ace6_gpu_fill_diagnostic(17,detail)){
     hakios_tl("ACE6 DESKTOP SUBMIT REJECT reason=%u where=0x%08x%08x detail=0x%08x%08x count=0x%08x%08x\n",
      reason[1],reason[3],reason[2],detail[1],detail[0],detail[3],detail[2]);
     uint32_t marker[4]{};
     if(hakios_ace6_gpu_fill_diagnostic(23,marker)&&marker[0]==1){
      // The automatic queue saves the 16 texture words starting at the rejected descriptor.
      for(unsigned page=12;page<16;++page){
       uint32_t words[4]{};
       if(hakios_ace6_gpu_fill_diagnostic(page,words))
        hakios_tl("ACE6 DESKTOP TEXTURE REJECT WORDS first=%u %08x %08x %08x %08x\n",
         (page-12)*4,words[0],words[1],words[2],words[3]);
      }
     }
     if(reason[1]==102||reason[1]==161||reason[1]==177){
      for(unsigned page=18;page<23;++page){
       uint32_t words[4]{};
       if(hakios_ace6_gpu_fill_diagnostic(page,words))
        hakios_tl("ACE6 DESKTOP PM4 REJECT WORDS page=%u %08x %08x %08x %08x\n",
         page,words[0],words[1],words[2],words[3]);
      }
      if(reason[1]==102||reason[1]==177){
       uint32_t owner[20]{};bool complete=true;
       for(unsigned page=18;page<23;++page){uint32_t words[4]{};
        if(!hakios_ace6_gpu_fill_diagnostic(page,words)){complete=false;break;}
        for(unsigned n=0;n<4;++n)owner[(page-18)*4+n]=words[n];
       }
       if(complete&&owner[0]==0x4f574e52u){
        const uint64_t va=(uint64_t(owner[3])<<32)|owner[2],bytes=(uint64_t(owner[5])<<32)|owner[4];
        const uint64_t previous_handle=(uint64_t(owner[7])<<32)|owner[6],previous_iova=(uint64_t(owner[9])<<32)|owner[8],previous_bytes=(uint64_t(owner[11])<<32)|owner[10];
        const uint64_t next_handle=(uint64_t(owner[13])<<32)|owner[12],next_iova=(uint64_t(owner[15])<<32)|owner[14],next_bytes=(uint64_t(owner[17])<<32)|owner[16];
        hakios_tl("ACE6 DESKTOP OWNER MISS kind=%u va=0x%llx bytes=0x%llx previous-handle=0x%llx previous-iova=0x%llx previous-bytes=0x%llx next-handle=0x%llx next-iova=0x%llx next-bytes=0x%llx\n",
         owner[1],(unsigned long long)va,(unsigned long long)bytes,(unsigned long long)previous_handle,(unsigned long long)previous_iova,(unsigned long long)previous_bytes,
         (unsigned long long)next_handle,(unsigned long long)next_iova,(unsigned long long)next_bytes);
       }
      }
     }
    }
   }
#endif
  }
  if(!leased_client_&&method==NativeAdrenoMethodSubmit)add(&g.submit_attempts);
  if(leased_client_&&method==NativeAdrenoMethodSubmit&&status==kIOReturnBusy)add(&g.leased_busy);
  if(!status){
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(desktop_render_&&method==NativeAdrenoMethodSubmit&&desktop_submits_logged_<16){
    NativeAdrenoAbiSubmitReply reply{};
    memcpy(&reply,args->structureOutput,sizeof reply);
    ++desktop_submits_logged_;
    hakios_tl("ACE6 DESKTOP SUBMIT ACCEPT fence=%llu\n",reply.fence);
   }
   if(desktop_render_&&method==NativeAdrenoMethodWaitFence&&desktop_waits_logged_<16){
    NativeAdrenoAbiWaitFence request{};
    memcpy(&request,args->structureInput,sizeof request);
    if(request.fence>desktop_last_wait_logged_){
     desktop_last_wait_logged_=request.fence;
     ++desktop_waits_logged_;
     hakios_tl("ACE6 DESKTOP FENCE COMPLETE fence=%llu\n",request.fence);
    }
   }
#endif
   if(leased_client_){if(method==NativeAdrenoMethodGetDeviceInfo)add(&g.leased_queries);}
   else{observeWrite();if(method==NativeAdrenoMethodGetDeviceInfo)add(&g.device_info_queries);if(method==NativeAdrenoMethodBoAlloc)add(&g.bo_allocs);if(method==NativeAdrenoMethodBoImport)add(&g.bo_imports);if(method==NativeAdrenoMethodBoMap)add(&g.bo_maps);if(method==NativeAdrenoMethodBoFree)add(&g.bo_frees);}
  }if(session_->transportLost())lose();IOLockUnlock(g.calls);return status;
 }
 IOReturn clientMemoryForType(UInt32 token,IOOptionBits *options,IOMemoryDescriptor **memory) override {
  if(memory)*memory=nullptr;if(!memory||!options)return kIOReturnBadArgument;
  if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
  IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
  if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
   status=session_->view(current_task(),token);if(!status&&token&&token<=viewCapacity()&&views_&&views_[token-1]){
    views_[token-1]->retain();*memory=views_[token-1];*options=kIOMapAnywhere|kIOMapWriteCombineCache;}else if(!status)status=kIOReturnNotReady;
  }
  if(session_->transportLost())lose();IOLockUnlock(g.calls);return status;
 }
 IOReturn clientClose() override {
  if(get(&closing_))return 0;IOLockLock(g.calls);const IOReturn status=drain();bool drop=false;
  if(!status&&g.active==this){g.active=nullptr;add(&g.closes);drop=true;}
  if(!status&&leased_client_)for(auto &client:g.leased)if(client==this){client=nullptr;add(&g.leased_closes);drop=true;break;}
  IOLockUnlock(g.calls);
  if(!status)terminate();if(drop)release();return status;
 }
 IOReturn clientDied() override {if(!get(&closing_)){died_=true;add(leased_client_?&g.leased_deaths:&g.deaths);}return clientClose();}
 void free() override {
  if(leased_uncertain_||leased_held_||(leased_queue_&&!leased_queue_->canReturn())||admission_probe_||display_leased_||display_view_||display_map_||(session_&&!session_->canReturn())){lose();return;}
  if(views_){
   for(size_t i=0;i<viewCapacity();++i)if(views_[i]){lose();return;}
#ifdef ACE6_CLIENT_IOKIT_HOST
   delete[] views_;
#else
   IODelete(views_,ViewPtr,viewCapacity());
#endif
   views_=nullptr;
  }
  if(leased_queue_){delete leased_queue_;leased_queue_=nullptr;}
  if(session_){delete session_;session_=nullptr;}
  IOUserClient::free();
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticClient,IOUserClient);
namespace {
int serviceBeforeDispatch(void *){
 // Every executor producer holds g.calls until its synchronous action returns.
 // The VM owner can therefore service peer queues here without acquiring that
 // lock, before notifying the producer. The target session's own take() may
 // already be held; Busy safely defers it. An idle tick services the last job.
 if(!onOwner(nullptr)||get(&g.lost))return -1;
 // Stop may already have sealed admission while an accepted action is still
 // awaiting dispatch. Let that action drain through the original stop path.
 if(get(&g.closing))return 0;
 const uint32_t before=g.autonomous_completed;
 for(auto *client:g.leased)if(client&&client->serviceCompletion()){
  lose();return -1;
 }
 g.autonomous_dispatch_retired+=g.autonomous_completed-before;return 0;
}
}

class Ace6NativeVmDiagnosticService final : public IOService {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticService);
public:
 IOReturn newUserClient(task_t task,void *security,UInt32 type,OSDictionary *properties,IOUserClient **handler) override {
  const bool leased=type==ACE6_LEASED_CLIENT_TYPE,desktop=type==ACE6_DESKTOP_RENDER_TYPE;
  if(handler)*handler=nullptr;if(!handler||(type!=NativeAdrenoAbiVersion&&!desktop&&(!leased||!g.platform.leased_clients)))return kIOReturnBadArgument;
  if(!task||task==kernel_task||task!=current_task())return kIOReturnNotPermitted;
  if(desktop){if(!desktopRenderCaller(task))return kIOReturnNotPermitted;}
  else{const IOReturn privilege=IOUserClient::clientHasPrivilege(task,kIOClientPrivilegeAdministrator);if(privilege)return privilege;}
  if(!get(&g.published)||get(&g.closing)||get(&g.lost)||get(&g.command_scope_ended))return kIOReturnNotReady;
  auto *client=new Ace6NativeVmDiagnosticClient;if(!client)return kIOReturnNoMemory;
  if(!client->initWithTask(task,security,type,properties)){client->release();return kIOReturnNoMemory;}
  if(leased)client->leasedClient();
  if(desktop)client->desktopRenderClient();
  const bool attached=client->attach(this);if(!attached||!client->start(this)){if(attached)client->detach(this);client->release();return kIOReturnNotReady;}
  IOLockLock(g.calls);IOReturn status=kIOReturnBusy;bool held=false;
  if(leased&&!get(&g.closing)&&!get(&g.lost)){
   for(auto &slot:g.leased)if(!slot){
    slot=client;client->retain();held=true;status=client->openSession();
    if(!status){add(&g.leased_opens);const unsigned count=leasedCount();if(count>g.leased_peak)g.leased_peak=count;}
    if(status&&client->safe()){slot=nullptr;held=false;client->release();}break;
   }
  }else if(!leased&&!g.active&&!get(&g.closing)&&!get(&g.lost)){
   g.active=client;client->retain();held=true;status=client->openSession();if(!status)add(&g.opens);
   if(status&&client->safe()){g.active=nullptr;held=false;client->release();}
  }
  IOLockUnlock(g.calls);
  if(desktop)hakios_tl("ACE6 DESKTOP RENDER OPEN status=%x object-limit=%u\n",
   unsigned(status),status?0u:Ace6AutomaticSubmission::MaxTrackedObjects);
  if(status){if(!held)client->detach(this);client->release();return status;}*handler=client;return 0;
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticService,IOService);

#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" bool Ace6DesktopPresentCaller(task_t task){
 return task==current_task()&&desktopRenderCaller(task);
}
#endif

extern "C" IOReturn ace6_native_client_iokit_start(const Ace6NativeClientIokitPlatform *platform){
 if(get(&g.initialized)||!platform||!platform->live_vm||!platform->live_vm(platform->cookie))return kIOReturnBadArgument;
 if(platform->leased_gpu&&(!platform->leased_clients||!platform->leased_route||!g.command_ring||
  !g.command_proofs.idle||!g.command_proofs.stopped))return kIOReturnBadArgument;
 __atomic_store_n(&g.initialized,1,__ATOMIC_RELEASE);g.owner=current_thread();g.platform=*platform;g.calls=IOLockAlloc();g.events=IOLockAlloc();
 if(!g.calls||!g.events){lose();return kIOReturnNoMemory;}
 if(platform->leased_clients&&(!platform->device_info||!g.leased_pool.configure(g.leased_slots,2,Ace6LeasedWindowStart,Ace6LeasedWindowEnd))){lose();return kIOReturnNotReady;}
 if(g.channel.configure({nullptr,nowUs,onOwner,wakeOwner,waitDone,notifyDone,serviceBeforeDispatch})){lose();return kIOReturnNotReady;}
 auto *service=new Ace6NativeVmDiagnosticService;if(!service||!service->init()||!service->attach(IOService::getPlatform())){
  if(service)service->release();lose();return kIOReturnNoMemory;}
 g.service=service;service->setName("Ace6NativeVmDiagnostic");
 if(g.fixed_ib)service->setProperty("Ace6FixedNop",true);
 if(g.fixed_ib&&g.fixed_ib->writeMode())service->setProperty("Ace6FixedWrite",true);
 if(g.fixed_ib&&g.fixed_ib->crossPage())service->setProperty("Ace6FixedCross",true);
 if(g.fixed_ib&&g.fixed_ib->repeatMode())service->setProperty("Ace6FixedRepeat",true);
 __atomic_store_n(&g.published,1,__ATOMIC_RELEASE);service->registerService();return 0;
}
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" uint64_t ace6_gpu_submission_us(void){return nowUs(nullptr);}
extern "C" void ace6_desktop_rpc_progress(void){
 // The worker must never take g.calls while a client is waiting for it.
 const uint32_t active=get(&g.desktop_method);
 const uint64_t began=__atomic_load_n(&g.desktop_since,__ATOMIC_RELAXED),now=nowUs(nullptr);
 hakios_tl("ACE6 DESKTOP RPC PROGRESS active=%u method=%u age-ms=%u channel=%u poll-misses=%u wait-timeouts=%u alloc=%u imports=%u frees=%u\n",
  unsigned(active!=0),active?active-1:0,active&&now>=began?unsigned((now-began)/1000):0,g.channel.state(),
  get(&g.desktop_polls),get(&g.desktop_wait_timeouts),get(&g.bo_allocs),get(&g.bo_imports),get(&g.bo_frees));
}
#endif
extern "C" IOReturn ace6_native_client_iokit_pump(uint32_t wait_us){
 if(!get(&g.initialized)||!onOwner(nullptr)||wait_us>100000)return kIOReturnBadArgument;
 // Completion is polled, not interrupt driven. An active queue must not
 // inherit the idle 100ms wait (the caller admission budget is also 100ms).
 // Never block on calls: its owner may be waiting for this worker's RPC.
 bool poll=false;
 if(IOLockTryLock(g.calls)){
  if(g.active&&g.active->desktopPending())poll=true;
  for(auto *client:g.leased)if(client&&client->needsCompletionPoll()){poll=true;break;}
  IOLockUnlock(g.calls);
 }else poll=true;
 if(poll&&wait_us>1000){wait_us=1000;++g.completion_poll_ticks;}
 IOLockLock(g.events);if(g.channel.state()!=2&&wait_us&&!get(&g.lost)){AbsoluteTime deadline=0;clock_interval_to_deadline(wait_us,kMicrosecondScale,&deadline);
  (void)IOLockSleepDeadline(g.events,&g.request_event,deadline,THREAD_UNINT);}IOLockUnlock(g.events);
 const int result=g.channel.poll();if(result<0){lose();return kIOReturnNotReady;}
 // Never block on calls: a producer may hold it while awaiting this channel.
 // A missed lock acquisition is serviced at the next bounded worker tick.
 if(!get(&g.closing)&&!get(&g.lost)&&IOLockTryLock(g.calls)){
  IOReturn status=g.active?g.active->serviceDesktop():0;
  if(!status)for(auto *client:g.leased)if(client&&(status=client->serviceCompletion()))break;
  IOLockUnlock(g.calls);if(status){lose();return status;}
 }
 return 0;
}
extern "C" IOReturn ace6_native_client_iokit_stop(void){
 if(!get(&g.initialized)||!onOwner(nullptr))return kIOReturnBadArgument;if(get(&g.finished))return 0;
 __atomic_store_n(&g.closing,1,__ATOMIC_RELEASE);if(get(&g.lost))return kIOReturnNotReady;
 if(!IOLockTryLock(g.calls))return kIOReturnBusy;Ace6NativeVmDiagnosticClient *client=g.active;
 if(client){const IOReturn status=client->drain();if(status){IOLockUnlock(g.calls);return status;}g.active=nullptr;add(&g.closes);}
 Ace6NativeVmDiagnosticClient *leased[2]{};
 for(unsigned n=0;n<2;++n)if(g.leased[n]){
  auto *c=g.leased[n];const IOReturn status=c->drain();if(status){IOLockUnlock(g.calls);return status;}
  leased[n]=c;
 }
 if((g.platform.leased_clients&&!g.leased_pool.canReturn())||!g.channel.seal()){lose();IOLockUnlock(g.calls);return kIOReturnNotReady;}
 if(g.autonomous_completed)hakios_tl("ACE6 LEASE AUTONOMOUS COMPLETION retired=%u worker-poll=1 user-wait-required=0\n",g.autonomous_completed);
 if(g.autonomous_completed)hakios_tl("ACE6 LEASE AUTONOMOUS DISPATCH retired=%u before-action=1\n",g.autonomous_dispatch_retired);
 if(g.completion_waits)hakios_tl("ACE6 LEASE COMPLETION WAIT calls=%u sleeps=%u timeouts=%u worker-retired=%u\n",g.completion_waits,g.completion_sleeps,g.completion_timeouts,g.autonomous_completed);
 if(g.native_wait_calls)hakios_tl("ACE6 NATIVE WAIT FENCE calls=%u completed=%u automatic-enable=%u worker-free=1\n",g.native_wait_calls,g.native_wait_completed,g.native_wait_enabled);
 if(g.admission_calls)hakios_tl("ACE6 SUBMIT ADMISSION calls=%u sleeps=%u completed=%u timeouts=%u worker-free=1 fifo=1\n",g.admission_calls,g.admission_sleeps,g.admission_completed,g.admission_timeouts);
 if(g.admission_calls)hakios_tl("ACE6 COMPLETION POLL active-ticks=%u cap-us=1000 idle-us=100000 epoch-retries=%u\n",g.completion_poll_ticks,g.admission_epoch_retries);
 if(g.dependent_submits||g.dependent_waits)hakios_tl("ACE6 DEPENDENT SUBMIT accepted=%u waits=%u completed=%u worker-free=1 fifo=1\n",g.dependent_submits,g.dependent_waits,g.dependent_completed);
 if(g.historical_waits||g.historical_dependencies)hakios_tl("ACE6 OWNED FENCE TIMELINE waits=%u dependencies=%u exact-owner=1 lifetime=connection\n",g.historical_waits,g.historical_dependencies);
 for(unsigned n=0;n<2;++n)if(leased[n]){g.leased[n]=nullptr;add(&g.leased_closes);}
 IOLockUnlock(g.calls);
 for(auto *c:leased)if(c){c->terminate();c->release();}
 if(client){client->terminate();client->release();}if(g.service){g.service->terminate(kIOServiceSynchronous);g.service->detach(IOService::getPlatform());g.service->release();g.service=nullptr;}
 __atomic_store_n(&g.published,0,__ATOMIC_RELEASE);__atomic_store_n(&g.finished,1,__ATOMIC_RELEASE);return 0;
}
extern "C" int ace6_native_client_iokit_can_return(void){return (!g.fixed_ib||get(&g.fixed_retired))&&(!g.command_ring||get(&g.command_stopped))&&(!get(&g.initialized)||(get(&g.finished)&&!get(&g.lost)&&g.channel.canReturn()));}
extern "C" IOReturn ace6_native_client_iokit_start_fixed_nop(const Ace6NativeClientIokitPlatform *p,NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs,Ace6FrozenNopIb *fixed){
 if(get(&g.initialized)||g.fixed_ib||g.command_ring||!p||!p->live_vm||!ring||!fixed||!proofs||!proofs->running||!proofs->stopped||
  !ring->attached()||ring->poisoned()||ring->writeIndex()!=23||ring->lastSubmitted()!=1||ring->completedFence()!=1||
  !ring->memptrs()||ring->memptrs()[0]!=23||ring->memptrs()[1]!=1||
  proofs->running(proofs->cookie)!=1||proofs->stopped(proofs->cookie)!=0||
  !fixed->ready(p->live_vm(p->cookie)))return kIOReturnNotReady;
 g.fixed_ib=fixed;return ace6_native_client_iokit_start_commands(p,ring,proofs);
}
extern "C" IOReturn ace6_native_client_iokit_fixed_nop_retired(void){
 if(!onOwner(nullptr)||!g.fixed_ib||!get(&g.finished)||get(&g.lost)||!get(&g.command_stopped)||!g.fixed_ib->canReturn())return kIOReturnNotReady;
 __atomic_store_n(&g.fixed_retired,1,__ATOMIC_RELEASE);return 0;
}
extern "C" IOReturn ace6_native_client_iokit_start_commands(const Ace6NativeClientIokitPlatform *p,NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs){
 if(get(&g.initialized)||g.command_ring||!p||!p->live_vm||!proofs||!proofs->running||!proofs->stopped||
  !ring||!ring->attached()||ring->poisoned()||!ring->memptrs()||proofs->running(proofs->cookie)!=1||
  proofs->stopped(proofs->cookie)!=0)return kIOReturnNotReady;
 auto *vm=p->live_vm(p->cookie);if(!vm||vm->poisoned())return kIOReturnNotReady;
 g.command_ring=ring;g.command_vm=vm;g.command_proofs=*proofs;g.command_memptrs=ring->memptrs();
 g.command_iova=ring->ringIova();g.command_fence_iova=ring->memptrsIova();g.command_bytes=ring->ringBytes();
 return ace6_native_client_iokit_start(p);
}
extern "C" IOReturn ace6_native_client_iokit_commands_stopped(void){
 if(!onOwner(nullptr))return kIOReturnNotReady;
 if(get(&g.command_stopped))return 0;
 if(get(&g.command_scope_ended))return kIOReturnNotReady;
 if(!onOwner(nullptr)||!g.command_ring||!get(&g.finished)||!get(&g.closing)||get(&g.lost)||g.active||leasedCount()||(g.platform.leased_clients&&!g.leased_pool.canReturn())||
  !g.channel.canReturn()||!commandIdentity()||g.command_proofs.running(g.command_proofs.cookie)!=0||
  g.command_proofs.stopped(g.command_proofs.cookie)!=1)return kIOReturnNotReady;
 __atomic_store_n(&g.command_stopped,1,__ATOMIC_RELEASE);return 0;
}
extern "C" IOReturn ace6_native_client_iokit_cp_scope_end(void){
 if(!g.command_ring)return 0;
 if(!onOwner(nullptr))return kIOReturnNotReady;
 __atomic_store_n(&g.command_scope_ended,1,__ATOMIC_RELEASE);
 return get(&g.finished)&&get(&g.command_stopped)&&!get(&g.lost)?0:kIOReturnNotReady;
}
extern "C" int ace6_native_client_iokit_report(Ace6NativeClientIokitReport *out){
 if(!out||!g.calls||!IOLockTryLock(g.calls))return 0;
 *out={get(&g.published),get(&g.closing),get(&g.finished),get(&g.lost),get(&g.opens),get(&g.closes),get(&g.map_calls),get(&g.map_denied),get(&g.maps_revoked),get(&g.views_created),get(&g.views_closed),get(&g.task_holds),get(&g.task_drops),g.channel.state(),(g.active?1u:0u)+leasedCount(),get(&g.deaths),get(&g.write_verified),get(&g.device_info_queries),get(&g.bo_allocs),get(&g.bo_maps),get(&g.bo_frees),get(&g.submit_attempts),get(&g.bo_imports),
  get(&g.leased_opens),get(&g.leased_closes),leasedCount(),get(&g.leased_peak),get(&g.leased_queries),get(&g.leased_deaths),
  get(&g.leased_submits),get(&g.leased_completed),get(&g.leased_busy),get(&g.leased_queues_retired),get(&g.leased_held),get(&g.leased_retired)};
 IOLockUnlock(g.calls);return 1;
}
/* Gate/event locks intentionally outlive stale, already-closed Mach ports.
 * No BO, CPU map, task reference or live VM lease may outlive successful stop. */

extern "C" void ace6_native_client_executor_diagnostic(uint32_t out[4]){out[0]=g.channel.failure();out[1]=g.channel.failureState();out[2]=g.channel.state();out[3]=get(&g.lost);}
extern "C" void ace6_native_client_wait_diagnostic(uint32_t out[4]){out[0]=get(&g.admission_timeouts);out[1]=get(&g.completion_timeouts);out[2]=get(&g.last_timeout_method);out[3]=get(&g.last_timeout_status);}
