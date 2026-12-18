/* SPDX-License-Identifier: MIT */
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <IOKit/IOKitLib.h>
#include <spawn.h>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include "FramebufferClientWire.h"
#include "FramebufferPresentationState.h"
extern char **environ;
static int fail(const char *stage){std::printf("ACE6 FRAMEBUFFER PRESENT FAILED stage=%s errno=%d\n",stage,errno);return 1;}
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);if(geteuid())return fail("root");
 int data[2],ack[2];if(pipe(data)||pipe(ack))return fail("pipes");
 char a[32],b[32];snprintf(a,sizeof a,"%d",data[1]);snprintf(b,sizeof b,"%d",ack[0]);
 setenv("ACE6_PRESENT_DATA_FD",a,1);setenv("ACE6_PRESENT_ACK_FD",b,1);
 char path[]="/redwood/lib/ace6-leased-process-probe";char *args[]={path,nullptr};
 posix_spawn_file_actions_t actions;if(posix_spawn_file_actions_init(&actions))return fail("actions");
 posix_spawn_file_actions_addclose(&actions,data[0]);posix_spawn_file_actions_addclose(&actions,ack[1]);
 pid_t child=0;const int spawned=posix_spawn(&child,path,&actions,nullptr,args,environ);
 posix_spawn_file_actions_destroy(&actions);close(data[1]);close(ack[0]);
 unsetenv("ACE6_PRESENT_DATA_FD");unsetenv("ACE6_PRESENT_ACK_FD");if(spawned)return fail("spawn");
 pollfd pfd{data[0],POLLIN,0};if(poll(&pfd,1,90000)<=0)return fail("surface-timeout");
 uint32_t sid=0;if(read(data[0],&sid,sizeof sid)!=sizeof sid||!sid)return fail("surface-id");close(data[0]);
 IOSurfaceRef surface=IOSurfaceLookup(sid);if(!surface||IOSurfaceGetWidth(surface)!=1272||IOSurfaceGetHeight(surface)!=2800||
  IOSurfaceGetBytesPerRow(surface)!=5088||IOSurfaceGetAllocSize(surface)!=14270464)return fail("lookup");
 if(IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr))return fail("lock");
 const auto *pixels=static_cast<const volatile uint32_t *>(IOSurfaceGetBaseAddress(surface));if(!pixels)return fail("pixels");
 uint64_t hash=0xcbf29ce484222325ULL;
 for(size_t n=0;n<3561600;++n){const uint32_t v=pixels[n];for(unsigned c=0;c<4;++c)hash=(hash^((v>>(c*8))&255))*0x100000001b3ULL;}
 if(hash!=0x799acb9141657ba5ULL)return fail("hash");
 for(size_t n=3561600;n<14270464/4;++n)if(pixels[n]!=0x5a5a5a5a)return fail("guard");
 if(IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr))return fail("unlock");
 io_service_t service=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceMatching("IOMobileFramebuffer"));
 io_connect_t port=IO_OBJECT_NULL;if(!service)return fail("service");
 const auto opened=IOServiceOpen(service,mach_task_self(),Ace6FbTrackedOpenType,&port);IOObjectRelease(service);if(opened||!port)return fail("open");
 uint64_t swap=0;uint32_t count=1;
 if(IOConnectCallScalarMethod(port,Ace6FbSwapBegin,nullptr,0,&swap,&count)||count!=1||!swap)return fail("begin");
 if(IOConnectCallScalarMethod(port,Ace6FbSwapWait,&swap,1,nullptr,nullptr)!=kIOReturnNotReady)return fail("premature-wait");
 Ace6FramebufferSwap wire{};if(!Ace6FramebufferBuildSwap(&wire,swap,sid,1272,2800,1125,2436))return fail("wire");
 if(IOConnectCallStructMethod(port,Ace6FbSwapEnd,wire.bytes,sizeof wire,nullptr,nullptr)!=kIOReturnBusy)return fail("lease-exclusion");
 const uint8_t ready=1;if(write(ack[1],&ready,1)!=1)return fail("ack");close(ack[1]);
 int status=0;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return fail("child-exit");
 unsigned busy=1;bool accepted=false;
 for(unsigned n=0;n<1000;++n){
  const auto r=IOConnectCallStructMethod(port,Ace6FbSwapEnd,wire.bytes,sizeof wire,nullptr,nullptr);
  if(!r){accepted=true;break;}if(r!=kIOReturnBusy)return fail("submit");++busy;usleep(10000);
 }
 if(!accepted)return fail("lease-return-timeout");
 if(IOConnectCallStructMethod(port,Ace6FbSwapEnd,wire.bytes,sizeof wire,nullptr,nullptr)!=kIOReturnBadArgument)return fail("duplicate");
 bool done=false;unsigned pending=0;
 for(unsigned n=0;n<1000;++n){const auto r=IOConnectCallScalarMethod(port,Ace6FbSwapWait,&swap,1,nullptr,nullptr);
  if(!r){done=true;break;}if(r!=kIOReturnNotReady)return fail("wait");++pending;usleep(10000);}
 if(!done)return fail("completion-timeout");
 uint64_t result[8]{};count=8;
 if(IOConnectCallScalarMethod(port,Ace6FbCompletionQuery,&swap,1,result,&count)||count!=8||
  result[0]!=Ace6FramebufferPresentationState::Done||result[1]!=swap||result[2]!=sid||result[3]!=16||result[4]!=16||
  !result[5]||result[6]!=1272||result[7]!=2800)return fail("completion-proof");
 const uint64_t wrong=swap+1;count=8;
 if(IOConnectCallScalarMethod(port,Ace6FbCompletionQuery,&wrong,1,result,&count)!=kIOReturnBadArgument)return fail("foreign-token");
 if(IOServiceClose(port))return fail("close");CFRelease(surface);
 std::printf("ACE6 FRAMEBUFFER PRESENT PASS child=%d surface=%u swap=%llu source-fnv=%llx alias-pixels=3561600 lease-busy=%u pending=%u samples=16 matched=16 submitted=1 completed=1 duplicate-rejected=1 wrong-token-rejected=1 cpu-presenter=1 vblank-proof=0\n",
  int(child),sid,(unsigned long long)swap,(unsigned long long)hash,busy,pending);
 return 0;
}
