/* SPDX-License-Identifier: MIT */
/* Authored host peers for the actual diagnostic shell, not XNU definitions. */
#ifndef ACE6_NATIVE_CLIENT_IOKIT_HOST_H
#define ACE6_NATIVE_CLIENT_IOKIT_HOST_H
#include <atomic>
#include <chrono>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>
#include <cstdlib>
using UInt32=uint32_t;using IOVirtualAddress=uintptr_t;using AbsoluteTime=uint64_t;using thread_t=void *;
struct IOAddressRange {uint64_t address,length;};
constexpr unsigned kIOMemoryTypePhysical64=0x100000,kIOMap64Bit=0x08000000,kIOMapReference=0x02000000,kIOMapAnywhere=1,kIOMapCacheMask=0xf00,kIOMapWriteCombineCache=0x400,kIOServiceSynchronous=1;
constexpr unsigned kIOMapUnique=0x04000000,kIOMapStatic=0x01000000;
inline bool host_scanout_enabled=false;
constexpr unsigned THREAD_UNINT=0,THREAD_TIMED_OUT=1,kMicrosecondScale=1000;
inline const char *kIOClientPrivilegeAdministrator="administrator";
inline bool host_admin=true,host_init_fail=false,host_attach_fail=false,host_set_fail=false,host_unmap_fail=false;
inline bool host_iterator_fail=false,host_base_reference_fail=false;
inline std::atomic<unsigned> host_objects{0},host_maps{0},host_task_refs{0};
inline thread_local void *host_task=reinterpret_cast<void *>(2);inline thread_local unsigned host_thread_token;
inline task_t current_task(){return host_task;}inline thread_t current_thread(){return &host_thread_token;}
inline void task_reference(task_t t){if(!t)std::abort();host_task_refs++;}
inline void task_deallocate(task_t t){if(!t||!host_task_refs.load())std::abort();host_task_refs--;}
// Test-owned clock injection; the actual IOKit shell still reads its ordinary
// mach_absolute_time/nowUs path. Never included by a phone kernel build.
inline uint64_t (*host_time_source)()=nullptr;
inline uint64_t mach_absolute_time(){return host_time_source?host_time_source():std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline void absolutetime_to_nanoseconds(uint64_t t,uint64_t *out){*out=t;}
inline void clock_interval_to_deadline(uint32_t n,uint32_t scale,AbsoluteTime *out){*out=mach_absolute_time()+uint64_t(n)*scale;}
struct IOLock {std::mutex mutex;std::condition_variable changed;};
inline IOLock *IOLockAlloc(){return new IOLock;}inline void IOLockFree(IOLock *p){delete p;}
inline void IOLockLock(IOLock *p){p->mutex.lock();}inline void IOLockUnlock(IOLock *p){p->mutex.unlock();}inline bool IOLockTryLock(IOLock *p){return p->mutex.try_lock();}
inline void IOLockWakeup(IOLock *p,void *,bool){p->changed.notify_all();}
inline int IOLockSleepDeadline(IOLock *p,void *,AbsoluteTime deadline,unsigned){
 std::unique_lock<std::mutex> l(p->mutex,std::adopt_lock);const bool timeout=p->changed.wait_until(l,std::chrono::steady_clock::time_point(std::chrono::nanoseconds(deadline)))==std::cv_status::timeout;l.release();return timeout?THREAD_TIMED_OUT:0;}
class OSObject {
 std::atomic<unsigned> refs_{1};
public:OSObject(){host_objects++;}virtual ~OSObject(){host_objects--;}
 virtual void retain(){refs_++;}virtual void release(){if(refs_.fetch_sub(1)==1)free();}virtual void free(){delete this;}
};
#define OSDeclareDefaultStructors(name)
#define OSDefineMetaClassAndStructors(name,base)
#define OSDynamicCast(type,value) dynamic_cast<type *>(value)
class OSSet : public OSObject {
 std::vector<OSObject *> items_;
public:static OSSet *withCapacity(unsigned){return new OSSet;}
 unsigned getCount()const{return (unsigned)items_.size();}OSObject *getAnyObject(){return items_.empty()?nullptr:items_[0];}
 bool containsObject(OSObject *p)const{for(auto *q:items_)if(q==p)return true;return false;}
 OSObject *hostObjectAt(unsigned at){return at<items_.size()?items_[at]:nullptr;}
 bool setObject(OSObject *p){if(host_set_fail)return false;for(auto *q:items_)if(q==p)return true;p->retain();items_.push_back(p);return true;}
 void removeObject(OSObject *p){for(auto i=items_.begin();i!=items_.end();++i)if(*i==p){items_.erase(i);p->release();return;}}
 ~OSSet(){for(auto *p:items_)p->release();}
};
class OSCollectionIterator : public OSObject {
 OSSet *set_;unsigned at_=0;
public:explicit OSCollectionIterator(OSSet *set):set_(set){set_->retain();}
 ~OSCollectionIterator(){set_->release();}
 static OSCollectionIterator *withCollection(OSSet *set){return host_iterator_fail?nullptr:new OSCollectionIterator(set);}
 OSObject *getNextObject(){return set_->hostObjectAt(at_++);}
};
class IOGeneralMemoryDescriptor;
class IOMemoryMap : public OSObject {
 IOGeneralMemoryDescriptor *memory_=nullptr;task_t task_;uint64_t size_,address_;IOOptionBits options_;bool mapped_=false;
 inline static uint64_t next_=0x700000000;
public:IOMemoryMap(task_t task,uint64_t bytes,IOOptionBits flags,uint64_t address=0):task_(task),size_(bytes),address_(address?address:(next_+=0x10000)),options_(flags){}
 void bind(IOGeneralMemoryDescriptor *p);~IOMemoryMap();
 task_t getAddressTask(){return task_;}uint64_t getSize(){return size_;}IOOptionBits getMapOptions(){return options_;}
 uint64_t getAddress(){return address_;}
 IOGeneralMemoryDescriptor *getMemoryDescriptor(){return memory_;}
 IOReturn unmap(){if(host_unmap_fail)return kIOReturnIOError;if(mapped_){mapped_=false;host_maps--;}address_=0;return 0;}
};
class IOGeneralMemoryDescriptor : public IOMemoryDescriptor,public OSObject {
 uint64_t length_=0;std::vector<IOMemoryMap *> maps_;std::vector<IOAddressRange> ranges_;
public:
 void retain()override{OSObject::retain();}void release()override{OSObject::release();}void free()override{OSObject::free();}
 bool initWithOptions(void *raw,UInt32 count,UInt32 offset,task_t,IOOptionBits,void *){
  if(host_init_fail||offset)return false;auto *r=static_cast<IOAddressRange *>(raw);for(unsigned i=0;i<count;++i){length_+=r[i].length;ranges_.push_back(r[i]);}return true;}
 uint64_t getLength()override{return length_;}
 uint64_t getPhysicalSegment(size_t offset,size_t *length,unsigned)override{
  for(const auto &r:ranges_){if(offset<r.length){*length=size_t(r.length-offset);return r.address+offset;}offset-=size_t(r.length);}*length=0;return 0;
 }
 virtual IOMemoryMap *makeMapping(IOMemoryDescriptor *,task_t task,IOVirtualAddress address,IOOptionBits options,IOByteCount,IOByteCount){
  auto *m=reinterpret_cast<IOMemoryMap *>(address);if(options&kIOMapReference){if(!host_base_reference_fail)for(auto *old:maps_)if(old->getAddress()&&old->getAddress()==m->getAddress()&&old->getAddressTask()==task){old->retain();m->release();return old;}m->release();return nullptr;}
  m->bind(this);maps_.push_back(m);return m;}
 void removeHostMap(IOMemoryMap *m){for(auto i=maps_.begin();i!=maps_.end();++i)if(*i==m){maps_.erase(i);return;}}
 IOMemoryMap *createMappingInTask(task_t task,uint64_t address,IOOptionBits flags,uint64_t offset=0,uint64_t bytes=0)override{
  auto *m=new IOMemoryMap(task,bytes?bytes:length_,flags,address);return makeMapping(this,task,reinterpret_cast<uintptr_t>(m),flags|kIOMap64Bit,(size_t)offset,0);}
};
inline void IOMemoryMap::bind(IOGeneralMemoryDescriptor *p){memory_=p;p->retain();mapped_=true;host_maps++;}
inline IOMemoryMap::~IOMemoryMap(){if(mapped_)host_maps--;if(memory_){memory_->removeHostMap(this);memory_->release();}}
class OSDictionary : public OSObject {};class IOUserClient;struct IOExternalMethodDispatch{};
struct IOExternalMethodArguments {uint32_t scalarInputCount=0,scalarOutputCount=0,asyncWakePort=0;void *structureInputDescriptor=nullptr,*structureOutputDescriptor=nullptr;const void *structureInput=nullptr;size_t structureInputSize=0;void *structureOutput=nullptr;size_t structureOutputSize=0;};
class IOService : public OSObject {
 IOService *provider_=nullptr;
public:const char *name=nullptr;bool registered=false,fixed_nop_property=false,fixed_write_property=false,fixed_cross_property=false,fixed_repeat_property=false;
 virtual bool init(){return !host_init_fail;}virtual bool attach(IOService *p){if(host_attach_fail)return false;provider_=p;return true;}
 virtual bool start(IOService *){return true;}virtual void detach(IOService *){provider_=nullptr;}
 virtual bool terminate(unsigned=0){registered=false;provider_=nullptr;return true;}
 virtual IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **){return kIOReturnUnsupported;}
 void setName(const char *n){name=n;}void registerService(){registered=true;}static IOService *getPlatform(){static IOService platform;return &platform;}
 void setProperty(const char *key,bool value){if(std::string(key)=="Ace6FixedNop")fixed_nop_property=value;else if(std::string(key)=="Ace6FixedWrite")fixed_write_property=value;else if(std::string(key)=="Ace6FixedCross")fixed_cross_property=value;else if(std::string(key)=="Ace6FixedRepeat")fixed_repeat_property=value;else std::abort();}
};
class IOUserClient : public IOService {
public:
 virtual bool initWithTask(task_t,void *,UInt32,OSDictionary *){return !host_init_fail;}
 static IOReturn clientHasPrivilege(task_t,const char *){return host_admin?kIOReturnSuccess:kIOReturnNotPermitted;}
 virtual IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,OSObject *,void *){return kIOReturnUnsupported;}
 virtual IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **){return kIOReturnUnsupported;}
 virtual IOReturn clientClose(){return 0;}virtual IOReturn clientDied(){return clientClose();}
 IOMemoryMap *mapClientMemory64(UInt32 token,task_t task,IOOptionBits flags){
  IOOptionBits options=0;IOMemoryDescriptor *descriptor=nullptr;if(clientMemoryForType(token,&options,&descriptor)||!descriptor)return nullptr;
  auto *map=descriptor->createMappingInTask(task,0,flags);descriptor->release();return map;}
};
#endif
