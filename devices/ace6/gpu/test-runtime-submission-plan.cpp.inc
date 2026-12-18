static std::vector<unsigned char> file(const char *p){std::ifstream f(p,std::ios::binary);CHECK(f.good());return{std::istreambuf_iterator<char>(f),{}};}
static void texture_tests();
static void indirect_tests();
static void gmem_tests();
static void tiled_tests();
static void stream_extent_tests();
static void memory_write_tests();
static void query_packet_tests();
static void indexed_draw_tests();
static void readonly_pipeline_tests();
static void blit_descriptor_tests();
static void large_graph_tests();
static void large_descriptor_table_tests();
static void owner_miss_tests();
int main(int argc,char **argv){
 CHECK(argc==3);auto raw=file(argv[1]),expected=file(argv[2]);CHECK(raw.size()==327680);std::vector<unsigned char> input(0x400000);memcpy(input.data(),raw.data(),raw.size());
 Ace6RuntimeBo bos[8];memcpy(bos,original,sizeof(bos));NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={6,0x844000,1348};
 Ace6RuntimeSubmissionPlan plan;bool ok=plan.build(bos,8,input.data(),request);if(!ok)fprintf(stderr,"initial code=%u where=%x detail=%x\n",plan.code(),plan.where(),plan.detail());CHECK(ok);CHECK(plan.nodes()==26&&plan.root_count==1&&plan.roots[0]==0xc44000);auto relocated=input;plan.apply(relocated.data());
 // The v128 reference froze both TPL1 border-color bases. Turnip uses
 // the live global BO for these data reads. Check the original relocation
 // before updating only those addresses in the in-memory expectation.
 CHECK(expected.size()==raw.size());
 unsigned borderBases=0;
 for(const auto word:address_words){
  CHECK(word>0 && word<raw.size()/4);
  uint32_t header, address, frozen;
  memcpy(&header,raw.data()+(word-1)*4,4);
  if(header!=0x48b30202 && header!=0x40b18002)continue;
  memcpy(&address,raw.data()+word*4,4);
  memcpy(&frozen,expected.data()+word*4,4);
  CHECK(address==0x804200 && frozen==0xc04200);
  memcpy(expected.data()+word*4,&address,4);
  ++borderBases;
 }
 CHECK(borderBases==6);
 for(const auto &s:stream_ranges){
  CHECK(s[0]<=expected.size() && s[1]<=expected.size()-s[0]);
  CHECK(!memcmp(relocated.data()+s[0],expected.data()+s[0],s[1]));
 }
 /* No exact-frame oracle: changed scalar state and shader bytes are planned. */
 auto changed=input;uint32_t value=7;memcpy(changed.data()+0x44000+12*4,&value,4);changed[0x9000]^=1;memcpy(bos,original,sizeof(bos));CHECK(plan.build(bos,8,changed.data(),request));
 auto shifted=input;const unsigned shift=0x80000;memmove(shifted.data()+shift,shifted.data(),raw.size());memset(shifted.data(),0,shift);
 for(const auto word:address_words){uint32_t v=0;memcpy(&v,shifted.data()+shift+word*4,4);v+=shift;memcpy(shifted.data()+shift+word*4,&v,4);}
 memcpy(bos,original,sizeof(bos));for(auto &b:bos)b.iova+=shift;auto moved=request;moved.buffers[0].iova+=shift;CHECK(plan.build(bos,8,shifted.data(),moved)&&plan.roots[0]==0xcc4000u); /* 0xcc4000 */
 unsigned refusals=0;for(unsigned kind=0;kind<7;++kind){auto data=input;memcpy(bos,original,sizeof(bos));auto q=request;
  if(kind==0)data[0x44000]^=1;
  if(kind==1)q.buffers[0].bytes=0x100000;
  if(kind==2)bos[3].permissions=1;
  if(kind==3){uint32_t h=0;CHECK(AdrenoPM4Type7(0x7e,1,&h)==AdrenoPM4Success);memcpy(data.data()+0x44000,&h,4);}
  if(kind==4){uint32_t h=0;CHECK(AdrenoPM4Type4(0x1000,1,&h)==AdrenoPM4Success);memcpy(data.data()+0x44000,&h,4);}
  if(kind==5){uint32_t v=1;memcpy(data.data()+0x48000+8,&v,4);}
  if(kind==6){uint32_t h=0;CHECK(AdrenoPM4Type7(0x3f,3,&h)==AdrenoPM4Success);uint32_t loop[]={h,0x844000,0,4};memcpy(data.data()+0x44000,loop,sizeof(loop));q.buffers[0].bytes=16;}
  CHECK(!plan.build(bos,8,data.data(),q));++refusals;
 }
 puts("PASS: runtime A8xx graph planner, 26 reachable streams and independently matched relocations; changed shader/scalars and moved BO addresses accepted without a captured-frame oracle; 7 malformed/extent/permission/opcode/register/branch/cycle refusals; no GPU execution");
 texture_tests();indirect_tests();gmem_tests();tiled_tests();stream_extent_tests();memory_write_tests();query_packet_tests();indexed_draw_tests();readonly_pipeline_tests();blit_descriptor_tests();large_graph_tests();large_descriptor_table_tests();owner_miss_tests();return refusals==7?0:1;
}

