/* SPDX-License-Identifier: MIT */
/* Private cold-VM diagnostic, never a renderer or GPU submission test. */
#include "NativeAdrenoABI.h"
#include "AdrenoPM4.h"
#include "A830Regs.h"
#include "FixedWriteContract.h"
#include <IOKit/IOKitLib.h>
#include <IOKit/IOReturn.h>
#include <CoreFoundation/CFNumber.h>
#include <mach/mach.h>
#include <spawn.h>
#include <sys/wait.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern char **environ;
static io_connect_t connection;
static bool fixed_nop_profile;
static bool fixed_write_profile;
static bool fixed_cross_profile;
static bool fixed_repeat_profile;
static int error(const char *stage,kern_return_t status){fprintf(stderr,"ACE6 NATIVE USERCLIENT FAILED stage=%s status=%08x\n",stage,(unsigned)status);return 1;}
static kern_return_t call(uint32_t selector,const void *in,size_t ni,void *out,size_t no){size_t bytes=no;const kern_return_t status=IOConnectCallStructMethod(connection,selector,in,ni,out,&bytes);return !status&&bytes!=no?kIOReturnBadArgument:status;}
static int open_connection(void){
 for(unsigned n=0;n<200;++n){io_service_t service=IOServiceGetMatchingService(0,IOServiceNameMatching("Ace6NativeVmDiagnostic"));
  if(service){CFTypeRef property=IORegistryEntryCreateCFProperty(service,CFSTR("Ace6FixedNop"),kCFAllocatorDefault,0);
   fixed_nop_profile=property&&CFGetTypeID(property)==CFBooleanGetTypeID()&&CFBooleanGetValue(static_cast<CFBooleanRef>(property));if(property)CFRelease(property);
   property=IORegistryEntryCreateCFProperty(service,CFSTR("Ace6FixedWrite"),kCFAllocatorDefault,0);
   fixed_write_profile=property&&CFGetTypeID(property)==CFBooleanGetTypeID()&&CFBooleanGetValue(static_cast<CFBooleanRef>(property));if(property)CFRelease(property);
   property=IORegistryEntryCreateCFProperty(service,CFSTR("Ace6FixedCross"),kCFAllocatorDefault,0);fixed_cross_profile=property&&CFGetTypeID(property)==CFBooleanGetTypeID()&&CFBooleanGetValue(static_cast<CFBooleanRef>(property));if(property)CFRelease(property);
   property=IORegistryEntryCreateCFProperty(service,CFSTR("Ace6FixedRepeat"),kCFAllocatorDefault,0);fixed_repeat_profile=property&&CFGetTypeID(property)==CFBooleanGetTypeID()&&CFBooleanGetValue(static_cast<CFBooleanRef>(property));if(property)CFRelease(property);
   kern_return_t s=IOServiceOpen(service,mach_task_self(),NativeAdrenoAbiVersion,&connection);IOObjectRelease(service);if(!s)return 0;
   if(s!=kIOReturnBusy&&s!=kIOReturnNotReady)return error("open",s);}
  usleep(100000);
 }return error("discovery-timeout",kIOReturnTimeout);
}
static uint32_t crc32(const volatile unsigned char *p,size_t bytes){uint32_t c=~0u;while(bytes--){c^=*p++;for(unsigned bit=0;bit<8;++bit)c=(c>>1)^(0xedb88320u&(0u-(c&1)));}return ~c;}
static int own_bo(size_t bytes,unsigned seed,int keep){
 struct NativeAdrenoAbiBoAlloc q={bytes,12,0};struct NativeAdrenoAbiBoAllocReply a={};kern_return_t s=call(NativeAdrenoMethodBoAlloc,&q,sizeof(q),&a,sizeof(a));if(s||!a.handle)return error("alloc",s);
 struct NativeAdrenoAbiBoCpuMap cm={a.handle};struct NativeAdrenoAbiBoCpuMapReply cr={};s=call(NativeAdrenoMethodBoCpuMap,&cm,sizeof(cm),&cr,sizeof(cr));if(s||!cr.token||cr.bytes!=bytes)return error("cpu-lease",s);
 mach_vm_address_t address=0;mach_vm_size_t span=0;s=IOConnectMapMemory64(connection,cr.token,mach_task_self(),&address,&span,kIOMapAnywhere|kIOMapWriteCombineCache);
 const size_t expected=(bytes+16383)&~(size_t)16383;if(s||!address||span!=expected||(address&16383))return error("cpu-map",s);
 volatile unsigned char *memory=(volatile unsigned char *)(uintptr_t)address;for(size_t at=0;at<span;++at)if(memory[at])return error("zero-padding",kIOReturnIOError);
 for(size_t at=0;at<bytes;++at)memory[at]=(unsigned char)(at*13+seed);__asm__ volatile("dsb sy"::: "memory");
 for(size_t at=0;at<span;++at){const unsigned char want=at<bytes?(unsigned char)(at*13+seed):0;if(memory[at]!=want)return error("cpu-readback",kIOReturnIOError);}
 struct NativeAdrenoAbiBoMap map={a.handle,0x800000,3,0,2,0};struct NativeAdrenoAbiBoMapReply mr={};s=call(NativeAdrenoMethodBoMap,&map,sizeof(map),&mr,sizeof(mr));if(s||mr.iova!=map.iova)return error("gpu-va-map",s);
 printf("ACE6 USER BO bytes=%zu cpu=%llu crc32=%08x\n",bytes,(unsigned long long)span,crc32(memory,bytes));
 if(keep)return 0;
 s=IOConnectUnmapMemory64(connection,cr.token,mach_task_self(),address);if(s)return error("cpu-unmap",s);
 struct NativeAdrenoAbiBoCpuUnmap cu={a.handle,cr.token,0};s=call(NativeAdrenoMethodBoCpuUnmap,&cu,sizeof(cu),NULL,0);if(s)return error("cpu-lease-drop",s);
 struct NativeAdrenoAbiBoFree f={a.handle};s=call(NativeAdrenoMethodBoFree,&f,sizeof(f),NULL,0);return s?error("free",s):0;
}
static int import_bo(size_t bytes,int keep){
 void *memory=NULL;if(posix_memalign(&memory,16384,(bytes+16383)&~(size_t)16383))return error("task-allocation",kIOReturnNoMemory);memset(memory,0x53,bytes);
 struct NativeAdrenoAbiBoImport q={(uint64_t)(uintptr_t)memory,bytes};struct NativeAdrenoAbiBoAllocReply a={};kern_return_t s=call(NativeAdrenoMethodBoImport,&q,sizeof(q),&a,sizeof(a));if(s||!a.handle)return error("import",s);
 struct NativeAdrenoAbiBoMap m={a.handle,keep?UINT64_C(0x810000):UINT64_C(0x800000),1,0,2,0};struct NativeAdrenoAbiBoMapReply mr={};s=call(NativeAdrenoMethodBoMap,&m,sizeof(m),&mr,sizeof(mr));if(s||mr.iova!=m.iova)return error("import-map",s);
 if(keep)return 0;struct NativeAdrenoAbiBoFree f={a.handle};s=call(NativeAdrenoMethodBoFree,&f,sizeof(f),NULL,0);if(s)return error("import-release",s);free(memory);printf("ACE6 USER IMPORT bytes=%zu released=1\n",bytes);return 0;
}
static int fixed_nop(){
 if(!fixed_nop_profile)return error("requires-fixed-nop-service",kIOReturnUnsupported);
 NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply bo{};kern_return_t s=call(NativeAdrenoMethodBoAlloc,&a,sizeof(a),&bo,sizeof(bo));if(s)return error("nop-alloc",s);
 NativeAdrenoAbiBoCpuMap cm{bo.handle};NativeAdrenoAbiBoCpuMapReply cr{};s=call(NativeAdrenoMethodBoCpuMap,&cm,sizeof(cm),&cr,sizeof(cr));if(s)return error("nop-cpu-lease",s);
 mach_vm_address_t address=0;mach_vm_size_t span=0;s=IOConnectMapMemory64(connection,cr.token,mach_task_self(),&address,&span,kIOMapAnywhere|kIOMapWriteCombineCache);if(s||!address||span!=16384)return error("nop-cpu-map",s);
 auto *p=reinterpret_cast<volatile uint32_t *>(address);uint32_t header=0;if(AdrenoPM4Type7(A8XX_PM4_CP_NOP,1,&header)!=AdrenoPM4Success)return error("nop-packet",kIOReturnBadArgument);p[0]=header;p[1]=0;__asm__ volatile("dsb sy":::"memory");
 NativeAdrenoAbiBoMap map{bo.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mr{};s=call(NativeAdrenoMethodBoMap,&map,sizeof(map),&mr,sizeof(mr));if(s)return error("nop-gpu-map",s);
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={bo.handle,0x800000,8};NativeAdrenoAbiSubmitReply r{};s=call(NativeAdrenoMethodSubmit,&q,sizeof(q),&r,sizeof(r));if(s||r.fence!=2)return error("nop-submit",s?s:kIOReturnIOError);
 p[0]=0xdeadbeef;p[1]=0xffffffff;__asm__ volatile("dsb sy":::"memory");
 NativeAdrenoAbiWaitFence wait{r.fence,0};for(unsigned n=0;n<2000;++n){s=call(NativeAdrenoMethodWaitFence,&wait,sizeof(wait),NULL,0);if(!s)break;if(s!=kIOReturnTimeout)return error("nop-wait",s);usleep(1000);}if(s)return error("nop-timeout",s);
 s=IOConnectUnmapMemory64(connection,cr.token,mach_task_self(),address);if(s)return error("nop-cpu-unmap",s);NativeAdrenoAbiBoCpuUnmap u{bo.handle,cr.token,0};s=call(NativeAdrenoMethodBoCpuUnmap,&u,sizeof(u),NULL,0);if(s)return error("nop-lease-drop",s);
 NativeAdrenoAbiBoFree f{bo.handle};s=call(NativeAdrenoMethodBoFree,&f,sizeof(f),NULL,0);if(s)return error("nop-free",s);s=IOServiceClose(connection);connection=0;if(s)return error("nop-close",s);
 puts("ACE6 NATIVE FIXED NOP PASS; fence=2; user source changed after submit.");return 0;
}
static int fixed_write(bool cross=false,bool repeat=false){
 if(!fixed_nop_profile||!fixed_write_profile||fixed_cross_profile!=cross||fixed_repeat_profile!=repeat)return error("requires-matching-write-service",kIOReturnUnsupported);
 const unsigned bo_bytes=Ace6FixedWriteBoBytes(cross),guard_bytes=Ace6FixedWriteGuardBytes(cross),offset=Ace6FixedWriteTargetOffset(cross),rounds=repeat?Ace6FixedRepeatRounds:1u;
 NativeAdrenoAbiBoAlloc a{bo_bytes,12,0};NativeAdrenoAbiBoAllocReply bo{};kern_return_t s=call(NativeAdrenoMethodBoAlloc,&a,sizeof(a),&bo,sizeof(bo));if(s)return error("write-alloc",s);
 NativeAdrenoAbiBoMap map{bo.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};s=call(NativeAdrenoMethodBoMap,&map,sizeof(map),&mr,sizeof(mr));if(s)return error("write-gpu-map",s);
 uint32_t header=0;if(AdrenoPM4Type7(A8XX_PM4_CP_NOP,1,&header)!=AdrenoPM4Success)return error("write-request-packet",kIOReturnBadArgument);
 NativeAdrenoAbiBoCpuMap cm{bo.handle};uint32_t crc=0;
 for(unsigned round=0;round<rounds;++round){
  NativeAdrenoAbiBoCpuMapReply cr{};s=call(NativeAdrenoMethodBoCpuMap,&cm,sizeof(cm),&cr,sizeof(cr));if(s)return error("write-cpu-lease",s);
  mach_vm_address_t address=0;mach_vm_size_t span=0;s=IOConnectMapMemory64(connection,cr.token,mach_task_self(),&address,&span,kIOMapAnywhere|kIOMapWriteCombineCache);if(s||!address||span!=guard_bytes)return error("write-cpu-map",s);
  auto *p=reinterpret_cast<volatile uint32_t *>(address);if(!round)for(unsigned n=0;n<guard_bytes/4;++n)if(p[n])return error("write-initial-zero",kIOReturnIOError);
  for(unsigned n=0;n<guard_bytes/4;++n)p[n]=0;p[0]=header;__asm__ volatile("dsb sy":::"memory");
  s=IOConnectUnmapMemory64(connection,cr.token,mach_task_self(),address);if(s)return error("write-revoke",s);NativeAdrenoAbiBoCpuUnmap drop{bo.handle,cr.token,0};s=call(NativeAdrenoMethodBoCpuUnmap,&drop,sizeof(drop),NULL,0);if(s)return error("write-drop-lease",s);p=nullptr;
  NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={bo.handle,0x800000,8};NativeAdrenoAbiSubmitReply r{};s=call(NativeAdrenoMethodSubmit,&q,sizeof(q),&r,sizeof(r));if(s||r.fence!=round+2)return error("write-submit",s?s:kIOReturnIOError);
  NativeAdrenoAbiWaitFence wait{r.fence,0};for(unsigned n=0;n<2000;++n){s=call(NativeAdrenoMethodWaitFence,&wait,sizeof(wait),NULL,0);if(!s)break;if(s!=kIOReturnTimeout)return error("write-wait",s);usleep(1000);}if(s)return error("write-timeout",s);
  s=call(NativeAdrenoMethodBoCpuMap,&cm,sizeof(cm),&cr,sizeof(cr));if(s)return error("write-read-lease",s);address=0;span=0;s=IOConnectMapMemory64(connection,cr.token,mach_task_self(),&address,&span,kIOMapAnywhere|kIOMapWriteCombineCache);if(s||!address||span!=guard_bytes)return error("write-read-map",s);p=reinterpret_cast<volatile uint32_t *>(address);
  for(unsigned n=0;n<guard_bytes/4;++n){uint32_t want=n==0?header:0;if(n>=offset/4&&n<offset/4+16)want=Ace6FixedWritePattern(n-offset/4);if(p[n]!=want)return error("write-readback-or-guard",kIOReturnIOError);}
  crc=crc32(reinterpret_cast<const volatile unsigned char *>(p+offset/4),64);
  s=IOConnectUnmapMemory64(connection,cr.token,mach_task_self(),address);if(s)return error("write-read-unmap",s);drop.token=cr.token;s=call(NativeAdrenoMethodBoCpuUnmap,&drop,sizeof(drop),NULL,0);if(s)return error("write-read-drop",s);
  if(repeat)printf("ACE6 USER REPEAT round=%u fence=%llu crc32=%08x\n",round,(unsigned long long)r.fence,crc);
 }
 NativeAdrenoAbiBoFree f{bo.handle};s=call(NativeAdrenoMethodBoFree,&f,sizeof(f),NULL,0);if(s)return error("write-free",s);s=IOServiceClose(connection);connection=0;if(s)return error("write-close",s);
 if(repeat)printf("ACE6 NATIVE REPEAT WRITE PASS; rounds=8 fence=9 bytes=512 crc32=%08x guards=%u bo=%u offset=%u\n",crc,guard_bytes,bo_bytes,offset);
 else printf("ACE6 NATIVE FIXED WRITE PASS; fence=2 bytes=64 crc32=%08x guards=%u bo=%u offset=%u\n",crc,guard_bytes,bo_bytes,offset);return 0;
}
int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IONBF,0);if(geteuid()!=0)return error("requires-root",kIOReturnNotPermitted);if(open_connection())return 1;
 if(argc==2&&!strcmp(argv[1],"--fixed-nop"))return fixed_nop();
 if(argc==2&&!strcmp(argv[1],"--fixed-write"))return fixed_write();
 if(argc==2&&!strcmp(argv[1],"--fixed-cross"))return fixed_write(true);
 if(argc==2&&!strcmp(argv[1],"--fixed-repeat"))return fixed_write(true,true);
 struct NativeAdrenoAbiParams params={};kern_return_t s=call(NativeAdrenoMethodQuery,NULL,0,&params,sizeof(params));if(s||params.abi_version!=2||params.input_bits!=39||params.output_bits!=36||params.flags!=NativeAdrenoParamsHostImport||params.max_bo_bytes!=0x800000)return error("query",s);
 if(argc==2&&!strcmp(argv[1],"--death")){if(own_bo(4096,0x71,1)||import_bo(20480,1))return 1;puts("ACE6 USER CHILD exiting with live BO/view/import/connection.");_exit(0);}
 const size_t sizes[]={4096,8192,12288,16384,20480,65536};for(unsigned i=0;i<6;++i)if(own_bo(sizes[i],0x39+17*i,0))return 1;
 if(import_bo(8192,0)||import_bo(20480,0))return 1;s=call(NativeAdrenoMethodSubmit,NULL,0,NULL,0);if(s!=kIOReturnUnsupported)return error("submission-must-refuse",s);
 s=IOServiceClose(connection);connection=0;if(s)return error("close",s);
 pid_t child=0;char mode[]="--death";char *args[]={argv[0],mode,NULL};const int spawned=posix_spawn(&child,argv[0],NULL,NULL,args,environ);if(spawned)return error("spawn",spawned);int status=0;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return error("child-exit",status);
 if(open_connection())return 1;s=IOServiceClose(connection);connection=0;if(s)return error("post-death-close",s);
 puts("ACE6 NATIVE USERCLIENT PASS; own BOs, imports, map/unmap and task death verified; no GPU execution.");return 0;
}
