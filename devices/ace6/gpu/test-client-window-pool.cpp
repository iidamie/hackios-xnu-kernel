// SPDX-License-Identifier: MIT
#include "ClientCommandWindowPool.h"
#include "RuntimeSubmissionPlan.h"
#include <cassert>
#include <memory>
#include <vector>
using Pool=Ace6ClientCommandWindowPool;
static void command_test(Pool &pool,Pool::Lease lease,const void *owner,uint32_t foreign){
 Ace6ClientCommandWindow w{};assert(pool.describe(lease,owner,&w));
 auto plan=std::make_unique<Ace6RuntimeSubmissionPlan>();
 assert(plan->configureWindow(w.user_start,w.bytes,w.private_start));
 std::vector<uint32_t> bytes(w.bytes/4);
 Ace6RuntimeBo bos[]={{1,w.user_start,16384,1,0},{2,w.user_start+16384,16384,3,0}};
 uint32_t h=0;assert(AdrenoPM4Type7(0x3d,3,&h)==AdrenoPM4Success);
 bytes[0]=h;bytes[1]=w.user_start+16384;bytes[3]=0xabcdef01;
 NativeAdrenoAbiSubmit req{};req.buffer_count=1;req.buffers[0]={1,w.user_start,16};
 assert(plan->build(bos,2,bytes.data(),req));assert(plan->roots[0]==w.private_start);
 auto copy=bytes;plan->apply(copy.data());assert(copy[1]==bytes[1]&&copy[3]==bytes[3]);
 bytes[1]=foreign;assert(!plan->build(bos,2,bytes.data(),req));
}
static void check_disjoint(Pool &p,const Pool::Lease *leases,const int *owners,unsigned count){
 for(unsigned i=0;i<count;++i){Ace6ClientCommandWindow a{};assert(p.describe(leases[i],owners+i,&a));
  assert(Ace6ClientCommandWindowValid(a));
  for(unsigned j=0;j<i;++j){Ace6ClientCommandWindow b{};assert(p.describe(leases[j],owners+j,&b));
   assert(uint64_t(a.private_start)+a.bytes<=b.user_start||uint64_t(b.private_start)+b.bytes<=a.user_start);
  }
 }
}
int main(){
 Pool::Slot storage[8]{};Pool pool;int owners[10]{};Pool::Lease leases[8]{};
 assert(!pool.configure(nullptr,8,0x10000000,0x14000000));
 assert(!pool.configure(storage,8,0x10001000,0x14000000));
 assert(pool.configure(storage,8,0x10000000,0x14000000)&&pool.canReturn());
 assert(!pool.configure(storage,8,0x10000000,0x14000000));
 for(unsigned i=0;i<8;++i)assert(pool.acquire(owners+i,0x400000,leases+i));
 int clients[2]{};
 assert(!pool.claimClient(leases[0],owners,nullptr));
 assert(!pool.claimClient(leases[0],owners+1,clients));
 assert(pool.claimClient(leases[0],owners,clients));
 assert(!pool.claimClient(leases[0],owners,clients+1));
 assert(!pool.unclaimAfterUnmap(leases[0],owners,clients+1,true,true));
 assert(!pool.unclaimAfterUnmap(leases[0],owners,clients,false,true));
 assert(!pool.unclaimAfterUnmap(leases[0],owners,clients,true,false));
 assert(pool.live()==8&&!pool.canReturn());check_disjoint(pool,leases,owners,8);
 Pool::Lease sentinel{nullptr,123};assert(!pool.acquire(owners+8,0x400000,&sentinel)&&sentinel.token==123);
 command_test(pool,leases[0],owners,0x10804000);
 command_test(pool,leases[1],owners+1,0x10004000);
 assert(pool.beginUse(leases[0],owners,1)&&pool.beginUse(leases[1],owners+1,1));
 assert(!pool.beginUse(leases[0],owners,2));
 assert(!pool.completeAfterIdle(leases[0],owners+1,1,true));
 assert(!pool.completeAfterIdle(leases[0],owners,2,true));
 assert(!pool.completeAfterIdle(leases[0],owners,1,false));
 assert(pool.closeAdmission(leases[0],owners));
 assert(!pool.beginUse(leases[0],owners,2));
 assert(!pool.releaseAfterUnmap(leases[0],owners,true,true));
 assert(pool.completeAfterIdle(leases[0],owners,1,true));
 assert(!pool.releaseAfterUnmap(leases[0],owners,true,true));
 assert(pool.unclaimAfterUnmap(leases[0],owners,clients,true,true));
 assert(!pool.completeAfterIdle(leases[0],owners,1,true));
 assert(!pool.releaseAfterUnmap(leases[0],owners,false,true));
 assert(!pool.releaseAfterUnmap(leases[0],owners,true,false));
 Ace6ClientCommandWindow original{};assert(pool.describe(leases[0],owners,&original));
 assert(pool.releaseAfterUnmap(leases[0],owners,true,true));
 Pool::Lease replacement{};assert(pool.acquire(owners+8,0x400000,&replacement));
 Ace6ClientCommandWindow reused{};assert(pool.describe(replacement,owners+8,&reused));
 assert(reused.user_start==original.user_start&&replacement.token!=leases[0].token);
 assert(!pool.releaseAfterUnmap(leases[0],owners,true,true));
 assert(!pool.completeAfterIdle(leases[0],owners,1,true));
 assert(!pool.describe(replacement,owners,&reused)); // Right token, wrong task.
 // The other client is still live and cannot replay an already-completed job.
 assert(pool.completeAfterIdle(leases[1],owners+1,1,true));
 assert(!pool.beginUse(leases[1],owners+1,1)&&pool.beginUse(leases[1],owners+1,2));
 assert(pool.completeAfterIdle(leases[1],owners+1,2,true));
 Pool other;Pool::Slot other_storage[1]{};
 assert(other.configure(other_storage,1,0x10000000,0x10800000));
 Pool::Lease other_lease{};assert(other.acquire(owners,0x400000,&other_lease));
 assert(other_lease.token==leases[0].token);
 assert(!other.closeAdmission(leases[0],owners)); // Identical number, different pool.
 assert(other.closeAdmission(other_lease,owners)&&other.releaseAfterUnmap(other_lease,owners,true,true)&&other.canReturn());
 assert(!other.acquire(owners,0x80000000,&other_lease)&&other.canReturn()); // Aligned size, 64-bit paired-span overflow control.
 for(unsigned i=1;i<8;++i)assert(pool.closeAdmission(leases[i],owners+i)&&pool.releaseAfterUnmap(leases[i],owners+i,true,true));
 assert(pool.closeAdmission(replacement,owners+8)&&pool.releaseAfterUnmap(replacement,owners+8,true,true)&&pool.canReturn());
 uint64_t last=replacement.token;
 for(unsigned round=0;round<1000;++round){
  Pool::Lease lease{};assert(pool.acquire(owners,16384*(1+round%63),&lease)&&lease.token>last);
  assert(!pool.closeAdmission({&pool,last},owners));last=lease.token;
  assert(pool.beginUse(lease,owners,1)&&pool.closeAdmission(lease,owners));
  assert(pool.completeAfterIdle(lease,owners,1,true)&&pool.releaseAfterUnmap(lease,owners,true,true)&&pool.canReturn());
 }
 Pool minimum;Pool::Slot minimum_slot[1]{};Pool::Lease minimum_lease{};
 assert(!minimum.configure(minimum_slot,1,0x10000000,0xffffc000));
 assert(minimum.configure(minimum_slot,1,0x10000000,0x10008000));
 assert(!minimum.acquire(owners,32768,&minimum_lease));
 assert(minimum.acquire(owners,16384,&minimum_lease));
 assert(minimum.closeAdmission(minimum_lease,owners)&&minimum.releaseAfterUnmap(minimum_lease,owners,true,true)&&minimum.canReturn());
 Pool retained;Pool::Slot slots[2]{};Pool::Lease bad{},good{};
 assert(retained.configure(slots,2,0x10000000,0x11000000));
 assert(retained.acquire(owners,0x400000,&bad)&&retained.acquire(owners+1,0x400000,&good));
 assert(retained.beginUse(bad,owners,7)&&retained.quarantine(bad,owners));
 assert(!retained.completeAfterIdle(bad,owners,7,true)&&!retained.closeAdmission(bad,owners)&&!retained.releaseAfterUnmap(bad,owners,true,true));
 assert(retained.beginUse(good,owners+1,4)&&retained.completeAfterIdle(good,owners+1,4,true));
 assert(retained.closeAdmission(good,owners+1)&&retained.releaseAfterUnmap(good,owners+1,true,true));
 Pool::Lease more{};assert(retained.acquire(owners+2,0x400000,&more));
 Ace6ClientCommandWindow held{},fresh{};assert(retained.describe(bad,owners,&held)&&retained.describe(more,owners+2,&fresh));
 assert(fresh.user_start!=held.user_start&&!retained.canReturn());
 // Invalid requests and supplied storage must not consume an allocation.
 Pool invalid;Pool::Slot dirty[1]{};dirty[0].job=1;
 assert(!invalid.configure(dirty,1,0x10000000,0x10800000));
 assert(!retained.acquire(nullptr,0x400000,&more)&&!retained.acquire(owners,4096,&more));
 assert(!retained.acquire(owners,0xfffffffc,&more));
}