static void large_graph_tests(){
 constexpr uint32_t base=Ace6RuntimeSubmissionPlan::UserStart;
 constexpr unsigned nodes=Ace6RuntimeSubmissionPlan::MaxNodes,edges=Ace6RuntimeSubmissionPlan::MaxEdges,patches=Ace6RuntimeSubmissionPlan::MaxPatches;
 std::vector<unsigned char> snapshot(0x100000);
 auto put=[&](unsigned at,uint32_t value){memcpy(snapshot.data()+at,&value,4);};
 uint32_t ib=0,nop=0,shader=0;
 CHECK(AdrenoPM4Type7(0x3f,3,&ib)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type7(0x10,3,&nop)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type4(0xa81c,2,&shader)==AdrenoPM4Success);
 auto link=[&](unsigned at,unsigned child){put(at,ib);put(at+4,base+child);put(at+8,0);put(at+12,4);};
 Ace6RuntimeBo bo{1,base,snapshot.size(),1,0};
 NativeAdrenoAbiSubmit request{};
 request.buffer_count=1;
 request.buffers[0]={1,base,16};
 Ace6RuntimeSubmissionPlan plan;
 static_assert(sizeof(plan)<1024*1024,"bounded heap storage per queue");

 for(unsigned n=0;n<nodes-1;++n)link(n*16,(n+1)*16);
 put((nodes-1)*16,nop);
 CHECK(plan.build(&bo,1,snapshot.data(),request)&&plan.nodes()==nodes&&plan.relocations()==nodes-1);
 auto copy=snapshot;
 plan.apply(copy.data());
 uint32_t last=0;memcpy(&last,copy.data()+(nodes-2)*16+4,4);
 CHECK(last==Ace6RuntimeSubmissionPlan::PrivateStart+(nodes-1)*16);
 link((nodes-1)*16,0);
 CHECK(!plan.build(&bo,1,snapshot.data(),request)&&plan.code()==42);
 link((nodes-1)*16,nodes*16);put(nodes*16,nop);
 CHECK(!plan.build(&bo,1,snapshot.data(),request)&&plan.code()==9&&plan.detail()==nodes);

 // Repeated incoming edges must count independently; overlapping roots
 // visit common patch positions without inserting duplicate relocations.
 constexpr unsigned child=(edges+1)*16;
 for(unsigned n=0;n<edges;++n)link(n*16,child);
 put(child,nop);
 request.buffers[0]={1,base,edges*16};
 CHECK(plan.build(&bo,1,snapshot.data(),request)&&plan.nodes()==2&&plan.relocations()==edges);
 request.buffer_count=2;
 request.buffers[1]={1,base+16,16};
 CHECK(!plan.build(&bo,1,snapshot.data(),request)&&plan.code()==41&&plan.detail()==edges);
 request.buffers[0].bytes-=16;
 CHECK(plan.build(&bo,1,snapshot.data(),request)&&plan.nodes()==3&&plan.relocations()==edges-1);

 request.buffer_count=1;
 request.buffers[0].bytes=12*patches;
 for(unsigned n=0;n<=patches;++n){put(n*12,shader);put(n*12+4,base+0xf0000);put(n*12+8,0);}
 CHECK(plan.build(&bo,1,snapshot.data(),request)&&plan.nodes()==1&&plan.relocations()==patches);
 request.buffers[0].bytes+=12;
 CHECK(!plan.build(&bo,1,snapshot.data(),request)&&plan.code()==6);
 puts("PASS: large acyclic submission graph, shared streams, relocation deduplication and independent capacity bounds");
}

static void blit_descriptor_tests(){
 std::vector<unsigned char> snapshot(0x400000);
 uint32_t load=0,samplerBase=0,textureBase=0;
 CHECK(AdrenoPM4Type7(0x34,3,&load)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type4(0xa9e0,2,&samplerBase)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type4(0xa9e4,2,&textureBase)==AdrenoPM4Success);
 const uint32_t commands[]={load,0x520000,0x810040,0,samplerBase,0x810040,0,
                            load,0x524000,0x810000,0,textureBase,0x810000,0};
 const uint32_t descriptors[]={0x820000,0x120000,8|(8<<15),0x30,0,0,512,0,
                               0,0,0,0,0,0,0,0,0x1242,0x80000000,0,0};
 memcpy(snapshot.data(),commands,sizeof commands);
 memcpy(snapshot.data()+0x10000,descriptors,sizeof descriptors);
 Ace6RuntimeBo bos[]={{1,0x800000,4096,1,0},{2,0x810000,4096,1,0},{3,0x820000,4096,3,0}};
 NativeAdrenoAbiSubmit request{};
 request.buffer_count=1;
 request.buffers[0]={1,0x800000,sizeof commands};
 Ace6RuntimeSubmissionPlan plan;
 CHECK(plan.build(bos,3,snapshot.data(),request));
 CHECK(plan.packets==4&&plan.sampler_descriptors==1&&plan.texture_descriptors==1);
 auto relocated=snapshot;
 plan.apply(relocated.data());
 auto read=[&](size_t offset){uint32_t value;memcpy(&value,relocated.data()+offset,4);return value;};
 CHECK(read(8)==0xc10040&&read(20)==0xc10040&&read(36)==0xc10000&&read(48)==0xc10000);
 CHECK(read(0x10000)==0x820000);

 auto write=[&](size_t offset,uint32_t value){memcpy(snapshot.data()+offset,&value,4);};
 write(0x10040,0x1256);
 CHECK(plan.build(bos,3,snapshot.data(),request));
 write(0x10048,128);
 CHECK(!plan.build(bos,3,snapshot.data(),request)&&plan.code()==72);
 write(0x10048,0);
 write(20,0x810080);
 CHECK(!plan.build(bos,3,snapshot.data(),request)&&plan.code()==71);
 write(20,0x810040);
 bos[1].imported=true;
 CHECK(!plan.build(bos,3,snapshot.data(),request)&&plan.code()==62);
 bos[1].imported=false;
 write(0x10000,0x820fc0);
 CHECK(!plan.build(bos,3,snapshot.data(),request)&&plan.code()==2);
 puts("PASS: A8xx clear/blit sampler and texture pairs, frozen address relocation, and descriptor ownership checks");
}

static void readonly_pipeline_tests(){
 std::vector<unsigned char> input(0x400000);
 auto put=[&](unsigned at,const uint32_t *packet,size_t bytes){memcpy(input.data()+at,packet,bytes);};
 uint32_t draw=0,vs=0,write=0;
 CHECK(AdrenoPM4Type7(0x38,7,&draw)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type4(0xa81c,2,&vs)==AdrenoPM4Success);
 CHECK(AdrenoPM4Type7(0x3d,3,&write)==AdrenoPM4Success);
 uint32_t shader[]={vs,0x810000,0};
 uint32_t indexed[]={draw,0x504,1,6,0,0x810400,0,512};
 uint32_t memwrite[]={write,0x810400,0,42};
 NativeAdrenoAbiSubmit request{};
 request.buffer_count=1;
 request.buffers[0]={1,0x800000,sizeof shader+sizeof indexed};
 Ace6RuntimeSubmissionPlan plan;
 for(unsigned order=0;order<2;++order){
  const unsigned vsAt=order?0:sizeof indexed, drawAt=order?sizeof shader:0;
  put(vsAt,shader,sizeof shader);
  put(drawAt,indexed,sizeof indexed);
  Ace6RuntimeBo bos[]={{1,0x800000,0x4000,1,0},{2,0x810000,0x4000,1,0}};
  CHECK(plan.build(bos,2,input.data(),request)&&bos[1].roles==3);
  auto relocated=input;
  plan.apply(relocated.data());
  uint32_t shaderVa=0,indexVa=0;
  memcpy(&shaderVa,relocated.data()+vsAt+4,4);
  memcpy(&indexVa,relocated.data()+drawAt+20,4);
  CHECK(shaderVa==0xc10000&&indexVa==0x810400);
  bos[1].permissions=3;
  CHECK(!plan.build(bos,2,input.data(),request)&&plan.code()==4);
  bos[1].permissions=1;
  bos[1].imported=true;
  CHECK(!plan.build(bos,2,input.data(),request)&&plan.code()==62);
 }
 put(0,shader,sizeof shader);
 put(sizeof shader,memwrite,sizeof memwrite);
 request.buffers[0].bytes=sizeof shader+sizeof memwrite;
 Ace6RuntimeBo bos[]={{1,0x800000,0x4000,1,0},{2,0x810000,0x4000,3,0}};
 CHECK(!plan.build(bos,2,input.data(),request)&&plan.code()==4);
 bos[1].permissions=1;
 CHECK(!plan.build(bos,2,input.data(),request)&&plan.code()==3);
 puts("PASS: shared GPU-read-only pipeline BO, private shader relocation and live data address; writable and imported aliasing refused");
}

