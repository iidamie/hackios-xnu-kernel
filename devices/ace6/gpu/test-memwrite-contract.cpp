/* Actual pinned ring and selected unchanged self-test packet builder. */
#include "MemWriteContract.h"
#include "NativeAdrenoRing.h"
#include <cassert>
#include <cstdio>
#include <cstring>
class A830SelfTest {public:static size_t memWriteWords(uint64_t,uint32_t,uint32_t *,size_t);};
alignas(16384) static uint32_t ring_words[8192],memptrs[1024];
static struct {
 Ace6MemWriteLease lease;unsigned op,fail,effective,drops,planned_drops,mode,physical_writes,barriers;
 uint32_t scratch,rptr;uint64_t us;
} m;
static bool fault(){return ++m.op==m.fail;}
static void consume(uint32_t value){
 if(value<23){m.rptr=value;memptrs[0]=value;return;}
 if(m.drops||m.mode==1)return;
 m.scratch=Ace6MemWriteValue;m.rptr=value;memptrs[0]=value;memptrs[1]=m.mode==2?2:1;
 if(m.mode==3)m.scratch^=1;if(m.mode==4)memptrs[0]=22;
}
static int write(void *,uint32_t reg,uint32_t value){
 assert(reg==A8XX_CP_RB_WPTR);
 if(m.lease.phase==0){assert(value==10||value==12);consume(value);return 0;}
 if(Ace6MemWriteKick(&m.lease,ring_words,8192,value))return -1;
 const bool failed=fault();if(!failed||m.effective){m.physical_writes++;consume(value);}
 return Ace6MemWriteKickResult(&m.lease,failed?-1:0);
}
static int read(void *,uint32_t,uint32_t *){assert(false);return -1;}
static int barrier(void *){
 if(!m.lease.phase)return 0;m.barriers++;
 if(fault())return Ace6MemWriteBad(&m.lease,7);
 if(m.mode==5)ring_words[12]^=1;return 0;
}
static int fenceStatus(void *,int clear,uint32_t *v){
 assert(!clear);if(!m.lease.phase){*v=0;return 0;}if(fault())return Ace6MemWriteBad(&m.lease,8);
 *v=m.drops?1:0;if(m.drops)m.drops--;return 0;
}
static void delay(void *,uint32_t us){m.us+=us;}
static uint64_t now(void *){return m.us;}
static int idle(void *){m.us+=1000;return 0;}
static const NativeAdrenoRingIo io={nullptr,write,read,barrier,nullptr,fenceStatus,delay};
static const NativeAdrenoRingCache cache={};
static const NativeAdrenoRingClock clockOps={nullptr,now,idle};
static int run(){
 NativeAdrenoRing ring;assert(!ring.attach(&io,&cache,ring_words,sizeof ring_words,A830_GPU_VA_RING,memptrs,sizeof memptrs,A830_GPU_VA_MEMPTRS));
 uint32_t expected[23]={},target=0;assert(!Ace6MemWriteExpected(expected));
 assert(!ring.submitRaw(expected,10,&target)&&target==10);
 assert(!ring.submitRaw(expected+10,2,&target)&&target==12);
 // Prefix fence-status callbacks do not belong to the tested transaction.
 m.op=0;m.drops=m.planned_drops;assert(!Ace6MemWriteBegin(&m.lease,1,1,1));uint32_t words[4]={};
 assert(A830SelfTest::memWriteWords(A830_GPU_VA_SCRATCH,Ace6MemWriteValue,words,4)==4);
 uint32_t seq=0;const int submit=ring.submit(words,4,&seq);
 if(Ace6MemWriteSubmitted(&m.lease,submit,seq,ring.submissions(),ring.writeIndex()))return -1;
 uint32_t observed=0;const auto waited=ring.wait(seq,&clockOps,100000,&observed);
 if(Ace6MemWriteCompleted(&m.lease,waited==NativeAdrenoRingFenceComplete,ring.completedFence(),observed,m.rptr,memptrs[0],memptrs[2],m.scratch)){
  if(waited!=NativeAdrenoRingFenceComplete)assert(ring.detach());return -1;
 }
 assert(!Ace6MemWriteCanReturn(&m.lease));
 assert(!Ace6MemWriteStopped(&m.lease,1,1,1,3,3,1));
 assert(!ring.detach());return Ace6MemWriteRetired(&m.lease,1,1,1);
}
int main(){
 m={};assert(!run()&&m.lease.phase==4&&Ace6MemWriteCanReturn(&m.lease)&&m.physical_writes==1);const unsigned operations=m.op;unsigned faults=0;
 for(unsigned effective=0;effective<2;++effective)for(unsigned n=1;n<=operations;++n){
  m={};m.fail=n;m.effective=effective;assert(run()&&m.lease.phase==5&&!Ace6MemWriteCanReturn(&m.lease));faults++;
 }
 for(unsigned mode=1;mode<=5;++mode){m={};m.mode=mode;assert(run()&&m.lease.phase==5&&!Ace6MemWriteCanReturn(&m.lease));}
 for(unsigned drops:{1u,199u}){m={};m.planned_drops=drops;assert(!run()&&m.lease.kicks==drops+1);}
 m={};m.planned_drops=200;assert(run()&&m.lease.phase==5&&!Ace6MemWriteCanReturn(&m.lease));
 unsigned count=0;for(unsigned n=0;n<0x38000;++n)count+=Ace6MemWriteMutableByte(n);assert(count==16);
 uint32_t expected[23]={};assert(!Ace6MemWriteExpected(expected));
 memcpy(ring_words,expected,sizeof expected);memset(ring_words+23,0,sizeof ring_words-sizeof expected);
 for(unsigned off:{0u,12u,13u,16u,20u,22u,23u,8191u}){
  ring_words[off]^=1;Ace6MemWriteLease s={};assert(!Ace6MemWriteBegin(&s,1,1,1)&&Ace6MemWriteKick(&s,ring_words,8192,23)&&s.phase==5);ring_words[off]^=1;
 }
 for(unsigned which=0;which<3;++which){Ace6MemWriteLease s={};assert(Ace6MemWriteBegin(&s,which!=0,which!=1,which!=2)&&Ace6MemWriteCanReturn(&s));}
 for(unsigned which=0;which<3;++which){Ace6MemWriteLease s={};s.phase=3;s.stopped=1;assert(Ace6MemWriteRetired(&s,which!=0,which!=1,which!=2)&&s.phase==5);}
 printf("PASS: pinned memWriteWords and actual NativeAdrenoRing submit/poll/detach; exact 23-word ring, fence 1 and scratch 0x08750830; %u uncertain I/O faults retain, five timeout/future-fence/readback/packet faults, eight packet/padding mutations and readiness/retirement gates; 16 mutable bytes; no hardware\n",faults);return 0;
}
