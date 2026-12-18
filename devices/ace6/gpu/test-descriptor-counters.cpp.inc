#include "RuntimeSubmissionPlan.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(v) do{if(!(v)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#v);std::exit(1);}}while(0)
int main(){
 std::vector<unsigned char> raw(0x400000);auto *v=reinterpret_cast<uint32_t *>(raw.data());
 const Ace6RuntimeBo original[]={{1,0x800000,16384,1,0},{2,0x810000,16384,1,0}};Ace6RuntimeBo bo[2];
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={1,0x800000,28};
 uint32_t h=0;CHECK(AdrenoPM4Type4(0xab0a,2,&h)==AdrenoPM4Success);v[0]=h;v[1]=0x810003;v[2]=0;
 CHECK(AdrenoPM4Type7(0x32,3,&h)==AdrenoPM4Success);v[3]=h;v[4]=0x924000;v[5]=0x810000;v[6]=0;
 auto *descriptor=v+0x10000/4;const uint32_t fields[16]={0,0x120000,64|(64<<15),0x358c30,2,0,384,0,0,0,0,0,0,0,0,0};std::memcpy(descriptor,fields,sizeof(fields));
 /* Command words immediately follow this referenced descriptor in the same BO. */
 descriptor[16]=h;descriptor[17]=0x924000;descriptor[18]=0x810000;descriptor[19]=0;descriptor[32]=0xdeadbeef;
 Ace6RuntimeSubmissionPlan plan;std::memcpy(bo,original,sizeof(bo));CHECK(plan.build(bo,2,raw.data(),request));
 CHECK(plan.descriptorTables()==1&&plan.indirect_tables==1&&plan.gmem_textures==1&&plan.texture_descriptors==1&&plan.typed_descriptors==0);
 std::puts("PASS: indirect-only FS load validates GMEM and freezes its descriptor; bindless base alone has typed-descriptors=0; neighboring command bytes are not descriptor records");
 /* A bindless typed prefetch is the only operation counted by typed_descriptors. */
 v[7]=h;v[8]=(1u<<22)|(1u<<16)|(4u<<18)|(1u<<14);v[9]=v[10]=0;request.buffers[0].bytes=44;
 std::memcpy(bo,original,sizeof(bo));CHECK(plan.build(bo,2,raw.data(),request));
 CHECK(plan.indirect_tables==1&&plan.gmem_textures==2&&plan.texture_descriptors==2&&plan.typed_descriptors==1);
 descriptor[4]=6;std::memcpy(bo,original,sizeof(bo));CHECK(!plan.build(bo,2,raw.data(),request));descriptor[4]=2;
 descriptor[0]=Ace6RuntimeGmemBytes;std::memcpy(bo,original,sizeof(bo));CHECK(!plan.build(bo,2,raw.data(),request));descriptor[0]=0;
 v[9]=0x1000;std::memcpy(bo,original,sizeof(bo));CHECK(!plan.build(bo,2,raw.data(),request));
 std::puts("PASS: explicit bindless prefetch increments its counter; unsupported GMEM flags, out-of-range GMEM and invalid prefetch extent still refused; no GPU execution");
}