static void indexed_draw_tests(){
 std::vector<unsigned char> input(0x400000);
 const Ace6RuntimeBo original[]={{1,0x800000,0x4000,1,0},{2,0x810000,0x4000,1,0}};
 Ace6RuntimeBo bos[2];
 Ace6RuntimeSubmissionPlan plan;
 NativeAdrenoAbiSubmit request{};
 request.buffer_count=1;
 request.buffers[0]={1,0x800000,32};
 uint32_t header=0;
 CHECK(AdrenoPM4Type7(0x38,7,&header)==AdrenoPM4Success);
 for(unsigned size=0;size<3;++size){
  const unsigned bytes=1u<<size;
  uint32_t draw[]={header,0x104u|(size<<10),1,6,10,0x814000u-16*bytes,0,16};
  memcpy(input.data(),draw,sizeof draw);
  memcpy(bos,original,sizeof bos);
  CHECK(plan.build(bos,2,input.data(),request)&&bos[0].roles==1&&bos[1].roles==2);
  plan.apply(input.data());
  CHECK(!memcmp(input.data(),draw,sizeof draw));
 }
 const uint32_t draw[]={header,0x504,1,6,0,0x813ff4,0,6};
 for(unsigned kind=0;kind<9;++kind){
  uint32_t packet[8];
  memcpy(packet,draw,sizeof packet);
  memcpy(bos,original,sizeof bos);
  if(kind==0)packet[1]|=2u<<6;
  if(kind==1)packet[1]|=2u<<10;
  if(kind==2)packet[1]|=1u<<14;
  if(kind==3)packet[4]=1;
  if(kind==4)packet[5]++;
  if(kind==5){packet[5]=0x800000;bos[0].permissions=3;}
  if(kind==6)packet[6]=1;
  if(kind==7)packet[7]++;
  if(kind==8)bos[1].permissions=0;
  memcpy(input.data(),packet,sizeof packet);
  CHECK(!plan.build(bos,2,input.data(),request));
 }
 puts("PASS: indexed draws keep 8/16/32-bit indices in their owned data buffer; nine malformed or out-of-range draws refused");
}

static void large_descriptor_table_tests(){
 constexpr uint32_t base=Ace6RuntimeSubmissionPlan::UserStart,tables=0x10000;
 constexpr unsigned max=Ace6RuntimeSubmissionPlan::MaxTables,prefetchMax=Ace6RuntimeSubmissionPlan::MaxPrefetches;
 std::vector<unsigned char> raw(0x80000);
 auto put=[&](unsigned at,uint32_t v){memcpy(raw.data()+at,&v,4);};
 uint32_t bind[2]{},load=0;
 CHECK(AdrenoPM4Type4(0xab0a,2,&bind[0])==AdrenoPM4Success);
 CHECK(AdrenoPM4Type4(0xab0c,2,&bind[1])==AdrenoPM4Success);
 CHECK(AdrenoPM4Type7(0x32,3,&load)==AdrenoPM4Success);
 unsigned at=0;
 auto binding=[&](unsigned n,unsigned slot=0){put(at,bind[slot]);put(at+4,(base+tables+n*64)|3);put(at+8,0);at+=12;};
 auto prefetch=[&](unsigned units,unsigned slot=0,unsigned offset=0){put(at,load);put(at+4,(units<<22)|(1u<<16)|(4u<<18));put(at+8,(slot<<28)|offset);put(at+12,0);at+=16;};
 Ace6RuntimeBo bos[]={{1,base,0x10000,1,0},{2,base+tables,raw.size()-tables,1,0}};
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;Ace6RuntimeSubmissionPlan plan;
 auto build=[&](){q.buffers[0]={1,base,at};return plan.build(bos,2,raw.data(),q);};

 for(unsigned n=0;n<128;++n)binding(n);
 binding(0);binding(0,1);binding(128,1);
 for(unsigned n=0;n<512;++n)prefetch(1);
 put(tables+128*64+12,1); // Slot 1 is unused by the prefetches.
 CHECK(build()&&plan.descriptorTables()==130&&plan.typed_descriptors==128&&plan.relocations()==131);
 put(tables+127*64+12,1); // The last distinct slot 0 binding must still be checked.
 CHECK(!build()&&plan.code()==48&&plan.where()==tables+127*64);
 put(tables+127*64+12,0);put(tables+128*64+12,0);

 at=0;for(unsigned n=0;n<max;++n)binding(n);
 CHECK(build()&&plan.descriptorTables()==max);
 binding(max);CHECK(!build()&&plan.code()==44&&plan.detail()==max);

 at=0;binding(0);
 for(unsigned n=0;n<prefetchMax;++n)prefetch(1,0,n*16);
 CHECK(build()&&plan.descriptorTables()==1&&plan.typed_descriptors==prefetchMax);
 prefetch(1,0,prefetchMax*16);CHECK(!build()&&plan.code()==74&&plan.detail()==prefetchMax);

 at=0;binding(0);prefetch(1,1);
 CHECK(!build()&&plan.code()==49);
 at=0;binding(0);prefetch(2,0,(unsigned(raw.size())-tables-64)/4);
 CHECK(!build()&&plan.code()==2); // Entire requested range must stay in its owner.
 at=0;for(unsigned n=0;n<max;++n)binding(n);
 prefetch(Ace6RuntimeSubmissionPlan::MaxTypedDescriptors/max);
 CHECK(build()&&plan.typed_descriptors==Ace6RuntimeSubmissionPlan::MaxTypedDescriptors);
 prefetch(1,0,16);CHECK(!build()&&plan.code()==75);
 puts("PASS: large descriptor table and prefetch sets, slot isolation, range checks, duplicate elimination and validation budget");
}

