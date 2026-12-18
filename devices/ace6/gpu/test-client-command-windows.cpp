// SPDX-License-Identifier: MIT
#include "RuntimeSubmissionPlan.h"
#include <cassert>
#include <memory>
#include <vector>
#include <cstring>
struct Client {
 std::unique_ptr<Ace6RuntimeSubmissionPlan> plan{new Ace6RuntimeSubmissionPlan};
 std::vector<uint32_t> bytes=std::vector<uint32_t>(0x400000/4);
 Ace6RuntimeBo bos[2]{};
 NativeAdrenoAbiSubmit request{};
 Client(uint32_t user,uint32_t private_start){
  assert(plan->configureWindow(user,0x400000,private_start));
  bos[0]={1,user,16384,1,0};bos[1]={2,user+16384,16384,3,0};
  uint32_t header=0;assert(AdrenoPM4Type7(0x3d,3,&header)==AdrenoPM4Success);
  bytes[0]=header;bytes[1]=user+16384;bytes[2]=0;bytes[3]=0x12345678;
  request.buffer_count=1;request.buffers[0]={1,user,16};
 }
 bool build(){return plan->build(bos,2,bytes.data(),request);}
};
int main(){
 Client a(0x10000000,0x30000000),b(0x18000000,0x38000000);
 assert(a.build()&&b.build()); // Same per-client BO handles are independent.
 auto aa=a.bytes,bb=b.bytes;a.plan->apply(aa.data());b.plan->apply(bb.data());
 assert(a.plan->roots[0]==0x30000000&&b.plan->roots[0]==0x38000000);
 assert(aa[1]==0x10004000&&bb[1]==0x18004000); // Data stays in its owner's window.
 assert(!a.plan->configureWindow(0x20000000,0x400000,0x40000000));
 const auto old=b.bytes;b.bytes[1]=0x10004000;assert(!b.build());b.bytes=old;assert(b.build());
 b.request.buffers[0].iova=0x10000000;assert(!b.build());b.request.buffers[0].iova=0x18000000;
 b.bos[1].iova=0x10004000;assert(!b.build());b.bos[1].iova=0x18004000;assert(b.build());
 auto p=std::make_unique<Ace6RuntimeSubmissionPlan>();
 for(const auto &bad:std::vector<std::vector<uint32_t>>{
  {0x10000000,0,0x30000000},{0x10001000,0x400000,0x30000000},
  {0x10000000,0x401000,0x30000000},{0x10000000,0x400000,0x30001000},
  {0x8000000,0x400000,0x30000000},{0x10000000,0x400000,0x10000000},
  {0x10000000,0x400000,0x10200000},{0x30000000,0x400000,0x10000000},
  {0x10000000,0x400000,0x7fc04000},{0xffffc000,0x400000,0xffffc000},
  {0x10000000,0xffffffff,0x30000000}})
  assert(!p->configureWindow(bad[0],bad[1],bad[2]));
 assert(p->configureWindow(0x10000000,0x400000,0x7fc00000)); // Exact aperture end.
 assert(p->configureWide()&&p->userStart()==Ace6WideClientStart&&p->userBytes()==Ace6FullMirrorBytes&&p->privateStart()==Ace6WidePrivateStart);
}
