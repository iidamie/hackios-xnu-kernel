#include "ZapSession.h"
static Ace6ZapSession *session;
static struct {unsigned held,smcs,maps,unmaps,barriers,fail_call,mode;bool active,fail_map,fail_unmap,corrupt;uint64_t us;uint8_t region[4096];} z;
static int smc(void *,uint64_t r[8]){
 assert(z.held&&!session->canReturn()&&!session->prepareReturn());
 if(!session->authorize(r))return -1;z.smcs++;
 if(r[0]==SM8750_SCM_PAS_AUTH_AND_RESET){assert(z.active&&z.maps==1&&z.barriers==1);}
 if(r[0]==ACE6_ZAP_PAS_SHUTDOWN)assert(!z.active&&z.unmaps==1);
 if(z.smcs==z.fail_call){if(z.mode==1)return -1;r[0]=z.mode==2?0:(uint64_t)-1;r[1]=z.mode==2?1:0;}
 else{r[0]=0;r[1]=0;}
 session->observe(r);return 0;
}
static uint64_t now(void *){return z.us;}
static void sleep_us(void *,uint32_t us){z.us+=us;}
static void lock(void *){assert(!z.held);z.held=1;}
static void unlock(void *){assert(z.held);z.held=0;}
static IOReturn mapRegion(void *,uint64_t phys,uint64_t bytes,volatile uint8_t **p){
 assert(phys==0x9b09a000&&bytes==4096&&!z.active&&z.smcs==2);
 if(z.fail_map)return kIOReturnNoMemory;z.active=true;z.maps++;*p=z.region;memset(z.region,0xa5,sizeof z.region);return kIOReturnSuccess;
}
static int unmapRegion(void *){assert(z.active&&z.smcs>=3);if(z.fail_unmap)return -1;z.active=false;z.unmaps++;return 0;}
static void barrier(void *){assert(z.active);z.barriers++;if(z.corrupt)z.region[0]^=1;}
static const Sm8750ScmOps scmOps={nullptr,smc,now,sleep_us,lock,unlock,nullptr,nullptr};
static const Ace6ZapRegionOps regionOps={nullptr,mapRegion,unmapRegion,barrier};
static void fresh(){fixture={};attributes.clear();attr_calls=0;z={};}
int main(int argc,char **argv){
 assert(argc==2);const auto fw=zapFile(argv[1]);unsigned retained=0;
 {fresh();Ace6ZapSession s;session=&s;assert(s.canReturn());assert(!s.run(fw.data(),fw.size(),&scmOps,&regionOps,1));const auto *r=s.report();
  assert(r->phase==2&&r->step==10&&!r->code&&r->completed==15&&r->attempted==15&&!r->denied&&!r->region_active);
  assert(r->metadata_phase==3&&r->gate_stage==5&&r->gate_phase==0&&r->mapped==1&&r->unmapped==1&&r->loaded_bytes==948&&r->padding_checked==3148);
  assert(r->calls==4&&z.smcs==4&&!z.held&&s.canReturn()&&s.prepareReturn());assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,1)&&z.smcs==4);no_live();}
 for(unsigned n=1;n<=4;++n)for(unsigned mode=0;mode<3;++mode){
  fresh();Ace6ZapSession s;session=&s;z.fail_call=n;z.mode=mode;assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,1));
  const auto *r=s.report();assert(r->phase==4&&r->metadata_phase==4&&!s.canReturn()&&!s.prepareReturn()&&!fixture.live.empty());
  assert(z.smcs==n&&!z.held);if(n==3||n==4)assert(!z.active&&z.unmaps==1);
  unsigned calls=z.smcs;assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,1)&&z.smcs==calls);retained++;clearRetainedFixture();
 }
 for(unsigned n=0;n<3;++n){fresh();Ace6ZapSession s;session=&s;z.fail_map=n==0;z.fail_unmap=n==1;z.corrupt=n==2;
  assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,1)&&s.report()->phase==4&&!s.canReturn()&&!s.prepareReturn()&&!fixture.live.empty());retained++;clearRetainedFixture();}
 {fresh();Ace6ZapSession s;session=&s;auto bad=fw;bad.back()^=1;assert(s.run(bad.data(),bad.size(),&scmOps,&regionOps,1)&&s.canReturn()&&!z.smcs);no_live();}
 {fresh();Ace6ZapSession s;session=&s;assert(s.prepareReturn());assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,1)&&s.canReturn()&&!z.smcs&&!fixture.created);}
 {fresh();Ace6ZapSession s;session=&s;assert(s.run(fw.data(),fw.size(),&scmOps,&regionOps,0)&&s.canReturn()&&!fixture.created);}
 printf("PASS: combined actual native16 metadata, pinned MDT helpers, exact PAS gate and pinned SCM engine; four-call auth/shutdown success, region readback 948+3148, %u post-handoff failures permanently retain; failed AUTH unmaps region, no retry, return race and readiness/hash refusals; model only\n",retained);return 0;
}
