#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <IOKit/IOKitLib.h>
#include <objc/runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include "NativeBridgeMetalFrontend.h"
static unsigned missing_calls;
static void missing(const char *c,const char *m){++missing_calls;std::printf("ACE6 METAL FRONTEND MISSING class=%s selector=%s\n",c,m);}
static int run(){
 Class base=objc_getClass("_MTLDevice");const size_t bytes=base?class_getInstanceSize(base):0;
 std::printf("ACE6 METAL FRONTEND ABI bytes=%zu expected=528\n",bytes);if(bytes!=528)return 1;
 id<MTLDevice> device=native_bridge_metal_open("/redwood/lib/libvulkan_freedreno.dylib","/tmp/ace6-m2v-cache",0,missing);
 if(!device||![[device name] containsString:@"830"]||![device conformsToProtocol:@protocol(MTLDevice)])return 2;
 std::printf("ACE6 METAL FRONTEND DEVICE class=%s name=%s\n",object_getClassName(device),[[device name] UTF8String]);
 id<MTLBuffer> buffer=[device newBufferWithLength:1048576 options:MTLResourceStorageModeShared];
 if(!buffer||buffer.length!=1048576||!buffer.contents||![buffer conformsToProtocol:@protocol(MTLBuffer)])return 3;
 buffer.label=@"Ace6 frontend memory";if(![buffer.label isEqualToString:@"Ace6 frontend memory"])return 4;
 auto *p=static_cast<volatile uint32_t *>(buffer.contents);uint64_t hash=0xcbf29ce484222325ULL;
 for(unsigned n=0;n<262144;++n)p[n]=(n*17u)^0x4d544c31u;
 for(unsigned n=0;n<262144;++n){const uint32_t v=p[n];if(v!=((n*17u)^0x4d544c31u))return 5;for(unsigned k=0;k<4;++k)hash=(hash^((v>>(8*k))&255))*0x100000001b3ULL;}
 id<MTLCommandQueue> queue=[device newCommandQueue];if(!queue||![queue conformsToProtocol:@protocol(MTLCommandQueue)])return 6;
 id<MTLCommandBuffer> command=[queue commandBuffer];if(!command||command.status!=MTLCommandBufferStatusNotEnqueued||![command conformsToProtocol:@protocol(MTLCommandBuffer)])return 7;
 char problem[1024]{};const uint64_t problems=native_bridge_metal_first_problem(problem,sizeof problem);if(problem[0]||missing_calls){std::printf("ACE6 METAL FRONTEND PROBLEM count=%llu text=%s\n",(unsigned long long)problems,problem);return 8;}
 std::printf("ACE6 METAL FRONTEND DIAGNOSTICS notes=%llu real-error=0 missing=%u\n",(unsigned long long)problems,missing_calls);
 std::printf("ACE6 METAL FRONTEND BUFFER bytes=1048576 words=262144 fnv=%llx queue=1 uncommitted=1\n",(unsigned long long)hash);return 0;
}
int main(){setvbuf(stdout,nullptr,_IONBF,0);if(geteuid())return 1;setenv("TU_DARWIN_SERVICE","Ace6NativeVmDiagnostic",1);setenv("TU_DARWIN_OPEN_TYPE","2",1);setenv("TU_DARWIN_BO_CACHE","0",1);setenv("MESA_SHADER_CACHE_DISABLE","true",1);setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL","1",1);
 for(unsigned n=0;;++n){io_service_t service=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(service){IOObjectRelease(service);break;}if(n==600)return 2;usleep(100000);}
 int status=0;@autoreleasepool{status=run();}if(status)std::printf("ACE6 METAL FRONTEND FAILED stage=%d\n",status);else std::puts("ACE6 METAL FRONTEND PASS; Objective-C device, buffer and queue checked; process exit follows.");_exit(status);
}
