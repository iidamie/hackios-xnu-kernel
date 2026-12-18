#include "CpBacking.h"
extern "C" int ace6_test_cp_tables(uint64_t *,uint64_t,uint64_t);
int main(int argc,char **argv){
 assert(argc==3);const auto sqe=zapFile(argv[1]),aqe=zapFile(argv[2]);
 for(unsigned stage=0;stage<3;++stage){
  fixture={};attributes.clear();attr_calls=0;Ace6CpBacking b;assert(!b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size())&&b.check()&&!b.canReturn());
  assert(b.data().bytes()==0x38000&&b.tables().bytes()==16384&&b.data().writeCombined()&&!b.tables().writeCombined()&&attr_calls==14);
  assert(ace6_test_cp_tables(static_cast<uint64_t *>(b.tables().mapping()),b.tables().spans()[0].physical,b.data().spans()[0].physical));
  assert(b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size())==kIOReturnBusy);
  if(stage==0){assert(!b.cancel()&&b.canReturn());no_live();}
  else{assert(!b.publish()&&b.phase()==2&&b.cancel()&&b.finish(false,true)&&b.finish(true,false));
   if(stage==1){assert(!b.finish(true,true)&&b.canReturn());no_live();}
   else{assert(b.failedDevice()&&b.phase()==4&&!b.canReturn()&&b.finish(true,true));clearRetainedFixture();}
  }
 }
 for(unsigned which=0;which<4;++which){fixture={};attributes.clear();attr_calls=0;Ace6CpBacking b;
  if(which<2){auto s=sqe,a=aqe;if(which)a.back()^=1;else s.back()^=1;assert(b.prepare(s.data(),s.size(),a.data(),a.size())&&b.canReturn()&&!fixture.created);}
  else{assert(!b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size()));static_cast<uint8_t *>(b.data().mapping())[which==2?0x1c000:0x37000]^=1;assert(!b.check()&&b.cancel()&&!b.canReturn());clearRetainedFixture();}
 }
 for(unsigned fault=0;fault<5;++fault){
  fixture={};attributes.clear();attr_calls=0;Ace6CpBacking b;
  if(fault==0){fixture.allocation_fail=true;assert(b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size())&&b.canReturn());no_live();}
  else if(fault==1){fixture.contiguous_limit=16384;assert(b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size())&&b.canReturn());no_live();}
  else if(fault==2){fixture.cache_fail_call=3;assert(b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size())&&!b.canReturn());clearRetainedFixture();}
  else{
   assert(!b.prepare(sqe.data(),sqe.size(),aqe.data(),aqe.size()));
   if(fault==3){fixture.cache_fail_call=fixture.cache_calls+1;assert(b.publish()&&b.phase()==4&&!b.canReturn());}
   else{assert(!b.publish());fixture.complete_fail=true;assert(b.finish(true,true)&&b.phase()==4&&!b.canReturn());}
   clearRetainedFixture();
  }
 }
 puts("PASS: actual native16 CP backing, pinned SQE/AQE and unchanged stageMicrocode; six permission-separated GPU ranges, complete 0x38000 contents/padding check; actual native4K tables and 46 software walks, eight unmapped null/gap/GMEM guards; WC data/cacheable tables, publication pins, five allocation/cache/complete controls, cleanup gates and retained corruption/device failure; no MMIO/CP execution");return 0;
}
