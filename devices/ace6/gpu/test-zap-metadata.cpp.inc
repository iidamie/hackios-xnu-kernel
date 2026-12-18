#include "ZapMetadata.h"
#include <fstream>
#include <iterator>
#include <vector>
static std::vector<uint8_t> zapFile(const char *p){std::ifstream f(p,std::ios::binary);assert(f.good());return {(std::istreambuf_iterator<char>(f)),{}};}
/* Host-only simulated reboot: after proving permanent quarantine, reclaim
 * the fixture's descriptors and bookkeeping without calling driver release. */
static void clearRetainedFixture(){for(auto *d:std::vector<IOBufferMemoryDescriptor *>(fixture.live))d->release();for(void *p:std::vector<void *>(fixture.metadata))fixtureMetadataFree(p);fixture={};attributes.clear();attr_calls=0;}
int main(int argc,char **argv){
 assert(argc==2);const auto fw=zapFile(argv[1]);
 Sm8750SmcResult auth{},stop{};auth.fid=SM8750_SCM_PAS_AUTH_AND_RESET;stop.fid=SM8750_SCM_FID(0,Sm8750ScmSvcPil,6);
 for(unsigned action=0;action<3;++action){
  fixture={};attributes.clear();attr_calls=0;Ace6ZapMetadata m;assert(m.canReturn());
  assert(!m.prepare(fw.data(),fw.size())&&m.phase()==1&&m.backed()&&!m.canReturn());
  assert(m.physical()&&!(m.physical()&16383)&&attr_calls==1);
  assert(m.image()&&m.image()->metadata_bytes==4044);
  const uint8_t *p=m.preparedBytes();assert(p&&!memcmp(p,fw.data(),148)&&!memcmp(p+148,fw.data()+8192,3896));
  for(unsigned n=4044;n<16384;++n)assert(p[n]==0);
  assert(m.prepare(fw.data(),fw.size())==kIOReturnBusy);
  if(!action){assert(!m.cancel()&&m.canReturn());}
  else{assert(!m.sealForPas()&&!m.preparedBytes()&&!m.image()&&m.cancel()!=kIOReturnSuccess);
   assert(m.sealForPas()!=kIOReturnSuccess);
   if(action==1){assert(!m.releaseAfterPasShutdown(auth,stop)&&m.canReturn());}
   else{assert(m.failedPas()&&m.phase()==4&&m.backed()&&!m.canReturn());assert(m.releaseAfterPasShutdown(auth,stop)&&m.backed());clearRetainedFixture();continue;}
  }
  for(const auto &x:attributes)assert(!x.second);no_live();
 }
 for(unsigned bad=0;bad<8;++bad){
  fixture={};attributes.clear();attr_calls=0;Ace6ZapMetadata m;assert(!m.prepare(fw.data(),fw.size())&&!m.sealForPas());
  auto a=auth,s=stop;switch(bad){case 0:a.x0=-1;break;case 1:a.x1=1;break;case 2:a.status=Sm8750ScmTimeout;break;case 3:a.fid++;break;case 4:s.x0=-1;break;case 5:s.x1=1;break;case 6:s.status=Sm8750ScmWaitqError;break;case 7:s.fid++;break;}
  assert(m.releaseAfterPasShutdown(a,s)&&m.phase()==4&&m.backed()&&!m.canReturn());clearRetainedFixture();
 }
 for(unsigned fail=0;fail<4;++fail){
  fixture={};attributes.clear();attr_calls=0;Ace6ZapMetadata m;
  if(fail<2){auto bad=fw;if(!fail)bad.back()^=1;assert(m.prepare(bad.data(),bad.size()-(fail==1))&&m.canReturn()&&!m.backed());no_live();}
  else if(fail==2){fixture.cache_fail_call=1;assert(m.prepare(fw.data(),fw.size())&&m.canReturn()&&!m.backed());no_live();}
  else {assert(!m.prepare(fw.data(),fw.size()));fixture.complete_fail=true;assert(m.cancel()&&m.backed()&&!m.canReturn());clearRetainedFixture();}
 }
 fixture={};attributes.clear();attr_calls=0;{Ace6ZapMetadata m;fixture.cache_fail_call=2;assert(m.prepare(fw.data(),fw.size())&&m.backed()&&!m.canReturn());clearRetainedFixture();}
 puts("PASS: Ace6 pinned ZAP metadata on actual native16 backend; 4044 bytes and all 12340 padding bytes verified, WC before PAS, one full page pinned; cancellation and successful auth+shutdown release; failed/ambiguous PAS permanently retains; eight invalid auth/shutdown results; hash/length/cache/complete failures; no SMC or reserved-region write");return 0;
}
