// SPDX-License-Identifier: MIT
// Real native16 memory/VM/client/session; SMMU, task and view callbacks modeled.
#include "NativeClientSession.h"
#include "Ace6DeviceInfo.h"
struct LeasedSessionPeer {
 Peer &p;int task_identity=0;Ace6NativeClientSession session;
 Ace6NativeClientEnvironment environment{};
 NativeAdrenoAbiDeviceInfo facts=Ace6WideDeviceInfo();
 unsigned held=0,dropped=0,executions=0;bool views[256]{},drop_fail=false;int delivery=0;
 LeasedSessionPeer(Peer &peer,Ace6ClientCommandWindowPool &pool,Ace6ClientCommandWindowPool::Lease lease):p(peer){
  environment={this,[](void *v){return static_cast<LeasedSessionPeer *>(v)->p.owner.vm();},
   [](void *v){return int(static_cast<LeasedSessionPeer *>(v)->p.thread);},
   [](void *v,void (*fn)(void *),void *arg){
    auto &s=*static_cast<LeasedSessionPeer *>(v);s.executions++;
    if(s.delivery==1)return -1;
    s.p.thread=s.delivery!=2;fn(arg);s.p.thread=false;return 0;
   },
   [](void *v,void *t){auto &s=*static_cast<LeasedSessionPeer *>(v);CHECK(t==s.task());s.held++;return 0;},
   [](void *v,void *t){auto &s=*static_cast<LeasedSessionPeer *>(v);CHECK(t==s.task()&&s.held);if(s.held==1)for(bool b:s.views)CHECK(!b);s.held--;s.dropped++;},
   [](void *v,void *t,uint32_t token,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes)->IOReturn{
    auto &s=*static_cast<LeasedSessionPeer *>(v);CHECK(s.p.thread&&t==s.task()&&token&&token<=256&&spans&&count&&bytes);
    s.views[token-1]=true;return 0;
   },
   [](void *v,void *t,uint32_t token)->IOReturn{
    auto &s=*static_cast<LeasedSessionPeer *>(v);CHECK(s.p.thread&&t==s.task()&&token<=256);
    if(s.drop_fail)return kIOReturnIOError;
    if(token)s.views[token-1]=false;else for(bool &b:s.views)b=false;return 0;
   },{this,[](void *){return uint64_t(1);},nullptr}};
  environment.device_info=&facts;environment.window_pool=&pool;environment.window_lease=lease;
 }
 void *task(){return &task_identity;}
 IOReturn open(uint64_t start,uint64_t bytes){return session.open(task(),environment,start,bytes);}
 IOReturn info(NativeAdrenoAbiDeviceInfo &out){return session.call(task(),NativeAdrenoMethodGetDeviceInfo,nullptr,0,&out,sizeof(out));}
 template<class I,class O> IOReturn call(unsigned method,const I &in,O &out){return session.call(task(),method,&in,sizeof(in),&out,sizeof(out));}
 template<class I> IOReturn call(unsigned method,const I &in){return session.call(task(),method,&in,sizeof(in),nullptr,0);}
};
static void device_info_case(unsigned kind){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));p.thread=false;
 using Pool=Ace6ClientCommandWindowPool;Pool pool;Pool::Slot slots[4]{};Pool::Lease leases[2]{};
 CHECK(pool.configure(slots,4,0x10000000,0x14000000));
 LeasedSessionPeer a(p,pool,{}),b(p,pool,{});
 CHECK(pool.acquire(a.task(),0x400000,leases)&&pool.acquire(b.task(),0x800000,leases+1));
 a.environment.window_lease=leases[0];b.environment.window_lease=leases[1];
 Ace6ClientCommandWindow wa{},wb{};CHECK(pool.describe(leases[0],a.task(),&wa)&&pool.describe(leases[1],b.task(),&wb));
 if(kind==1){
  // A held task is dropped on ordinary open failure; its claim can be retried.
  fixture.metadata_fail=true;CHECK(a.open(wa.user_start,wa.bytes)==kIOReturnNoMemory);fixture.metadata_fail=false;
  CHECK(a.session.canReturn()&&!a.held&&a.dropped==1&&!pool.boundTo(leases[0],a.task(),&a.session));
  CHECK(pool.claimClient(leases[0],a.task(),&a.session)&&pool.unclaimAfterUnmap(leases[0],a.task(),&a.session,true,true));
 }else if(kind==2){
  a.environment.window_lease=leases[1];CHECK(a.open(wb.user_start,wb.bytes)!=0&&a.session.canReturn()&&!a.held);
 }else if(kind==3){
  CHECK(a.open(wa.user_start+16384,wa.bytes)!=0&&a.session.canReturn()&&!a.held);
  CHECK(!pool.boundTo(leases[0],a.task(),&a.session));
 }else if(kind==4){
  CHECK(pool.closeAdmission(leases[0],a.task())&&pool.releaseAfterUnmap(leases[0],a.task(),true,true));
  Pool::Lease fresh{};CHECK(pool.acquire(a.task(),wa.bytes,&fresh)&&fresh.token!=leases[0].token);
  CHECK(a.open(wa.user_start,wa.bytes)!=0&&a.session.canReturn()&&!a.held);
  CHECK(pool.closeAdmission(fresh,a.task())&&pool.releaseAfterUnmap(fresh,a.task(),true,true));
 }else if(kind==8){
  // Malformed facts and mismatched optional bindings fail before task retain.
  NativeAdrenoAbiDeviceInfo invalid=a.facts;invalid.reserved=1;
  NativeAdrenoAbiDeviceInfo out=a.facts,zero{};
  CHECK(!Ace6ClientDeviceInfo(invalid,pool,leases[0],a.task(),&a.session,&out)&&!memcmp(&out,&zero,sizeof(out)));
  for(unsigned bad=0;bad<5;++bad){
   Ace6NativeClientSession refused;auto e=a.environment;auto facts=a.facts;NativeAdrenoRing ring;
   if(bad==0)facts.reserved=1;
   if(bad==1)facts.chip_id=0;
   if(bad==2)facts.flags=0;
   if(bad==3)e.window_lease.pool=nullptr;
   e.device_info=&facts;
   CHECK(refused.open(a.task(),e,wa.user_start,wa.bytes,bad==4?&ring:nullptr)==kIOReturnBadArgument);
   CHECK(refused.canReturn()&&!a.held&&a.executions==0);
  }
 }else{
  CHECK(!a.open(wa.user_start,wa.bytes)&&!b.open(wb.user_start,wb.bytes));
  NativeAdrenoAbiDeviceInfo ia{},ib{};CHECK(!a.info(ia)&&!b.info(ib));
  CHECK(ia.va_start==wa.user_start&&ia.va_size==wa.bytes&&ib.va_start==wb.user_start&&ib.va_size==wb.bytes);
  auto expected=a.facts;expected.va_start=ia.va_start;expected.va_size=ia.va_size;CHECK(!memcmp(&expected,&ia,sizeof(ia)));
  CHECK(ib.chip_id==ia.chip_id&&ib.gmem_bytes==ia.gmem_bytes&&ib.va_start>=uint64_t(wa.private_start)+wa.bytes);
  // The helper clears an old valid result when ownership/admission is invalid.
  NativeAdrenoAbiDeviceInfo cleared=ia;CHECK(!Ace6ClientDeviceInfo(a.facts,pool,leases[0],b.task(),&a.session,&cleared));
  NativeAdrenoAbiDeviceInfo zero{};CHECK(!memcmp(&cleared,&zero,sizeof(zero)));
  NativeAdrenoAbiDeviceInfo untouched=ia;
  CHECK(a.session.call(b.task(),NativeAdrenoMethodGetDeviceInfo,nullptr,0,&untouched,sizeof(untouched))==kIOReturnNotPermitted);
  CHECK(!memcmp(&untouched,&ia,sizeof(ia)));
  // A second session for the same retained task cannot alias A's window.
  Ace6NativeClientSession duplicate;
  CHECK(duplicate.open(a.task(),a.environment,wa.user_start,wa.bytes)!=0&&duplicate.canReturn());
  CHECK(pool.boundTo(leases[0],a.task(),&a.session));
  NativeAdrenoAbiSubmit raw{};NativeAdrenoAbiSubmitReply raw_reply{};
  CHECK(a.call(NativeAdrenoMethodSubmit,raw,raw_reply)==kIOReturnUnsupported);
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo[2]{};
  CHECK(!a.call(NativeAdrenoMethodBoAlloc,alloc,bo[0])&&!b.call(NativeAdrenoMethodBoAlloc,alloc,bo[1]));
  NativeAdrenoAbiBoMap map{bo[0].handle,wb.user_start,3,0,2,0};NativeAdrenoAbiBoMapReply reply{};
  CHECK(a.call(NativeAdrenoMethodBoMap,map,reply)==kIOReturnBadArgument);
  map.iova=wa.private_start;CHECK(a.call(NativeAdrenoMethodBoMap,map,reply)==kIOReturnBadArgument);
  map.iova=wa.user_start;CHECK(!a.call(NativeAdrenoMethodBoMap,map,reply));
  map.handle=bo[1].handle;map.iova=wb.user_start;CHECK(!b.call(NativeAdrenoMethodBoMap,map,reply));
  NativeAdrenoAbiBoCpuMap cm{bo[0].handle};NativeAdrenoAbiBoCpuMapReply view{};
  CHECK(!a.call(NativeAdrenoMethodBoCpuMap,cm,view)&&!a.session.view(a.task(),view.token)&&a.views[view.token-1]);
  if(kind==5){
   a.drop_fail=true;CHECK(a.session.close(a.task())!=0&&!a.session.canReturn()&&a.held==1);
   CHECK(!pool.releaseAfterUnmap(leases[0],a.task(),true,true)&&pool.boundTo(leases[0],a.task(),&a.session));
   CHECK(!pool.admitting(leases[0],a.task())&&!pool.usable(leases[0],a.task()));
   cleared=ia;CHECK(!Ace6ClientDeviceInfo(a.facts,pool,leases[0],a.task(),&a.session,&cleared)&&!memcmp(&cleared,&zero,sizeof(zero)));
   CHECK(a.info(untouched)!=0&&!memcmp(&untouched,&ia,sizeof(ia)));
   CHECK(!b.info(ib)&&!b.session.shutdown()&&pool.releaseAfterUnmap(leases[1],b.task(),true,true));
   std::exit(0); // Intentionally retain A's task, view and mapping.
  }
  if(kind==6){
   a.delivery=1;CHECK(a.info(untouched)!=0&&a.session.transportLost()&&!a.session.canReturn());
   CHECK(!memcmp(&untouched,&ia,sizeof(ia))&&pool.boundTo(leases[0],a.task(),&a.session));
   CHECK(pool.closeAdmission(leases[0],a.task())&&!pool.releaseAfterUnmap(leases[0],a.task(),true,true));
   CHECK(!b.info(ib)&&!b.session.shutdown()&&pool.releaseAfterUnmap(leases[1],b.task(),true,true));
   std::exit(0); // Uncertain delivery keeps the complete session alive.
  }
  if(kind==7){
   CHECK(pool.quarantine(leases[0],a.task()));
   CHECK(a.info(untouched)==kIOReturnNotReady&&!memcmp(&untouched,&ia,sizeof(ia)));
   CHECK(a.session.view(a.task(),view.token)==kIOReturnNotReady&&a.session.shutdown()!=0);
   CHECK(!pool.releaseAfterUnmap(leases[0],a.task(),true,true));
   CHECK(!b.info(ib)&&!b.session.shutdown()&&pool.releaseAfterUnmap(leases[1],b.task(),true,true));
   std::exit(0);
  }
  CHECK(pool.closeAdmission(leases[0],a.task()));
  CHECK(a.info(untouched)==kIOReturnNotReady&&!memcmp(&untouched,&ia,sizeof(ia)));
  CHECK(a.session.view(a.task(),view.token)==kIOReturnNotReady);
  CHECK(!pool.releaseAfterUnmap(leases[0],a.task(),true,true)); // Claim, not caller booleans, blocks reuse.
  CHECK(!a.session.shutdown()&&a.session.canReturn()&&!a.held&&a.dropped==2);
  CHECK(!pool.boundTo(leases[0],a.task(),&a.session)&&pool.releaseAfterUnmap(leases[0],a.task(),true,true));
  CHECK(!b.info(ib)&&ib.va_start==wb.user_start&&ib.va_size==wb.bytes);
  NativeAdrenoAbiParams params{};CHECK(!b.session.call(b.task(),NativeAdrenoMethodQuery,nullptr,0,&params,sizeof(params))&&params.max_bo_bytes==wb.bytes);
  CHECK(!b.session.shutdown()&&pool.releaseAfterUnmap(leases[1],b.task(),true,true)&&pool.canReturn());
  p.thread=true;CHECK(p.owner.vm()->objectCount()==6);p.thread=false; // Board objects only; query on VM owner.
 }
 if((kind>=1&&kind<=4)||kind==8){
  if(kind!=4)CHECK(pool.closeAdmission(leases[0],a.task())&&pool.releaseAfterUnmap(leases[0],a.task(),true,true));
  CHECK(pool.closeAdmission(leases[1],b.task())&&pool.releaseAfterUnmap(leases[1],b.task(),true,true)&&pool.canReturn());
 }
 p.thread=true;p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();
}
int main(int argc,char **argv){CHECK(argc==2);device_info_case(unsigned(std::strtoul(argv[1],nullptr,10)));return 0;}