static void texture_tests(){
 std::vector<unsigned char> raw(0x400000);auto put=[&](unsigned at,uint32_t v){memcpy(raw.data()+at,&v,4);};
 Ace6RuntimeBo orig[]={{1,0x800000,0x4000,1,0},{2,0x810000,0x4000,1,0},{3,0x820000,0x4000,1,0}};
 uint32_t h=0;CHECK(AdrenoPM4Type4(0xab0a,2,&h)==AdrenoPM4Success);put(0,h);put(4,0x810103);put(8,0);
 CHECK(AdrenoPM4Type7(0x32,3,&h)==AdrenoPM4Success);put(12,h);put(16,(1u<<22)|(1u<<16)|(4u<<18)|(1u<<14));put(20,0);put(24,0);
 put(28,h);put(32,(1u<<22)|(1u<<16)|(4u<<18));put(36,16);put(40,0);
 put(0x10100,0x820000);put(0x10104,0x120000);put(0x10108,8|(8<<15));put(0x1010c,0x30);put(0x10118,64*8);put(0x10140,2);
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,0x800000,44};Ace6RuntimeBo bos[3];memcpy(bos,orig,sizeof bos);Ace6RuntimeSubmissionPlan plan;
 CHECK(plan.build(bos,3,raw.data(),q));CHECK(plan.descriptorTables()==1&&plan.texture_descriptors==1&&plan.sampler_descriptors==1);CHECK(bos[1].roles==1&&bos[2].roles==2);auto copy=raw;plan.apply(copy.data());uint32_t value=0;memcpy(&value,copy.data()+4,4);CHECK(value==0xc10103);memcpy(&value,copy.data()+0x10100,4);CHECK(value==0x820000);
 /* Poison the previous contents. The lazy build must copy the command and
  * descriptor BOs exactly once, while the live texture stays outside it. */
 std::vector<unsigned char> lazy(raw.size(),0xcc);
 struct Capture {const Ace6RuntimeBo *bos;const unsigned char *source;unsigned char *destination;uint32_t start=0x800000;unsigned copied=0;};
 Capture capture{bos,raw.data(),lazy.data()};
 const auto freeze=+[](void *p,unsigned n){
  auto &c=*static_cast<Capture *>(p);
  CHECK(n<2&&!(c.copied&(1u<<n)));
  c.copied|=1u<<n;
  const auto &bo=c.bos[n];const size_t offset=bo.iova-c.start;
  memcpy(c.destination+offset,c.source+offset,bo.bytes);
 };
 CHECK(plan.build(bos,3,lazy.data(),q,freeze,&capture)&&capture.copied==3&&bos[2].roles==2);
 plan.apply(lazy.data());
 for(unsigned n=0;n<2;++n){const size_t offset=bos[n].iova-0x800000;CHECK(!memcmp(lazy.data()+offset,copy.data()+offset,bos[n].bytes));}
 CHECK(lazy[0x20000]==0xcc);
 // Exercise the top of the desktop window with just two 16 KiB snapshot slots.
 {
  const uint32_t start=Ace6WideClientStart+Ace6WideAutoBytes-0x24000;
  Ace6RuntimeBo high[3];
  memcpy(high,orig,sizeof high);
  for(auto &bo:high)bo.iova+=start-0x800000;
  auto request=q;
  request.buffers[0].iova=start;
  auto source=raw;
  const uint32_t table=start+0x10103,texture=start+0x20000;
  memcpy(source.data()+4,&table,4);
  memcpy(source.data()+0x10100,&texture,4);
  std::vector<unsigned char> packed(0x8000,0xcc);
  Capture context{high,source.data(),packed.data(),start};
  const auto pack=+[](void *p,unsigned n,uint32_t offset){
   auto &c=*static_cast<Capture *>(p);
   CHECK(n<2&&offset==n*0x4000&&!(c.copied&(1u<<n)));
   c.copied|=1u<<n;
   memcpy(c.destination+offset,c.source+(c.bos[n].iova-c.start),c.bos[n].bytes);
  };
  Ace6RuntimeSubmissionPlan compact;
  // The 1 GiB desktop range fits below admission and leases. Its fixed-size
  // packed snapshot fits above them, while a second 1 GiB mirror cannot.
  CHECK(Ace6WideClientStart+Ace6WideAutoBytes==Ace6AdmissionStart);
  CHECK(!compact.configureWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart));
  CHECK(!compact.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6WidePrivateStart,packed.size()));
  CHECK(!compact.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart,0));
  CHECK(!compact.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart,0x28004000));
  CHECK(!compact.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart,0x4001));
  CHECK(compact.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart,packed.size()));
  CHECK(compact.build(high,3,packed.data(),request,nullptr,&context,pack));
  CHECK(context.copied==3&&compact.roots[0]==Ace6PackedPrivateStart&&compact.snapshotOffset(1)==0x4000);
  compact.apply(packed.data());
  memcpy(&value,packed.data()+4,4);CHECK(value==Ace6PackedPrivateStart+0x4103);
  memcpy(&value,packed.data()+0x4100,4);CHECK(value==texture);
  context.copied=0;
  high[2].iova+=0x1000;
  CHECK(!compact.build(high,3,packed.data(),request,nullptr,&context,pack)&&compact.code()==38);
  high[2].iova-=0x1000;
  high[2].bytes=0x1000;
  const uint32_t end=texture+0xfc0;
  memcpy(source.data()+0x10100,&end,4);
  CHECK(!compact.build(high,3,packed.data(),request,nullptr,&context,pack)&&compact.code()==2);
  Ace6RuntimeSubmissionPlan small;
  CHECK(small.configurePackedWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6PackedPrivateStart,0x4000));
  context.copied=0;
  CHECK(!small.build(high,3,packed.data(),request,nullptr,&context,pack)&&small.code()==76&&context.copied==1);
 }
 capture.copied=0;bos[1].imported=true;
 CHECK(!plan.build(bos,3,lazy.data(),q,freeze,&capture)&&capture.copied==1);
 bos[1].imported=false;
 // Desktop processes can retain over 256 BOs even when only two are
 // needed to prepare a frame. Use the same sparse input in that case.
 static_assert(Ace6RuntimeSubmissionPlan::MaxBuffers==16384);
 const uint32_t desktopStart=Ace6WideClientStart,desktopWindow=0x5000000;
 const uint32_t desktopOffset=desktopStart-0x800000;
 std::vector<unsigned char> desktopRaw(desktopWindow);
 memcpy(desktopRaw.data(),raw.data(),raw.size());
 const uint32_t tableVa=0x810103+desktopOffset,textureVa=0x820000+desktopOffset;
 memcpy(desktopRaw.data()+4,&tableVa,4);
 memcpy(desktopRaw.data()+0x10100,&textureVa,4);
 std::vector<unsigned char> desktopSnapshot(desktopWindow,0xcc);
 std::vector<Ace6RuntimeBo> desktop(bos,bos+3);
 for(auto &bo:desktop)bo.iova+=desktopOffset;
 for(unsigned n=desktop.size();n<Ace6RuntimeSubmissionPlan::MaxBuffers;++n)
  desktop.push_back({n+1,desktopStart+0x30000+uint64_t(n-3)*4096,4096,1,0});
 Ace6RuntimeSubmissionPlan desktopPlan;
 CHECK(desktopPlan.configureWindow(desktopStart,desktopWindow,desktopStart+desktopWindow));
 auto desktopRequest=q;
 desktopRequest.buffers[0].iova=desktopStart;
 capture={desktop.data(),desktopRaw.data(),desktopSnapshot.data(),desktopStart};
 CHECK(desktopPlan.build(desktop.data(),277,desktopSnapshot.data(),desktopRequest,freeze,&capture)&&capture.copied==3&&desktop[2].roles==2);
 capture.copied=0;
 CHECK(desktopPlan.build(desktop.data(),desktop.size(),desktopSnapshot.data(),desktopRequest,freeze,&capture)&&capture.copied==3);
 // BO tokens are not assigned in VA order. Keep the freeze callback's
 // command indices and move the referenced texture to a distant token.
 const auto texture=desktop[2];
 desktop[2]=desktop.back();
 desktop.back()=texture;
 capture.copied=0;
 CHECK(desktopPlan.build(desktop.data(),desktop.size(),desktopSnapshot.data(),desktopRequest,freeze,&capture));
 CHECK(capture.copied==3&&desktop.back().roles==2&&desktop[2].roles==0);
 capture.copied=0;
 desktop.back().handle=desktop[0].handle;
 CHECK(!desktopPlan.build(desktop.data(),desktop.size(),desktopSnapshot.data(),desktopRequest,freeze,&capture));
 CHECK(desktopPlan.code()==39&&capture.copied==0);
 desktop.back()=texture;
 desktop.back().iova=desktop[1].iova;
 CHECK(!desktopPlan.build(desktop.data(),desktop.size(),desktopSnapshot.data(),desktopRequest,freeze,&capture));
 CHECK(desktopPlan.code()==39&&capture.copied==0);
 desktop.back()=texture;
 desktop.push_back({});
 CHECK(!desktopPlan.build(desktop.data(),desktop.size(),desktopSnapshot.data(),desktopRequest,freeze,&capture));
 /* Adjacent PM4 in the same descriptor BO is not a descriptor. */
 uint32_t packet=0;CHECK(AdrenoPM4Type7(0x32,3,&packet)==AdrenoPM4Success);put(0x10000,packet);put(0x10004,0x924000);put(0x10008,0x810100);put(0x1000c,0);put(0x10180,0xdeadbeef);
 memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q)&&plan.typed_descriptors==2&&plan.texture_descriptors==1&&plan.sampler_descriptors==1);
 const auto saved=raw;unsigned refused=0;
 for(unsigned bad=0;bad<12;++bad){raw=saved;memcpy(bos,orig,sizeof bos);
  if(bad==0)put(0x10100,0xb00000);if(bad==1)put(0x10110,4);if(bad==2)put(0x1010c,0x20);if(bad==3)put(0x10108,0);if(bad==4)put(0x10148,0x100);if(bad==5)put(0x10118,8);if(bad==6)put(20,1);if(bad==7)put(20,0x10000000);if(bad==8)put(0x10104,0x220000);if(bad==9)put(0x10128,1);if(bad==10)put(0x10118,0x10000200);if(bad==11)put(4,0x810101);
  CHECK(!plan.build(bos,3,raw.data(),q));++refused;
 }
 raw=saved;put(0x10140,0);memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q)&&plan.sampler_descriptors==1);
 raw=saved;put(0x10100,0x821000);put(0x10108,16|(16<<15));put(0x10118,128*8);memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q));
 printf("PASS: runtime bindless tables, linear RGBA textures and nearest samplers; changed dimensions/base accepted, tagged private descriptor relocation, shared command/descriptor BO and typed zero sampler, live texture dependency, %u malformed descriptor/prefetch refusals; no GPU execution\n",refused);
}

