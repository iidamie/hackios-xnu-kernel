/* SPDX-License-Identifier: MIT */
/* Actual native16 memory/VM and Ace6 policy; MMIO/stop proofs are host peers. */
#include "XnuMemoryFixture.h"
#include "A830SmmuModel.h"
#include "NativeVmSmmuAdapter.h"
#include "NativeAdrenoUserClient.h"
#include "NativeAdrenoCpuView.h"
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static unsigned events,fail_at,after;
static bool event(){return ++events==fail_at;}
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *s){
 CHECK(s);*s={};s->kernel_page_bytes=s->kernel_map_page_bytes=16384;
 s->tcr=(UINT64_C(1)<<30)|(UINT64_C(2)<<14);s->sctlr=1;s->ttbr1=0x900000000;return 0;
}
IOReturn NativeAdrenoMaintainOwnedPages(void *p,size_t n,NativeAdrenoCacheOperation op){
 CHECK(p&&n&&!(((uintptr_t)p|n)&4095)&&op<=NativeAdrenoInvalidate);fixture.cache_calls++;return event()?kIOReturnIOError:0;
}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t p,size_t n,NativeAdrenoCacheOperation){CHECK(p&&n&&!((p|n)&4095));return 0;}
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *s,size_t n,bool){CHECK(s&&n);return 0;}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *s,size_t n,uint32_t *r){CHECK(s&&n&&r);return 0;}
extern "C" int proc_selfpid(void){return 100;}
struct Peer {
 A830SmmuModel model;ArmSmmu4KIo raw{};
 Ace6NativeVmBinding owner;Ace6NativeVmSmmuAdapter adapter;NativeAdrenoMemory tables,data;
 bool thread=true,owned=true,inactive=true,stopped=false,roots=false;uint64_t pa=0;size_t bytes=0;
 static int read(void *p,size_t off,uint32_t *v){auto &s=*static_cast<Peer *>(p);if(event())return -1;return s.model.io.read32(s.model.io.cookie,off,v);}
 static int write32(void *p,size_t off,uint32_t v){auto &s=*static_cast<Peer *>(p);bool f=event();if(f&&!after)return -1;
  if(off==0x207f0)CHECK(v==1); // Native kit's UINT32_MAX must be normalized.
  int r=s.model.io.write32(s.model.io.cookie,off,v);return f?-1:r;}
 static int write64(void *p,size_t off,uint64_t v){auto &s=*static_cast<Peer *>(p);bool f=event();if(f&&!after)return -1;
  int r=s.model.io.write64(s.model.io.cookie,off,v);return f?-1:r;}
 static int barrier(void *p){auto &s=*static_cast<Peer *>(p);if(event())return -1;return s.model.io.barrier(s.model.io.cookie);}
 static int onThread(void *p){return static_cast<Peer *>(p)->thread;}
 static int owns(void *p,uint64_t pa,size_t bytes){auto &s=*static_cast<Peer *>(p);return s.owned&&pa==s.pa&&bytes==s.bytes;}
 static int stop(void *p){return static_cast<Peer *>(p)->stopped;}
 static int cold(void *p,uint64_t pa,size_t bytes){auto &s=*static_cast<Peer *>(p);return s.inactive&&pa==s.pa&&bytes==s.bytes;}
 static int retired(void *p,uint64_t pa){auto &s=*static_cast<Peer *>(p);return s.roots&&pa==s.pa;}
 void allocate(){
  fixture={};events=fail_at=after=0;model.boot(19);
  CHECK(!tables.allocate(49152,36,true,49152));CHECK(!data.allocate(Ace6CpBackingBytes,36,true,Ace6CpBackingBytes));
  CHECK(!data.makeWriteCombined());pa=tables.spans()[0].physical;bytes=tables.bytes();
  CHECK(!tables.holdForDevice()&&!data.holdForDevice()); // Independent outer leases.
  raw={this,0x40000,read,nullptr,write32,write64,barrier};
 }
 int prepare(){
  const Ace6NativeVmLayout layout={0x1000000,0x800000,0x800000,128};
  Ace6NativeVmAccess access={this,&raw,onThread,owns,cold,stop,retired};
  if(adapter.prepareAccess(access,pa,bytes,layout.aperture))return -1;
  if(owner.prepare(&tables,&data,layout,0x4c017e18,0x5511,adapter.proofs()))return -1;
  CHECK(owner.report().table_pages==10&&owner.state().tables.leaf_pages==0);
  return adapter.bind(access,owner.context(),pa,bytes,layout.aperture,0x40000015);
 }
 void expose(){
  /* Separate platform programming is modelled, never performed by the owner. */
  const auto &w=adapter.expected();
  model.at(0x1000)=w.cbar;model.at(0x1800)=w.cba2r;model.at(0x20000)=w.sctlr;
  model.at(0x20010)=w.tcr2|0x60;model.at(0x20030)=w.tcr;model.at(0x20038)=w.mair0;model.at(0x2003c)=w.mair1;
  model.set64(0x20020,w.ttbr0);model.set64(0x20028,0);
  model.at(0x800)=0x80000000;model.at(0x80c)=0x80000001;model.at(0xc00)=model.at(0xc0c)=0x300;
 }
 void clearRoots(){
  model.at(0xc00)=model.at(0xc0c)=0x20300;model.at(0x800)=model.at(0x80c)=0;
  model.at(0x20000)=0;model.set64(0x20020,0);model.set64(0x20028,0);roots=true;
 }
 void release(){
  CHECK(owner.canReturn()&&tables.deviceReferences()==1&&data.deviceReferences()==1);
  CHECK(!data.retireAfterQuiescence()&&!tables.retireAfterQuiescence());
  CHECK(!data.release()&&!tables.release());CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live);
 }
};
static void positive(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
 CHECK(!p.owner.canReturn()&&p.tables.deviceReferences()==2&&p.data.deviceReferences()==2);
 CHECK(p.owner.report().kernel_objects==6&&p.owner.report().kernel_leaves==46);
 CHECK(p.model.tlbiasid==6&&p.model.tlbsync==6&&p.model.tlbival.empty());
 CHECK(p.owner.detachAfterStop()!=0); // Not stopped: pure refusal, not poison.
 CHECK(p.owner.report().phase==2&&!p.owner.report().code);
 NativeAdrenoVm *vm=p.owner.vm();CHECK(vm&&vm->objectCount()==6);
 NativeAdrenoMemory bo;CHECK(!bo.allocate(4096,36,true,4096)&&!bo.makeWriteCombined());
 uint64_t handle=0;CHECK(!vm->mapClient(&bo,0x800000,3,0,2,&handle)&&handle);
 p.stopped=true;CHECK(p.owner.detachAfterStop()!=0&&p.owner.report().phase==2&&!bo.quarantined());
 CHECK(!vm->holdJob(handle)&&vm->unmap(handle)==kIOReturnBusy);CHECK(!vm->retireJobAfterCompletion(handle));
 volatile uint32_t fence=1;vm->setFenceSource(&fence);CHECK(!vm->noteUse(handle,2));
 CHECK(vm->unmap(handle)==kIOReturnBusy);fence=2;CHECK(!vm->unmap(handle)&&!bo.release());
 CHECK(!p.owner.detachAfterStop()&&p.owner.report().unmapped==6);
 CHECK(p.model.tlbival.size()==47&&p.model.tlbsync==14);
 CHECK(p.owner.retireAfterRootsCleared()!=0&&p.owner.report().holds==3);
 CHECK(p.tables.release()==kIOReturnBusy&&p.data.release()==kIOReturnBusy);
 p.clearRoots();p.model.at(0x20028)=4096;CHECK(p.owner.retireAfterRootsCleared()!=0);p.model.at(0x20028)=0;
 CHECK(!p.owner.retireAfterRootsCleared()&&p.owner.report().retired);p.release();
}
static void clients(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
 NativeAdrenoVm *vm=p.owner.vm();NativeAdrenoRing ring;NativeAdrenoSubmit submit;NativeAdrenoUserClient client;
 struct Cp {uint32_t regs[65536]{};} cp;
 NativeAdrenoRingIo io={&cp,[](void *p,uint32_t r,uint32_t v){static_cast<Cp *>(p)->regs[r]=v;return 0;},
  [](void *p,uint32_t r,uint32_t *v){*v=static_cast<Cp *>(p)->regs[r];return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};
 NativeAdrenoRingCache cache={nullptr,[](void *,const volatile uint32_t *,size_t){return 0;},[](void *,volatile uint32_t *,size_t){return 0;}};
 auto *data=static_cast<uint32_t *>(p.data.mapping());
 CHECK(!ring.attach(&io,&cache,data+0x24000/4,32768,0x200000,data+0x2c000/4,4096,0x300000));
 CHECK(!submit.attach(vm,&ring));CHECK(!client.open(NativeAdrenoAbiVersion,vm,&submit,&ring,39,36,NativeAdrenoClientMinObjects));
 CHECK(!client.setScope(0,p.owner.layout().client_start,p.owner.layout().client_bytes));
 for(size_t bytes:{4096u,8192u,12288u,16384u,20480u,65536u}){
  NativeAdrenoAbiBoAlloc q{bytes,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!client.allocBo(&q,&a));
  auto *m=client.memoryOf(a.handle);CHECK(m&&m->backingBytes()==((bytes+16383)&~size_t(16383)));
  const NativeAdrenoPhysicalSpan *spans=nullptr;size_t n=0,total=0;
  CHECK(!Ace6NativeAdrenoCpuView(m,&spans,&n,&total)&&total==m->backingBytes());
  NativeAdrenoAbiBoCpuMap cm{a.handle};NativeAdrenoAbiBoCpuMapReply cr{};
  CHECK(!client.cpuMap(&cm,&cr)&&cr.token&&client.memoryForToken(cr.token)==m);
  CHECK(client.mappingLeases(cr.token)==1&&client.close()==kIOReturnBusy);
  const auto *padding=static_cast<const unsigned char *>(m->mapping());
  for(size_t at=0;at<m->backingBytes();++at)CHECK(padding[at]==0);
  NativeAdrenoAbiBoMap map{a.handle,0x7ff000,3,0,2,0};NativeAdrenoAbiBoMapReply reply{};CHECK(client.mapBo(&map,&reply)!=0);
  map.iova=0x800000;CHECK(!client.mapBo(&map,&reply)&&reply.iova==map.iova);
  p.stopped=true;CHECK(p.owner.detachAfterStop()!=0&&p.owner.report().phase==2);
  NativeAdrenoAbiBoFree f{a.handle};CHECK(client.freeBo(&f)==kIOReturnBusy);
  NativeAdrenoAbiBoCpuUnmap cu{a.handle,cr.token,0};CHECK(!client.cpuUnmap(&cu));
  CHECK(!client.freeBo(&f)&&vm->objectCount()==6&&!client.memoryForToken(cr.token));
 }
 NativeAdrenoAbiBoImport imported{0x50000000,8192};NativeAdrenoAbiBoAllocReply imported_reply{};
 CHECK(!client.importBo(&imported,reinterpret_cast<void *>(2),&imported_reply));
 CHECK(client.memoryOf(imported_reply.handle)->imported()&&fixture.imports_live==1);
 NativeAdrenoAbiBoCpuMap no_cpu{imported_reply.handle};NativeAdrenoAbiBoCpuMapReply no_token{};
 CHECK(client.cpuMap(&no_cpu,&no_token)==kIOReturnUnsupported);
 NativeAdrenoAbiBoMap imap{imported_reply.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply imapped{};
 CHECK(!client.mapBo(&imap,&imapped));NativeAdrenoAbiBoFree ifree{imported_reply.handle};
 CHECK(!client.freeBo(&ifree)&&!fixture.imports_live&&vm->objectCount()==6);
 CHECK(!client.close()&&!submit.detach()&&!ring.detach());CHECK(!p.owner.detachAfterStop());p.clearRoots();
 CHECK(!p.owner.retireAfterRootsCleared());p.release();
}
static unsigned preflight(){
 Peer p;p.allocate();Ace6NativeVmAccess access={&p,&p.raw,Peer::onThread,Peer::owns,Peer::cold,Peer::stop,Peer::retired};
 CHECK(!p.adapter.prepareAccess(access,p.pa,p.bytes,0x1000000));
 auto *page=static_cast<uint64_t *>(p.tables.mapping());page[0]=0xfeedface;
 const Ace6NativeVmLayout good={0x1000000,0x800000,0x800000,128};unsigned n=0;
 for(unsigned kind=0;kind<10;++kind){Ace6NativeVmLayout bad=good;
  if(kind==0)bad.aperture=0;if(kind==1)bad.aperture++;if(kind==2)bad.aperture=UINT64_C(1)<<33;
  if(kind==3)bad.client_start=0x7ff000;if(kind==4)bad.client_bytes=0;if(kind==5)bad.client_bytes++;
  if(kind==6)bad.span_capacity=6;if(kind==7)bad.span_capacity=262145;
  if(kind==8)bad.client_bytes=0x801000;if(kind==9){bad.aperture=0x5000000;bad.client_bytes=0x4800000;}
  CHECK(p.owner.prepare(&p.tables,&p.data,bad,0x4c017e18,0x5511,p.adapter.proofs())!=0);n++;
  CHECK(p.owner.canReturn()&&p.tables.deviceReferences()==1&&p.data.deviceReferences()==1&&page[0]==0xfeedface);
 }
 p.inactive=false;CHECK(p.owner.prepare(&p.tables,&p.data,good,0x4c017e18,0x5511,p.adapter.proofs())!=0);n++;
 CHECK(p.owner.canReturn()&&page[0]==0xfeedface);p.inactive=true;
 CHECK(!p.owner.prepare(&p.tables,&p.data,good,0x4c017e18,0x5511,p.adapter.proofs()));
 CHECK(!p.adapter.bind(access,p.owner.context(),p.pa,p.bytes,good.aperture,0x40000015));
 p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();
 CHECK(!p.owner.retireAfterRootsCleared());p.release();return n;
}
static unsigned refusals(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();const auto *prog=p.adapter.programmer();const auto *io=prog->io;unsigned n=0;
 uint32_t value=0;const unsigned before=p.model.writes;
 for(size_t off:{size_t(0),size_t(0x48),size_t(0x20000),size_t(0x22000),size_t(0x207f5)}){CHECK(io->read32(io->cookie,off,&value)!=0);n++;}
 for(size_t off:{size_t(0),size_t(0x20058),size_t(0x20618),size_t(0x207f4),size_t(0x227f0),size_t(0xc00)}){CHECK(io->write32(io->cookie,off,1)!=0);n++;}
 CHECK(io->write32(io->cookie,0x207f0,1)!=0);n++;
 for(uint64_t v:{UINT64_C(0),UINT64_C(2)<<48,(UINT64_C(1)<<48)|4096,(UINT64_C(1)<<48)|(UINT64_C(1)<<32)}){CHECK(io->write64(io->cookie,0x20620,v)!=0);n++;}
 CHECK(io->write64(io->cookie,0x20020,p.pa)!=0);n++;CHECK(p.model.writes==before);
 const unsigned offsets[]={0x1000,0x1800,0x20000,0x20010,0x20030,0x20038,0x2003c,0x20020,0x20024,0x20028,0x2002c,0x800,0x80c,0xc00,0xc0c};
 for(unsigned off:offsets){uint32_t old=p.model.at(off);p.model.at(off)^=1;CHECK(!p.adapter.live(p.pa,p.bytes));p.model.at(off)=old;n++;}
 p.thread=false;CHECK(!p.adapter.live(p.pa,p.bytes));p.thread=true;p.owned=false;CHECK(!p.adapter.live(p.pa,p.bytes));p.owned=true;n+=2;
 p.model.at(0x20058)=UINT32_MAX;p.model.at(0x20004)=UINT32_MAX;CHECK(p.adapter.live(p.pa,p.bytes));
 CHECK(!p.owner.attach(prog));p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();return n;
}
static unsigned faultCase(unsigned at,unsigned accepted){
 Peer p;p.allocate();events=0;fail_at=at;after=accepted;
 int rc=p.prepare();if(!rc){p.expose();rc=p.owner.attach(p.adapter.programmer());}
 if(!rc){p.stopped=true;rc=p.owner.detachAfterStop();}if(!rc){p.clearRoots();rc=p.owner.retireAfterRootsCleared();}
 const unsigned count=events;
 if(at){CHECK(rc!=0&&!p.owner.canReturn());CHECK(p.tables.backed()&&p.data.backed());
  CHECK(p.tables.deviceReferences()>=1&&p.data.deviceReferences()>=1);
  CHECK(p.tables.release()==kIOReturnBusy&&p.data.release()==kIOReturnBusy);
 }else{CHECK(!rc);p.release();}return count;
}
static void retained(unsigned kind){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();
 if(kind==0)fixture.metadata_fail=true;
 if(kind==1)p.model.tlb_stuck=true;
 if(kind<2)CHECK(p.owner.attach(p.adapter.programmer())!=0);
 else{CHECK(!p.owner.attach(p.adapter.programmer()));
  if(kind==2)p.thread=false;else p.model.at(0x80c)=0x80000002;
  CHECK(!p.owner.vm());
 }
 CHECK(!p.owner.canReturn()&&p.tables.quarantined()&&p.data.quarantined());
 CHECK(p.tables.deviceReferences()==2&&p.data.deviceReferences()==2);
 if(kind<2)CHECK(p.adapter.report().faulted==3);
 if(kind==2)CHECK(!p.adapter.report().faulted);
 if(kind==3)CHECK(p.adapter.report().faulted==1&&p.model.at(0xc0c)==0x300);
}
int main(){
 positive();clients();const unsigned rejected=refusals()+preflight();const unsigned count=faultCase(0,0);
 for(unsigned at=1;at<=count;++at)for(unsigned mode=0;mode<2;++mode){pid_t child=fork();CHECK(child>=0);
  /* Retained faults exit after assertions, without adding a force-free path. */
  if(!child){faultCase(at,mode);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
 }
 for(unsigned kind=0;kind<4;++kind){pid_t child=fork();CHECK(child>=0);if(!child){retained(kind);_exit(0);}
  int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 std::printf("PASS: native VM: 10 topology pages, 46 kernel leaves; six actual user-client/CPU-lease sizes and task import, %u policy refusals; %u retained operation faults, four retention controls; no hardware or submissions\n",rejected,2*count);
}
