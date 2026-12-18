/* SPDX-License-Identifier: MIT */
#include "NativeMetalObjects.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <IOKit/IOKitLib.h>
static int failed(const char *stage){std::fprintf(stderr,"ACE6 METAL RUNTIME FAILED stage=%s error=%s\n",stage,nmb_last_error());return 1;}
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);if(geteuid()!=0)return 1;
 setenv("TU_DARWIN_SERVICE","Ace6NativeVmDiagnostic",1);setenv("TU_DARWIN_OPEN_TYPE","2",1);
 setenv("TU_DARWIN_BO_CACHE","0",1);setenv("MESA_SHADER_CACHE_DISABLE","true",1);setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL","1",1);
 mkdir("/tmp/ace6-m2v-cache",0700);
 unsigned waits=0;for(;;){const io_service_t service=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(service){IOObjectRelease(service);break;}if(++waits>=600)return failed("driver-ready");usleep(100000);}
 std::printf("ACE6 METAL RUNTIME READY waits=%u\n",waits);
 std::puts("ACE6 METAL RUNTIME OPEN; initializing through Metal2Vulkan.");
 NmbDevice *device=nmb_device_open("/redwood/lib/libvulkan_freedreno.dylib","/tmp/ace6-m2v-cache");if(!device)return failed("device-open");
 char name[160]{};nmb_device_name(device,name,sizeof(name));if(!std::strstr(name,"830")){nmb_device_release(device);return failed("device-identity");}
 std::printf("ACE6 METAL RUNTIME DEVICE name=%s\n",name);
 constexpr uint64_t bytes=64ull<<20;NmbBuffer *buffer=nmb_buffer_new(device,bytes,0,nullptr);
 if(!buffer){nmb_device_release(device);return failed("buffer-new");}
 if(nmb_buffer_length(buffer)!=bytes){nmb_buffer_release(buffer);nmb_device_release(device);return failed("buffer-length");}
 auto *words=static_cast<volatile uint32_t *>(nmb_buffer_contents(buffer));if(!words){nmb_buffer_release(buffer);nmb_device_release(device);return failed("buffer-contents");}
 for(uint32_t n=0;n<bytes/4;++n)words[n]=(n*2654435761u)^0x6d327661u;
 uint64_t hash=0xcbf29ce484222325ULL;for(uint32_t n=0;n<bytes/4;++n){const uint32_t v=words[n];if(v!=((n*2654435761u)^0x6d327661u)){nmb_buffer_release(buffer);nmb_device_release(device);return failed("buffer-pattern");}for(unsigned k=0;k<4;++k)hash=(hash^((v>>(k*8))&255))*0x100000001b3ULL;}
 std::printf("ACE6 METAL RUNTIME BUFFER bytes=%llu words=%llu fnv=%llx cpu-only=1\n",(unsigned long long)bytes,(unsigned long long)(bytes/4),(unsigned long long)hash);
 nmb_buffer_release(buffer);nmb_device_release_kept_memory(device);nmb_device_release(device);
 std::puts("ACE6 METAL RUNTIME MEMORY PASS; device initialized, 64 MiB buffer verified and released.");
 return 0;
}