static void memory_write_tests(){
 for(unsigned wide=0;wide<2;++wide){const uint32_t start=wide?Ace6WideClientStart:0x800000u,bytes=wide?Ace6FullMirrorBytes:0x400000u;std::vector<unsigned char> data(bytes);auto *v=reinterpret_cast<uint32_t *>(data.data());uint32_t h=0;CHECK(AdrenoPM4Type7(0x3d,5,&h)==AdrenoPM4Success);const uint32_t packet[]={h,start+0x10000+8,0,0x12345678,0,0xfedcba98};memcpy(v,packet,sizeof packet);
  const Ace6RuntimeBo orig[]={{1,start,16384,1,0},{2,start+0x10000,16384,3,0}};Ace6RuntimeBo bos[2];NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,start,sizeof packet};Ace6RuntimeSubmissionPlan plan;if(wide)CHECK(plan.configureWide());memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,2,data.data(),q)&&plan.memory_writes==1&&bos[0].roles==1&&bos[1].roles==4);plan.apply(data.data());CHECK(v[1]==packet[1]&&v[3]==packet[3]);
  for(unsigned bad=0;bad<7;++bad){memcpy(v,packet,sizeof packet);memcpy(bos,orig,sizeof bos);auto request=q;
   if(bad==0)bos[1].permissions=1;if(bad==1)v[1]=start+0x10000+16384-4;if(bad==2)v[1]++;if(bad==3){CHECK(AdrenoPM4Type7(0x3d,2,v)==AdrenoPM4Success);request.buffers[0].bytes=12;}if(bad==4)v[2]=1;if(bad==5){bos[0].permissions=3;v[1]=start+4096;}if(bad==6)v[1]=wide?Ace6WidePrivateStart:0xc00000;
   CHECK(!plan.build(bos,2,data.data(),request));
  }
 }
 puts("PASS: generic CP_MEM_WRITE grammar on both geometries; dynamic 64-bit target/data, owned writable extent, immutable inline payload, seven alignment/permission/bounds/private/self-modification controls each; no GPU execution");
}

