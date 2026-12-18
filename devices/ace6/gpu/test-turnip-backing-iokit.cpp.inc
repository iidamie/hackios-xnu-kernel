static void backing_round(unsigned kind){
 auto info=Ace6DiagnosticDeviceInfo();Ace6TurnipSubmitCapture capture;CHECK(capture.enableBacking());
 PublishedPeer p;p.facts=&info;p.capture=&capture;p.start();auto *client=openClient();
 NativeAdrenoAbiBoAllocReply bo[4]{};const unsigned count=kind==2?1:4;
 const unsigned bytes=kind==2?266240:65536;
 for(unsigned n=0;n<count;++n){NativeAdrenoAbiBoAlloc a{bytes,12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));
  auto *data=static_cast<unsigned char *>(fixture.live.back()->getBytesNoCopy());
  for(unsigned j=0;j<bytes;++j)data[j]=(kind==1&&j>=64)?0:(unsigned char)(j*13+n);
  NativeAdrenoAbiBoMap m{bo[n].handle,0x800000+n*65536,3,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,out));}
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[0].handle,0x800004,8};NativeAdrenoAbiSubmitReply out{0xaabbccdd};
 const auto writes=p.p.adapter.report().writes32+p.p.adapter.report().writes64;
 const auto s=invoke(client,NativeAdrenoMethodSubmit,in,out);CHECK(out.fence==0xaabbccdd&&p.p.adapter.report().writes32+p.p.adapter.report().writes64==writes);
 if(kind==2){CHECK(s==kIOReturnNoResources&&capture.code==6&&!capture.valid&&!capture.backing_valid);}
 else {CHECK(s==kIOReturnUnsupported&&capture.valid&&capture.backing_valid&&capture.backing_bytes==262144&&capture.bo_count==4);
  uint64_t fnv=UINT64_C(0xcbf29ce484222325);
  for(unsigned n=0;n<4;++n){CHECK(capture.backing_offsets[n]==n*65536);for(unsigned j=0;j<65536;++j){const unsigned char want=(kind==1&&j>=64)?0:(unsigned char)(j*13+n);
   CHECK(capture.backing[n*65536+j]==want);fnv=(fnv^want)*UINT64_C(0x100000001b3);}}
  CHECK(fnv==capture.backing_fnv);if(kind==1){CHECK(capture.exportLogBytes()==600&&capture.zeroRunBytes(64)==65472);}else CHECK(capture.exportLogBytes()>Ace6TurnipSubmitCapture::MaxExportLog);CHECK(!memcmp(capture.words,capture.backing+4,8));
  static const char abc[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for(unsigned at=0;at<capture.backing_bytes;at+=64){char text[89]{};CHECK(capture.encodeChunk(at,text)&&strlen(text)==88&&text[86]=='='&&text[87]=='=');
   unsigned char decoded[66]{};unsigned index=0;
   for(unsigned j=0;j<88;j+=4){uint32_t v=0;for(unsigned k=0;k<4;++k){auto *p=strchr(abc,text[j+k]);CHECK(p||text[j+k]=='=');v=(v<<6)|(p?unsigned(p-abc):0);}
    decoded[index++]=(unsigned char)(v>>16);if(text[j+2]!='=')decoded[index++]=(unsigned char)(v>>8);if(text[j+3]!='=')decoded[index++]=(unsigned char)v;}
   CHECK(index==64&&!memcmp(decoded,capture.backing+at,64));}
  char text[89]{};CHECK(!capture.encodeChunk(1,text)&&!capture.encodeChunk(262144,text)&&!capture.enableBacking());
 }
 for(unsigned n=0;n<count;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}
 CHECK(!client->clientClose());client->release();p.stop();CHECK(!host_maps.load()&&!host_task_refs.load()&&host_objects.load()==1);
}
static void backing_mutation(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
 NativeAdrenoRing ring;NativeAdrenoSubmit submit;NativeAdrenoUserClient core;
 CHECK(!submit.attach(p.owner.vm(),&ring));CHECK(!core.open(2,p.owner.vm(),&submit,&ring,39,36,256));CHECK(!core.setScope(0,0x800000,0x800000));
 NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply b{};CHECK(!core.allocBo(&a,&b));
 NativeAdrenoAbiBoMap m{b.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!core.mapBo(&m,&mapped));
 auto *data=static_cast<unsigned char *>(core.memoryOf(b.handle)->mapping());
 Ace6CaptureMapping maps[256]{};maps[core.tokenOf(b.handle)-1]={b.handle,0x800000,4096};
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={b.handle,0x800000,4};Ace6TurnipSubmitCapture capture;CHECK(capture.enableBacking());
 CHECK(capture.observe(core,*p.owner.vm(),in,maps,[](void *v){++static_cast<unsigned char *>(v)[4095];},data)==kIOReturnBadArgument&&capture.code==7&&!capture.valid&&!capture.backing_valid);
 NativeAdrenoAbiBoFree free{b.handle};CHECK(!core.freeBo(&free));CHECK(!core.close());CHECK(!submit.detach());
 p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();
}
int main(){
 CHECK(!capture_base_tests());
 for(unsigned n:{0u,1u,2u,3u}){pid_t child=fork();CHECK(child>=0);if(!child){if(n==3)backing_mutation();else backing_round(n);std::fflush(stdout);_exit(0);}
  int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: complete 256 KiB multi-BO snapshots, all 4096 base64 chunks independently decoded, oversize refusal, non-IB byte mutation detection, no fence/MMIO and balanced teardown; old capture controls preserved; zero-run encoding and dense-data export-budget refusal");
}
