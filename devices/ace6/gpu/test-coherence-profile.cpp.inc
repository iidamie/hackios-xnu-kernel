static unsigned audit_bad,platform_bad,platform_stopped,audit_share=3;
static int ace6_test_coherence_at(uintptr_t va,uint64_t *par){
 for(auto *d:fixture.live){const uintptr_t base=reinterpret_cast<uintptr_t>(d->getBytesNoCopy());
  if(va>=base&&va-base<d->bytes){
   *par=(UINT64_C(0xff)<<56)|((uint64_t)audit_share<<7)|(d->physical_base+va-base);
   if(audit_bad==1)*par^=UINT64_C(1)<<56;
   if(audit_bad==2)*par|=1;
   if(audit_bad==3)*par&=~(UINT64_C(3)<<7);
   if(audit_bad==6)*par=(*par&~(UINT64_C(3)<<7))|(UINT64_C(1)<<7);
   if(audit_bad==4)*par^=UINT64_C(1)<<12;
   return audit_bad==5?-1:0;
  }
 }return -1;
}
static int coh_ready(void *){return !platform_bad;}
static int coh_read(void *,uint32_t off,uint32_t *value){assert(off==0x207f4);*value=0;return platform_bad?-1:0;}
static int coh_write(void *,uint32_t off,uint32_t value){assert((off==0x20610||off==0x207f0)&&value==1);return platform_bad?-1:0;}
static uint64_t coh_now(void *){return 0;}
static int coh_delay(void *,unsigned){return 0;}
extern "C" const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void){static const Ace6CoherencePlatform p={nullptr,coh_ready,coh_read,coh_write,coh_now,coh_delay};return &p;}
static void resetCoherence(){
 resetService();a6coh_sources.~Ace6CoherenceSourcePages();new(&a6coh_sources)Ace6CoherenceSourcePages;
 a6coh_leaf={};a6coh_report={};a6coh_binding={};a6coh_read={};a6coh_platform=nullptr;a6coh_closing=0;
 audit_bad=platform_bad=platform_stopped=0;audit_share=3;
}
static Ace6SmmuBacking startCoherence(unsigned share=3){
 resetCoherence();audit_share=share;assert(!hakios_ace6_gpu_coherence_enable()&&!hakios_ace6_gpu_cp_memory_enable());Ace6SmmuBacking b={};
 assert(!hakios_ace6_gpu_cp_memory_prepare(&b,36)&&b.table_bytes==32768&&a6coh_report.cpu_checked==16&&hakios_ace6_gpu_cp_memory_active()==4);
 ArmSmmu4KRange ranges[7]={};for(unsigned n=0;n<6;++n){const auto &r=Ace6CpRanges[n];ranges[n]={r.iova,b.data_physical+r.offset,r.bytes,r.permissions,0,2};}
 uint64_t pa=0;assert(!hakios_ace6_gpu_coherence_v9_range(&pa));ranges[6]=Ace6CoherenceRange(1,pa);
 const ArmSmmu4KConfig cfg={39,36,b.table_physical,64};ArmSmmu4KResult result={};
 assert(!ArmSmmu4KBuild(&cfg,ranges,7,reinterpret_cast<uint64_t *>(b.tables),8,&result)&&result.table_pages==5&&result.leaf_pages==47);
 assert(!hakios_ace6_gpu_cp_memory_publish()&&!hakios_ace6_gpu_cp_memory_execution_begin());
 auto *data=reinterpret_cast<uint8_t *>(b.data);uint32_t packet[23]={};assert(!Ace6CpSecurePacket(packet));memcpy(data+0x24000,packet,48);
 reinterpret_cast<uint32_t *>(data+0x2c000)[0]=12;
 assert(!hakios_ace6_gpu_cp_memory_secure_begin());
 memset(post_image,0x4a,4096);memcpy(data+0x30000,post_image,4096);
 assert(!hakios_ace6_gpu_cp_memory_post_begin(1)&&!hakios_ace6_gpu_cp_memory_post_commit(post_image,4096)&&!hakios_ace6_gpu_cp_memory_memwrite_begin(1,1));
 assert(!Ace6MemWriteExpected(packet));memcpy(data+0x24000,packet,sizeof packet);
 reinterpret_cast<uint32_t *>(data+0x2c000)[0]=23;reinterpret_cast<uint32_t *>(data+0x2c000)[1]=1;
 reinterpret_cast<uint32_t *>(data+0x34000)[0]=Ace6MemWriteValue;return b;
}
static void completeCoherence(unsigned corruption,unsigned share=3){
 auto b=startCoherence(share);
 const unsigned cache_before=fixture.cache_calls;assert(!hakios_ace6_gpu_coherence_leaf_insert()&&a6coh_leaf.phase==2&&fixture.cache_calls==cache_before);
 auto *data=reinterpret_cast<uint8_t *>(b.data);auto *v4=reinterpret_cast<uint32_t *>(data+0x34100);
 for(unsigned n=0;n<16;++n)v4[n]=Ace6CoherenceV4Pattern(n);
 assert(!hakios_ace6_gpu_coherence_observe_v4(2,127,1));
 const unsigned dirty_before=fixture.cache_calls;
 for(unsigned r=0;r<8;++r){assert(!hakios_ace6_gpu_coherence_dirty_v9(r));auto *out=reinterpret_cast<uint32_t *>(data+0x34200);
  for(unsigned n=0;n<64;++n)out[n]=Ace6CoherenceV9Pattern(r,n,0);
  assert(!hakios_ace6_gpu_coherence_observe_v9(r,3+r,127+394*(r+1),1)&&fixture.cache_calls==dirty_before);}
 assert(!hakios_ace6_gpu_coherence_leaf_remove(1)&&a6coh_leaf.phase==4&&!hakios_ace6_gpu_coherence_can_return()&&hakios_ace6_gpu_cp_memory_active()==4);
 // Mock GPU results exercise native retirement. No GPU command was executed.
 uint32_t ring[8192]={},scratch[1024]={};unsigned end=0;assert(!Ace6CoherenceExpectedRing(ring,8192,&end));memcpy(data+0x24000,ring,sizeof ring);
 assert(!Ace6CoherenceExpectedScratch(scratch,1024,1));memcpy(data+0x34000,scratch,sizeof scratch);
 reinterpret_cast<uint32_t *>(data+0x2c000)[0]=3279;reinterpret_cast<uint32_t *>(data+0x2c000)[1]=10;
 if(corruption>=26){
  unsigned fence=10,rptr=3279,idle=1,gx=1,client=1,arb=2,mask=1;
  switch(corruption){
   case 26:fence=1;break;case 27:rptr=23;break;case 28:idle=0;break;
   case 29:gx=UINT32_MAX;break;case 30:client=0;break;case 31:arb=0;break;
   case 32:mask=0;break;case 33:reinterpret_cast<uint32_t *>(data+0x2c000)[0]=23;break;
   case 34:reinterpret_cast<uint32_t *>(data+0x2c000)[1]=1;break;
   case 35:reinterpret_cast<uint32_t *>(data+0x2c000)[2]=8192;break;
   default:assert(false);
  }
  assert(hakios_ace6_gpu_cp_memory_coherence_stopped(fence,rptr,idle,gx,client,arb,mask)&&
   !a6cp_report.memwrite_stopped&&!hakios_ace6_gpu_cp_memory_can_return()&&hakios_ace6_gpu_cp_memory_active()==4);
  return;
 }
 assert(!hakios_ace6_gpu_cp_memory_coherence_stopped(10,3279,1,1,1,2,1));
 assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 memset(reinterpret_cast<void *>(b.tables),0,b.table_bytes); // Simulated full root detach/TLBI, including V9a.
 const unsigned offsets[]={0,0x1bfff,0x24000,0x24000+23*4,0x24000+126*4,
  0x24000+127*4,0x24000+3278*4,0x24000+3279*4,0x24000+8191*4,
  0x2c000,0x2c004,0x2c008,0x2c00c,0x30000,0x30fff,0x34000,
  0x34100,0x34140,0x34200,0x34300,0x37fff};
 if(corruption){
  if(corruption<=sizeof(offsets)/sizeof(offsets[0])){
   const unsigned off=offsets[corruption-1];
   if(off==0x2c008)*reinterpret_cast<uint32_t *>(data+off)=8192;
   else data[off]^=1;
  }
  else{
   const unsigned i=corruption-22;
   assert(i<4);auto *source=(uint8_t *)a6coh_sources.memory(i/2).mapping();
   source[(i&1)?4096:0]^=1;
  }
  assert(hakios_ace6_gpu_cp_memory_release(1)&&!hakios_ace6_gpu_cp_memory_can_return());
  assert(hakios_ace6_gpu_cp_memory_active()>0);
  return;
 }
 assert(!hakios_ace6_gpu_cp_memory_release(1)&&hakios_ace6_gpu_coherence_can_return()&&hakios_ace6_gpu_cp_memory_can_return()&&a6coh_report.padding_checked==24576);no_live();
}
int main(int argc,char **argv){
 assert(!legacyMemWriteMemoryMain(argc,argv));completeCoherence(0);completeCoherence(0,2);
 for(unsigned corruption=1;corruption<=35;++corruption)completeCoherence(corruption);
 Ace6SmmuBacking b={};
 for(unsigned bad=1;bad<=6;++bad){
  resetCoherence();audit_bad=bad;assert(!hakios_ace6_gpu_coherence_enable()&&!hakios_ace6_gpu_cp_memory_enable());
  assert(hakios_ace6_gpu_cp_memory_prepare(&b,36)&&a6coh_report.phase==5&&!hakios_ace6_gpu_cp_memory_can_return());
 }
 b=startCoherence();platform_bad=1;assert(hakios_ace6_gpu_coherence_leaf_insert()&&a6coh_report.phase==5&&!hakios_ace6_gpu_coherence_can_return());resetCoherence();
 puts("PASS: actual combined native16 CP/coherence memory service; 32KiB/47-leaf root, 16 CPU WB audits with SH=2 and SH=3, native one-leaf CAS/TLBI, zero cleans in dirty rounds; V9a pins survive leaf removal until full root detach; 25 retirement corruptions, 10 native stop failures and six CPU PAR faults retain; mock GPU results, legacy profiles pass; no hardware");return 0;
}