static void query_packet_tests(){
 for(unsigned wide=0;wide<2;++wide){const uint32_t start=wide?Ace6WideClientStart:0x800000u;std::vector<unsigned char> raw(wide?Ace6FullMirrorBytes:0x400000);auto *v=reinterpret_cast<uint32_t *>(raw.data());Ace6RuntimeSubmissionPlan plan;if(wide)CHECK(plan.configureWide());const Ace6RuntimeBo orig[]={{1,start,16384,1,0},{2,start+0x10000,16384,1,0},{3,start+0x20000,16384,3,0}};Ace6RuntimeBo bos[3];NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,start,16};uint32_t h=0;CHECK(AdrenoPM4Type7(0x3e,3,&h)==AdrenoPM4Success);const uint32_t timestamp[]={h,Ace6RuntimeTimestampRegister|(2u<<18)|(1u<<30),start+0x20008,0};memcpy(v,timestamp,sizeof timestamp);memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q)&&plan.timestamp_reads==1&&bos[2].roles==4);
  for(unsigned bad=0;bad<7;++bad){memcpy(v,timestamp,sizeof timestamp);memcpy(bos,orig,sizeof bos);if(bad==0)v[1]^=1;if(bad==1)v[1]|=1u<<31;if(bad==2)v[1]&=~(1u<<30);if(bad==3)v[1]|=1u<<18;if(bad==4)v[2]+=4;if(bad==5)bos[2].permissions=1;if(bad==6)v[3]=1;CHECK(!plan.build(bos,3,raw.data(),q));}
  CHECK(AdrenoPM4Type7(0x73,5,&h)==AdrenoPM4Success);const uint32_t copy[]={h,0x60000000,start+0x20008,0,start+0x10008,0};q.buffers[0].bytes=sizeof copy;memcpy(v,copy,sizeof copy);memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q)&&plan.memory_copies==1&&bos[1].roles==2&&bos[2].roles==4);
  for(unsigned bad=0;bad<6;++bad){memcpy(v,copy,sizeof copy);memcpy(bos,orig,sizeof bos);if(bad==0)v[1]|=1u<<31;if(bad==1)v[1]|=2;if(bad==2)v[2]+=4;if(bad==3)v[4]=start+0x10000+16384-4;if(bad==4)bos[2].permissions=1;if(bad==5)v[4]=start+0x30000;CHECK(!plan.build(bos,3,raw.data(),q));}
  CHECK(AdrenoPM4Type7(0x59,1,v)==AdrenoPM4Success);v[1]=1;q.buffers[0].bytes=8;memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q)&&plan.query_barriers==1);v[1]=0;CHECK(!plan.build(bos,3,raw.data(),q));v[1]=2;CHECK(!plan.build(bos,3,raw.data(),q));
  const uint32_t barriers[]={0x12,0x13};for(const unsigned op:barriers){CHECK(AdrenoPM4Type7(op,0,v)==AdrenoPM4Success);q.buffers[0].bytes=4;memcpy(bos,orig,sizeof bos);CHECK(plan.build(bos,3,raw.data(),q));}
 }
 puts("PASS: catalog-only 64-bit timestamp reads, 32/64-bit owned-memory arithmetic/copy grammar and zero-operand wait barriers; 13 register/flag/extent/alignment/permission refusals per geometry; no hardware");
}

static void indirect_tests(){std::vector<unsigned char> raw(0x400000);auto *v=reinterpret_cast<uint32_t *>(raw.data());uint32_t h=0;CHECK(AdrenoPM4Type7(0x32,3,&h)==AdrenoPM4Success);v[0]=h;v[1]=0x924000;v[2]=0x810000;v[3]=0;auto *d=v+0x10000/4;d[0]=0x820000;d[1]=0x120000;d[2]=8|(8<<15);d[3]=0x30;d[6]=512;const Ace6RuntimeBo orig[]={{1,0x800000,16384,1,0},{2,0x810000,16384,1,0},{3,0x820000,16384,3,0}};Ace6RuntimeBo bo[3];NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,0x800000,16};Ace6RuntimeSubmissionPlan p;memcpy(bo,orig,sizeof bo);CHECK(p.build(bo,3,raw.data(),q)&&p.indirect_tables==1);p.apply(raw.data());CHECK(v[2]==0xc10000&&d[0]==0x820000);for(unsigned n=0;n<5;++n){v[2]=0x810000;d[4]=0;v[1]=0x924000;if(n==0)v[2]++;if(n==1)v[1]-=0x400000;if(n==2)d[4]=4;if(n==3)d[0]=0xb00000;if(n==4)q.buffers[0].bytes=12;memcpy(bo,orig,sizeof bo);CHECK(!p.build(bo,3,raw.data(),q));d[0]=0x820000;}puts("PASS: indirect FS texture descriptor extent/relocation and five refusal controls; no hardware");}

static void gmem_tests(){
 for(unsigned wide=0;wide<2;++wide){const uint32_t start=wide?Ace6WideClientStart:0x800000;std::vector<unsigned char> raw(wide?Ace6FullMirrorBytes:0x400000);auto *v=reinterpret_cast<uint32_t *>(raw.data());uint32_t h=0;CHECK(AdrenoPM4Type7(0x32,3,&h)==AdrenoPM4Success);v[0]=h;v[1]=0x924000;v[2]=start+0x10000;v[3]=0;
  uint32_t *d=v+0x10000/4;const uint32_t descriptor[16]={0,0x120000,64|(64<<15),0x358c30,2,0,384,0,0,0,0,0,0,0,0,0};memcpy(d,descriptor,sizeof descriptor);
  const Ace6RuntimeBo orig[]={{1,start,16384,1,0},{2,start+0x10000,16384,1,0}};Ace6RuntimeBo bo[2];NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,start,16};Ace6RuntimeSubmissionPlan p;if(wide)CHECK(p.configureWide());memcpy(bo,orig,sizeof bo);CHECK(p.build(bo,2,raw.data(),q)&&p.gmem_textures==1&&p.texture_descriptors==1&&p.indirect_tables==1&&bo[1].roles==1);p.apply(raw.data());CHECK(v[2]==(wide?Ace6WidePrivateStart:0xc00000)+0x10000&&d[0]==0&&d[6]==384);
  for(unsigned n=0;n<16;++n){memcpy(d,descriptor,sizeof descriptor);v[2]=start+0x10000;memcpy(bo,orig,sizeof bo);
   if(n==0)d[0]=Ace6RuntimeGmemBytes;if(n==1)d[0]=Ace6RuntimeGmemBytes-64;if(n==2)d[1]|=1;if(n==3)d[0]=32;if(n==4)d[4]|=4;if(n==5)d[4]|=8;if(n==6)d[4]|=0x10;if(n==7)d[5]=1;if(n==8)d[6]=128;if(n==9)d[6]=388;if(n==10)d[6]|=1u<<28;if(n==11)d[7]=1;if(n==12)d[8]=1;if(n==13)d[9]=1;if(n==14)d[4]=0;if(n==15)d[2]|=1u<<30;
   CHECK(!p.build(bo,2,raw.data(),q));
  }
  memcpy(d,descriptor,sizeof descriptor);d[0]=0x1000;d[2]=32|(16<<15);d[6]=256;v[2]=start+0x10000;memcpy(bo,orig,sizeof bo);CHECK(p.build(bo,2,raw.data(),q)&&p.gmem_textures==1);
  memcpy(d,descriptor,sizeof descriptor);d[0]=Ace6RuntimeGmemBytes-384*64;v[2]=start+0x10000;memcpy(bo,orig,sizeof bo);CHECK(p.build(bo,2,raw.data(),q));
 }
 puts("PASS: A8xx on-chip GMEM descriptors: zero/nonzero offsets, byte pitch, full catalog-sized tile footprint, immutable descriptor relocation; 16 flag/alignment/plane/mip/sample/range refusals in each geometry; no GPU execution");
}

