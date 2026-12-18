struct WritePublication {
 PublishedPeer p;NativeAdrenoRing ring;Ace6FrozenNopIb fixed;
 uint32_t words[8192]{},fences[16]{},*source=nullptr;bool seed=true;unsigned writes=0;
 static int write(void *raw,uint32_t,uint32_t target){auto &w=*static_cast<WritePublication *>(raw);if(w.seed)return 0;
  CHECK(target==97&&host_maps.load()==0);auto *vm=w.p.p.owner.vm();CHECK(w.fixed.matches(vm,Ace6FrozenNopIb::Iova,76));
  uint32_t packet[19]{};CHECK(!vm->peekWords(Ace6FrozenNopIb::Iova,packet,19)&&packet[0]==Ace6FrozenNopIb::writeHeader()&&packet[1]==0x800100&&!packet[2]);
  for(unsigned n=0;n<16;++n)w.source[0x100/4+n]=packet[n+3];w.fences[0]=97;w.fences[1]=2;w.fences[2]=97;w.fences[3]=2;w.writes++;return 0;
 }
 static int read(void *,uint32_t,uint32_t *v){*v=0;return 0;}static int barrier(void *){return 0;}
 void start(){
  NativeAdrenoRingIo io{this,write,read,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
  uint32_t prefix[23]{},at=0;CHECK(!Ace6MemWriteExpected(prefix));CHECK(!ring.submitRaw(prefix,10,&at)&&!ring.submitRaw(prefix+10,2,&at)&&!ring.submit(prefix+12,4,&at));
  fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);seed=false;
  p.command=&ring;p.fixed=&fixed;p.write_profile=true;p.start();
 }
};
static void unmap_write_view(IOUserClient *c,uint64_t handle,uint32_t token,IOMemoryMap *mapping){
 IOMemoryDescriptor *d=nullptr;IOOptionBits options=0;CHECK(!c->clientMemoryForType(token,&options,&d));auto *reference=d->createMappingInTask(current_task(),mapping->getAddress(),kIOMapAnywhere|kIOMapReference);CHECK(reference==mapping);reference->release();d->release();
 NativeAdrenoAbiBoCpuUnmap drop{handle,token,0};CHECK(!invoke(c,14,drop));mapping->release();
}
int main(){
 WritePublication w;w.start();CHECK(g.service->fixed_write_property&&g.service->fixed_nop_property);
 IOUserClient *c=openClient();uint64_t handle=0;auto cpu=ownBo(c,&handle);
 w.source=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());w.source[0]=Ace6FrozenNopIb::header();w.source[1]=0;
 auto *mapping=c->mapClientMemory64(cpu.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mapping);
 NativeAdrenoAbiBoMap m{handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!invoke(c,3,m,mr));
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={handle,0x800000,8};NativeAdrenoAbiSubmitReply r{};
 CHECK(invoke(c,5,q,r)==kIOReturnBadArgument&&!w.writes);
 unmap_write_view(c,handle,cpu.token,mapping);CHECK(!host_maps.load());
 CHECK(!invoke(c,5,q,r)&&r.fence==2&&w.writes==1);
 NativeAdrenoAbiBoCpuMap remap{handle};NativeAdrenoAbiBoCpuMapReply cr{};CHECK(invoke(c,13,remap,cr)==kIOReturnBusy);
 NativeAdrenoAbiWaitFence wait{2,0};CHECK(!invoke(c,6,wait));CHECK(!invoke(c,13,remap,cr));
 mapping=c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mapping);
 for(unsigned n=0;n<4096;++n){uint32_t want=n==0?Ace6FrozenNopIb::header():0;if(n>=64&&n<80)want=Ace6FixedWritePattern(n-64);CHECK(w.source[n]==want);}
 unmap_write_view(c,handle,cr.token,mapping);NativeAdrenoAbiBoFree free{handle};CHECK(!invoke(c,4,free)&&!c->clientClose());c->release();w.p.stop();
 uint32_t seen=0;CHECK(w.ring.wait(2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!w.ring.detach());
 Ace6NativeClientIokitReport report{};CHECK(ace6_native_client_iokit_report(&report)&&report.write_verified==1&&report.map_calls==4&&report.maps_revoked==2&&report.task_holds==3&&report.task_drops==3&&report.views_created==2&&report.views_closed==2&&!report.lost);
 CHECK(host_maps.load()==0&&host_task_refs.load()==0&&host_objects.load()==1);
 puts("PASS: actual IOService write profile, private MEM_WRITE to native16 task BO, revoked user aliases during DMA, kernel full guard verification before remap, user readback, 4 map calls/2 views/3 balanced task references, write proof counted once and stop-gated cleanup; software CP only");
}
