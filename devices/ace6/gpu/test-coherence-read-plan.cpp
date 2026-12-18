#include "CoherenceReadPlan.h"
#include "CpBufferLayout.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
class A830SelfTest {public:static size_t copyWords(const uint64_t *,const uint64_t *,size_t,bool,uint32_t *,size_t);};
static uint64_t leaf(const uint64_t *t,uint64_t root,uint64_t at){
 uint64_t p=root;for(unsigned level=0;level<3;++level){assert(p>=root&&p-root<32768&&!(p&4095));uint64_t v=t[(p-root)/8+((at>>(30-9*level))&511)];
  if(!(v&1))return 0;if(level==2)return v;assert((v&3)==3);p=v&UINT64_C(0x0000fffffffff000);}return 0;
}
int main(){
 for(unsigned which:{0u,1u}){
  uint64_t src[64]={},dst[64]={};unsigned count=which?64:16;
  for(unsigned n=0;n<count;++n){src[n]=(which?0x404000:0x400000)+(which?64:4)*n;dst[n]=(which?0x302200:0x302100)+4*n;}
  uint32_t a[400]={},b[400]={};int words=Ace6CoherenceCopy(which,a,400);
  assert(words==(int)A830SelfTest::copyWords(src,dst,count,which!=0,b,400)&&!memcmp(a,b,words*4));
  memset(a,0xa5,sizeof a);assert(Ace6CoherenceCopy(which,a,words-1)&&a[0]==0xa5a5a5a5);
 }
 alignas(16384) uint64_t tables[4096]={};ArmSmmu4KRange ranges[8]={};
 for(unsigned n=0;n<6;++n){auto &x=Ace6CpRanges[n];ranges[n]={x.iova,0x940100000ull+x.offset,x.bytes,x.permissions,0,2};}
 ranges[6]=Ace6CoherenceRange(0,0x941000000ull);ranges[7]=Ace6CoherenceRange(1,0x941004000ull);
 ArmSmmu4KConfig cfg={39,36,0x940000000ull,64};ArmSmmu4KResult result={};
 assert(!ArmSmmu4KBuild(&cfg,ranges,8,tables,8,&result)&&result.table_pages==5&&result.leaf_pages==48);
 assert(((leaf(tables,cfg.table_physical,0x400000)>>2)&7)==0&&((leaf(tables,cfg.table_physical,0x400000)>>8)&3)==2);
 assert(((leaf(tables,cfg.table_physical,0x404000)>>2)&7)==1&&((leaf(tables,cfg.table_physical,0x404000)>>8)&3)==3);
 for(unsigned at:{0x400000u,0x404000u}){const auto pte=leaf(tables,cfg.table_physical,at);assert((pte&0x80)&&!(pte&0x40)&&(pte&(UINT64_C(3)<<53))==(UINT64_C(3)<<53));}
 for(unsigned n:{0x401000u,0x402000u,0x403000u,0x405000u,0x406000u,0x407000u})assert(!leaf(tables,cfg.table_physical,n));
 ranges[6]=ranges[7];
 assert(!ArmSmmu4KBuild(&cfg,ranges,7,tables,8,&result)&&result.table_pages==5&&result.leaf_pages==47);
 assert(!leaf(tables,cfg.table_physical,0x400000)&&leaf(tables,cfg.table_physical,0x404000));
 // A future live V4 test starts here, with an existing third L3 table and
 // zero V4 leaf. This inactive build alone does not test walker visibility.
 assert(Ace6CoherenceAllocationPair(0x941000000ull,0x941004000ull,36)&&!Ace6CoherenceAllocationPair(0x941000000ull,0x941000000ull,36)&&!Ace6CoherenceAllocationPair(0x941000001ull,0x941004000ull,36));
 uint32_t out[64]={};Ace6CoherenceReadLease s={};assert(!Ace6CoherenceReadBegin(&s,1,1,1));
 for(unsigned n=0;n<16;++n)out[n]=Ace6CoherenceV4Pattern(n);
 assert(!Ace6CoherenceV4Observed(&s,out,2,127,1,0));
 for(unsigned r=0;r<8;++r){for(unsigned n=0;n<64;++n)out[n]=Ace6CoherenceV9Pattern(r,n,0);assert(!Ace6CoherenceV9Observed(&s,r,out,3+r,127+394*(r+1),1,0));}
 assert(s.phase==3&&s.rounds==8&&s.v9_checked==512&&!Ace6CoherenceReadRetired(&s,1,1,1,1)&&s.phase==4);
 for(unsigned f=0;f<5;++f){s={};assert(!Ace6CoherenceReadBegin(&s,1,1,1));for(unsigned n=0;n<16;++n)out[n]=Ace6CoherenceV4Pattern(n);
  if(f==0)out[0]^=1;assert(Ace6CoherenceV4Observed(&s,out,f==1?1:2,f==2?126:127,f!=3,f==4)&&s.phase==5);}
 for(unsigned round=0;round<8;++round)for(unsigned fault=0;fault<5;++fault){
  s={};assert(!Ace6CoherenceReadBegin(&s,1,1,1));for(unsigned n=0;n<16;++n)out[n]=Ace6CoherenceV4Pattern(n);assert(!Ace6CoherenceV4Observed(&s,out,2,127,1,0));
  for(unsigned r=0;r<=round;++r){for(unsigned n=0;n<64;++n)out[n]=Ace6CoherenceV9Pattern(r,n,0);
   if(r==round&&fault==0)out[0]^=1;
   const int rc=Ace6CoherenceV9Observed(&s,r,out,3+r+(r==round&&fault==1),127+394*(r+1)+(r==round&&fault==2),!(r==round&&fault==3),r==round&&fault==4);
   if(r==round)assert(rc&&s.phase==5);else assert(!rc);
  }
 }
 puts("PASS: unchanged pinned copyWords matches fixed V4/V9a packets; actual native4K eight-range tables, 5 pages/48 leaves, NC/outer and WB/inner read-only profiles, six unmapped guards; 8 rounds/512 checks, five V4 and 40 V9a timeout/cache-clean/sequence/readback faults; model only, no coherence capability granted");return 0;
}