static void tiled_mip_view_tests(){
 // The descriptor BO and command BO are the only entries in the packed snapshot.
 constexpr uint32_t start=Ace6WideClientStart, heap=0x1ba48000, end=0x1d348000;
 Ace6RuntimeBo bos[]={{1,start,0x4000,1,0},{2,start+0x4000,0x4000,1,0},
                     {0x96,heap,end-heap,3,0},{0x97,end,0x4000,3,0}};
 NativeAdrenoAbiSubmit request{};
 request.buffer_count=1;
 request.buffers[0]={1,start,16};
 std::vector<uint32_t> source(0x8000/4),snapshot(source.size());
 CHECK(AdrenoPM4Type7(0x32,3,source.data())==AdrenoPM4Success);
 source[1]=0x924000;
 source[2]=start+0x4000;
 auto *d=source.data()+0x4000/4;
 struct Copy {uint32_t *source,*snapshot;unsigned copied;};
 Copy copy{source.data(),snapshot.data(),0};
 const auto pack=+[](void *opaque,unsigned index,uint32_t offset){
  auto &c=*static_cast<Copy *>(opaque);
  CHECK(index<2&&index==c.copied&&offset==index*0x4000);
  memcpy(c.snapshot+offset/4,c.source+offset/4,0x4000);
  ++c.copied;
 };
 Ace6RuntimeSubmissionPlan plan;
 CHECK(plan.configurePackedWindow(start,Ace6WideAutoBytes,Ace6PackedPrivateStart,0x8000));
 const auto build=[&](){
  copy.copied=0;
  const bool ok=plan.build(bos,4,snapshot.data(),request,nullptr,&copy,pack);
  CHECK(copy.copied==2);
  return ok;
 };
 struct View {uint32_t dimensions,pitch,stridePages,levelBytes,base;};
 // Rebase the two recorded descriptors into the v114 allocation. Include
 // an odd height where the last 15 padded rows alone cross the BO boundary.
 const View views[]={
  {0x01500140,0x02002800,0x46f,0xd2000,0x1cf7a000},
  {0x00a00180,0x02003000,0x287,0x78000,end-0xa0000},
  {64|(17<<15),0x02000800,0xa,0x2000,end-0x3000}
 };
 for(const auto &view:views){
  const uint32_t descriptor[16]={view.base,0x120000,view.dimensions,0x358c30,3,0,view.pitch,view.stridePages};
  memcpy(d,descriptor,sizeof descriptor);
  CHECK(view.base+(view.stridePages<<12)>end&&view.base+view.levelBytes<=end);
  CHECK(build()&&plan.tiled_tail_views==1&&!plan.rejectedTexture()&&!plan.ownerMiss().kind);
  CHECK(bos[2].roles==2&&bos[3].roles==0);
  plan.apply(snapshot.data());
  CHECK(snapshot[2]==Ace6PackedPrivateStart+0x4000);
  CHECK(!memcmp(snapshot.data()+0x4000/4,descriptor,sizeof descriptor));
  d[0]=end-view.levelBytes;
  CHECK(build()&&plan.tiled_tail_views==1);
  d[0]+=64;
  CHECK(!build()&&plan.code()==2&&plan.rejectedTexture()&&plan.tiled_tail_views==0);
  const auto &miss=plan.ownerMiss();
  CHECK(miss.kind==Ace6RuntimeOwnerMissCrossesTail&&miss.va==d[0]&&miss.bytes==view.levelBytes);
  CHECK(miss.previous.handle==0x96&&miss.next.handle==0x97);
  d[0]=view.base;
  bos[2].permissions=2;
  CHECK(!build()&&plan.code()==3);
  bos[2].permissions=3;
  d[7]=(bos[2].bytes>>12)+1;
  CHECK(!build()&&plan.code()==63&&plan.rejectedTexture());
  d[7]=view.stridePages;
  d[6]|=1u<<28;
  CHECK(!build()&&plan.code()==46);
 }
 puts("PASS: packed A830 single-mip views with parent stride, exact tail, padded-row overrun, adjacent BO, permissions and stride bounds");
}

static void tiled_tests(){
 tiled_mip_view_tests();
 for(unsigned wide=0;wide<2;++wide){
  const uint32_t start=wide?Ace6WideClientStart:0x800000,height=wide?2800:128,pitch=5120;
  const uint64_t extent=uint64_t(pitch)*((height+15)&~15u);
  std::vector<unsigned char> raw(wide?Ace6FullMirrorBytes:0x400000);
  auto *v=reinterpret_cast<uint32_t *>(raw.data());uint32_t header=0;
  CHECK(AdrenoPM4Type7(0x32,3,&header)==AdrenoPM4Success);
  v[0]=header;v[1]=0x924000;v[2]=start+0x10000;
  auto *d=v+0x10000/4;
  const uint32_t original[16]={start+0x20000,0x120000,1272|(height<<15),0x358c30,3,0,0x02000000|pitch*8,uint32_t(extent/4096),0,0,0,0,0,0,0,0};
  const Ace6RuntimeBo saved[]={{1,start,16384,1,0},{2,start+0x10000,16384,1,0},{3,start+0x20000,extent,3,0}};
  Ace6RuntimeBo bo[3];NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,start,16};
  Ace6RuntimeSubmissionPlan plan;if(wide)CHECK(plan.configureWide());
  memcpy(d,original,sizeof original);memcpy(bo,saved,sizeof bo);
  CHECK(plan.build(bo,3,raw.data(),q)&&bo[1].roles==1&&bo[2].roles==2);
  plan.apply(raw.data());CHECK(v[2]==plan.privateStart()+0x10000&&d[0]==start+0x20000);
  for(unsigned n=0;n<20;++n){
   memcpy(d,original,sizeof original);memcpy(bo,saved,sizeof bo);v[2]=start+0x10000;
   if(n==0)d[4]|=4;if(n==1)d[4]|=8;if(n==2)d[4]|=32;
   if(n==3)d[5]=1;if(n==4)d[6]|=1u<<28;if(n==5)d[6]=0x01000000|pitch*8;
   if(n==6)d[6]=0x0f000000|pitch*8;if(n==7)d[6]=0x02000000|(pitch+64)*8;
   if(n==8)d[7]=0;if(n==9)--d[7];if(n==10)d[7]|=1u<<23;
   if(n==11)d[7]|=1u<<24;if(n==12)d[8]=1;if(n==13)d[0]+=64;
   if(n==14)d[1]=0x220000;if(n==15)d[2]=(pitch/4+1)|(height<<15);
   if(n==16)d[7]=0x7fffff;if(n==17)d[3]=(d[3]&~255u)|0x31;
   if(n==18)bo[1].imported=true;if(n==19)bo[2].bytes-=4096;
   CHECK(!plan.build(bo,3,raw.data(),q));
  }
  memcpy(d,original,sizeof original);memcpy(bo,saved,sizeof bo);v[2]=start+0x10000;
  bo[2].permissions=1;bo[2].imported=true;CHECK(plan.build(bo,3,raw.data(),q)&&bo[2].roles==2);
  // Different dimensions and padded rows use the same owner/extent rules.
  d[2]=64|(17<<15);d[6]=0x02000000|256*8;d[7]=2;
  memcpy(bo,saved,sizeof bo);CHECK(plan.build(bo,3,raw.data(),q));
  // Mesa FMT6_16_16_16_16_FLOAT (RGBA16Float) doubles the minimum row size.
  const uint32_t rgba16Slice=wide?7000:320;
  const uint64_t rgba16Bytes=wide?32*1024*1024:2*1024*1024;
  memcpy(d,original,sizeof original);d[3]=(d[3]&~255u)|0x62;d[6]=0x02000000|10240*8;d[7]=rgba16Slice;
  memcpy(bo,saved,sizeof bo);bo[2].bytes=rgba16Bytes;CHECK(plan.build(bo,3,raw.data(),q));
  d[6]=0x02000000|1024*8;memcpy(bo,saved,sizeof bo);CHECK(!plan.build(bo,3,raw.data(),q));
  d[6]=0x02000000|10240*8;d[7]=rgba16Slice-1;memcpy(bo,saved,sizeof bo);bo[2].bytes=rgba16Bytes;CHECK(!plan.build(bo,3,raw.data(),q));
  // Replay the page-aligned 256x192 descriptor with the BO rebased.
  const uint32_t hardwareView[16]={start+0x20000,0x00120000,0x00600100,0x00358c62,
                                    3,0x80000000,0x03004000,0x60,0,0,0,0,0,0,0,0};
  memcpy(d,hardwareView,sizeof hardwareView);memcpy(bo,saved,sizeof bo);
  CHECK(plan.build(bo,3,raw.data(),q)&&plan.tiled_textures==1);
  CHECK(plan.mutable_rgba16_textures==1);
  d[5]=0;
  CHECK(plan.build(bo,3,raw.data(),q)&&plan.mutable_rgba16_textures==0);
  d[5]=hardwareView[5];
  // A subview still needs its entire 0x60-page slice in a single BO.
  d[0]+=0x800;
  memcpy(bo,saved,sizeof bo);
  bo[2].bytes=4096+(uint64_t(d[7])<<12);
  CHECK(plan.build(bo,3,raw.data(),q)&&plan.tiled_textures==1);
  bo[2].bytes-=4096;
  CHECK(!plan.build(bo,3,raw.data(),q)&&plan.code()==2);
  CHECK(plan.mutable_rgba16_textures==0);
  d[0]+=32;memcpy(bo,saved,sizeof bo);CHECK(!plan.build(bo,3,raw.data(),q));
  memcpy(d,hardwareView,sizeof hardwareView);d[5]=0x40000000;memcpy(bo,saved,sizeof bo);
  CHECK(!plan.build(bo,3,raw.data(),q));
  memcpy(d,hardwareView,sizeof hardwareView);d[4]=0;d[5]=0x80000000;memcpy(bo,saved,sizeof bo);
  CHECK(!plan.build(bo,3,raw.data(),q));
 }
 puts("PASS: A8xx TILE6_3 RGBA8/RGBA16Float, aligned mutable descriptor and 0x800 subview, complete BO extent, permissions, flags and relocation in both geometries");
}

static void stream_extent_tests(){
 for(unsigned wide=0;wide<2;++wide){
  const uint32_t start=wide?Ace6WideClientStart:0x800000;
  std::vector<unsigned char> raw(wide?Ace6FullMirrorBytes:0x400000);
  auto *v=reinterpret_cast<uint32_t *>(raw.data());uint32_t nop=0,ib=0;
  CHECK(AdrenoPM4Type7(0x10,0,&nop)==AdrenoPM4Success);
  for(unsigned n=0;n<0x400000/4;++n)v[n]=nop;
  Ace6RuntimeBo bo{1,start,0x400000,1,0};
  NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={1,start,80*1024};
  Ace6RuntimeSubmissionPlan plan;if(wide)CHECK(plan.configureWide());
  CHECK(plan.build(&bo,1,raw.data(),q));
  q.buffers[0].bytes=0xfffffu*4u;CHECK(plan.build(&bo,1,raw.data(),q));
  q.buffers[0].bytes=0x400000;CHECK(!plan.build(&bo,1,raw.data(),q));
  q.buffers[0].bytes=0;CHECK(!plan.build(&bo,1,raw.data(),q));
  q.buffers[0].bytes=80*1024;q.buffers[0].handle=2;CHECK(!plan.build(&bo,1,raw.data(),q));
  q.buffers[0].handle=1;q.buffers[0].iova=start+0x3f0000;CHECK(!plan.build(&bo,1,raw.data(),q));
  CHECK(AdrenoPM4Type7(0x3f,3,&ib)==AdrenoPM4Success);
  v[0]=ib;v[1]=start+0x10000;v[2]=0;v[3]=80*1024/4;
  Ace6RuntimeBo nested[]={{1,start,16384,1,0},{2,start+0x10000,0x20000,1,0}};
  q.buffers[0]={1,start,16};
  CHECK(plan.build(nested,2,raw.data(),q));plan.apply(raw.data());
  CHECK(v[1]==plan.privateStart()+0x10000);
 }
 puts("PASS: 80 KiB root and child streams, hardware 20-bit maximum, oversized/empty/unowned/handle-mismatch controls, original BO bounds and private relocation in both geometries; no GPU execution");
}

static void owner_miss_tests(){
 const uint32_t base=Ace6RuntimeSubmissionPlan::UserStart;
 std::vector<unsigned char> raw(0x400000);auto *v=reinterpret_cast<uint32_t *>(raw.data());uint32_t header=0;
 CHECK(AdrenoPM4Type7(0x3d,5,&header)==AdrenoPM4Success);
 const Ace6RuntimeBo original[]={{1,base,0x4000,1,0},{2,base+0x10000,0x4000,3,0}};
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={1,base,24};Ace6RuntimeSubmissionPlan plan;
 const auto run=[&](uint64_t target,Ace6RuntimeOwnerMissKind kind){
  memset(raw.data(),0,raw.size());v[0]=header;v[1]=uint32_t(target);v[2]=uint32_t(target>>32);v[3]=0x12345678;v[4]=0;v[5]=0xfedcba98;
  Ace6RuntimeBo bos[2];memcpy(bos,original,sizeof bos);CHECK(!plan.build(bos,2,raw.data(),request)&&plan.code()==2);
  const auto &miss=plan.ownerMiss();CHECK(miss.kind==kind&&miss.va==target&&miss.bytes==12);
  CHECK(miss.previous_index==0&&miss.next_index==1&&miss.previous.handle==1&&miss.next.handle==2);
  CHECK(miss.previous.iova==base&&miss.next.iova==base+0x10000&&miss.previous.bytes==0x4000&&miss.next.bytes==0x4000);
 };
 run(base+0x8000,Ace6RuntimeOwnerMissGap);
 run(base+0x3ffc,Ace6RuntimeOwnerMissCrossesTail);
 puts("PASS: owner-miss diagnostics distinguish an address gap from a request crossing a BO tail; adjacent handles, IOVA ranges and request extent are retained");
}
