/* SPDX-License-Identifier: MIT */
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan_core.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#ifndef ACE6_TURNIP_LIBRARY
#define ACE6_TURNIP_LIBRARY "/redwood/lib/libvulkan_freedreno.dylib"
#endif
#ifndef ACE6_TURNIP_SERVICE
#define ACE6_TURNIP_SERVICE "Ace6NativeVmDiagnostic"
#endif
static int fail(const char *stage,int status){std::fprintf(stderr,"ACE6 TURNIP ENUM FAILED stage=%s status=%d\n",stage,status);return 1;}
#include "turnip-capture-probe.inc"
#include "turnip-copy-probe.inc"
#include "turnip-render-probe.inc"
int main(int argc,char **argv){
 const bool loader_only=argc==2&&!std::strcmp(argv[1],"--loader-only");
 const bool texture_render=argc==2&&!std::strcmp(argv[1],"--texture-render");
 const bool auto_render=argc==2&&!std::strcmp(argv[1],"--auto-render");
 const bool capture_render=argc==2&&!std::strcmp(argv[1],"--capture-render");
 const bool execute_render=argc==2&&!std::strcmp(argv[1],"--execute-render");
 const bool capture_copy=argc==2&&!std::strcmp(argv[1],"--capture-copy");
 const bool execute_copy=argc==2&&!std::strcmp(argv[1],"--execute-copy");
 const bool execute_test=argc==2&&!std::strcmp(argv[1],"--execute-fill");
 const bool capture_test=argc==2&&!std::strcmp(argv[1],"--capture-fill");
 const bool device_test=texture_render||auto_render||capture_render||execute_render||capture_copy||execute_copy||execute_test||capture_test||(argc==2&&!std::strcmp(argv[1],"--device"));if(argc>1&&!device_test&&!loader_only)return fail("argument",-1);
 setvbuf(stdout,nullptr,_IONBF,0);if(!loader_only&&geteuid()!=0)return fail("requires-root",-1);
 setenv("TU_DARWIN_SERVICE",ACE6_TURNIP_SERVICE,0);setenv("TU_DARWIN_OPEN_TYPE","2",0);
 setenv("MESA_SHADER_CACHE_DISABLE","true",1);
 if(device_test)setenv("TU_DARWIN_BO_CACHE","0",1);
 const char *library_path=std::getenv("ACE6_TURNIP_LIBRARY");
 void *library=dlopen(library_path&&*library_path?library_path:ACE6_TURNIP_LIBRARY,RTLD_NOW|RTLD_LOCAL);
 if(!library){const char *reason=dlerror();std::fprintf(stderr,"ACE6 TURNIP DLOPEN: %s\n",reason?reason:"unknown");return fail("dlopen",-1);}
 auto gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library,"vkGetInstanceProcAddr"));if(!gipa)return fail("gipa",-1);
 auto create=reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE,"vkCreateInstance"));if(!create)return fail("create-proc",-1);
 VkApplicationInfo app{};app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;app.pApplicationName="Ace6TurnipEnum";app.apiVersion=VK_API_VERSION_1_1;
 VkInstanceCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;info.pApplicationInfo=&app;
 VkInstance instance=VK_NULL_HANDLE;VkResult status=create(&info,nullptr,&instance);if(status||!instance)return fail("create-instance",status);
 auto destroy=reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance,"vkDestroyInstance"));
 if(!destroy)return fail("destroy-instance-proc",-1);
 if(loader_only){
  auto icd=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library,"vk_icdGetInstanceProcAddr"));
  auto version_proc=icd?reinterpret_cast<PFN_vkEnumerateInstanceVersion>(icd(VK_NULL_HANDLE,"vkEnumerateInstanceVersion")):nullptr;
  uint32_t version=0;
  status=version_proc?version_proc(&version):VK_ERROR_INITIALIZATION_FAILED;
  destroy(instance,nullptr);
  if(status!=VK_SUCCESS||version<VK_API_VERSION_1_1)return fail("loader-version",status);
  if(dlclose(library))return fail("dlclose",-1);
  std::printf("ACE6 TURNIP LOADER PASS api=%u.%u.%u instance=created-and-destroyed\n",
              VK_API_VERSION_MAJOR(version),VK_API_VERSION_MINOR(version),VK_API_VERSION_PATCH(version));
  return 0;
 }
 auto enumerate=reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(instance,"vkEnumeratePhysicalDevices"));
 auto properties=reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance,"vkGetPhysicalDeviceProperties"));
 auto memory=reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(instance,"vkGetPhysicalDeviceMemoryProperties"));
 auto queues=reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(gipa(instance,"vkGetPhysicalDeviceQueueFamilyProperties"));
 if(!enumerate||!properties||!memory||!queues)return fail("instance-procs",-1);
 uint32_t count=0;status=enumerate(instance,&count,nullptr);if(status||count!=1)return fail("device-count",status?status:-1);
 VkPhysicalDevice device=VK_NULL_HANDLE;status=enumerate(instance,&count,&device);if(status||!device||count!=1)return fail("physical-device",status?status:-1);
 VkPhysicalDeviceProperties props{};properties(device,&props);
 if(props.vendorID!=0x5143||props.deviceID!=0x44050001||!std::strstr(props.deviceName,"830"))return fail("device-identity",-1);
 VkPhysicalDeviceMemoryProperties mem{};memory(device,&mem);if(!mem.memoryHeapCount||!mem.memoryTypeCount)return fail("memory-facts",-1);
 uint32_t nqueues=0;queues(device,&nqueues,nullptr);if(!nqueues||nqueues>16)return fail("queue-count",-1);
 VkQueueFamilyProperties families[16]{};queues(device,&nqueues,families);bool graphics=false;
 for(uint32_t n=0;n<nqueues;++n)if(families[n].queueCount&&(families[n].queueFlags&VK_QUEUE_GRAPHICS_BIT))graphics=true;
 if(!graphics)return fail("graphics-queue-facts",-1);
 std::printf("ACE6 TURNIP DEVICE name=%s vendor=%08x chip=%08x api=%u.%u.%u\n",props.deviceName,props.vendorID,props.deviceID,VK_API_VERSION_MAJOR(props.apiVersion),VK_API_VERSION_MINOR(props.apiVersion),VK_API_VERSION_PATCH(props.apiVersion));
 std::printf("ACE6 TURNIP FACTS heaps=%u types=%u queues=%u graphics=1\n",mem.memoryHeapCount,mem.memoryTypeCount,nqueues);
 if(device_test){
  uint32_t family=0;while(family<nqueues&&!(families[family].queueCount&&(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)))++family;
  const float priority=1.0f;VkDeviceQueueCreateInfo q{};q.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;q.queueFamilyIndex=family;q.queueCount=1;q.pQueuePriorities=&priority;
  VkDeviceCreateInfo ci{};ci.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;ci.queueCreateInfoCount=1;ci.pQueueCreateInfos=&q;
  auto create_device=reinterpret_cast<PFN_vkCreateDevice>(gipa(instance,"vkCreateDevice"));auto gdpa=reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance,"vkGetDeviceProcAddr"));if(!create_device||!gdpa)return fail("device-procs",-1);
  VkDevice logical=VK_NULL_HANDLE;status=create_device(device,&ci,nullptr,&logical);if(status||!logical)return fail("create-device",status?status:-1);
  auto get_queue=reinterpret_cast<PFN_vkGetDeviceQueue>(gdpa(logical,"vkGetDeviceQueue"));auto destroy_device=reinterpret_cast<PFN_vkDestroyDevice>(gdpa(logical,"vkDestroyDevice"));
  auto create_fence=reinterpret_cast<PFN_vkCreateFence>(gdpa(logical,"vkCreateFence"));auto fence_status=reinterpret_cast<PFN_vkGetFenceStatus>(gdpa(logical,"vkGetFenceStatus"));auto destroy_fence=reinterpret_cast<PFN_vkDestroyFence>(gdpa(logical,"vkDestroyFence"));
  if(!get_queue||!destroy_device||!create_fence||!fence_status||!destroy_fence)return fail("logical-device-procs",-1);
  VkQueue queue=VK_NULL_HANDLE;get_queue(logical,family,0,&queue);if(!queue)return fail("queue-handle",-1);
  VkFenceCreateInfo fi{};fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;VkFence fence=VK_NULL_HANDLE;
  status=create_fence(logical,&fi,nullptr,&fence);if(status||!fence)return fail("host-fence-create",status?status:-1);
  status=fence_status(logical,fence);if(status)return fail("host-fence-status",status);
  destroy_fence(logical,fence,nullptr);
  int captured=0;if(texture_render){const unsigned dimensions[][3]={{48,40,1},{64,32,2},{32,48,3}};for(const auto &frame:dimensions){captured=render_probe(gdpa,logical,queue,family,mem,true,frame[0],frame[1],frame[2],true,true);if(captured)break;}}else if(auto_render){const unsigned dimensions[][3]={{48,40,1},{64,32,0},{32,48,1}};for(const auto &frame:dimensions){captured=render_probe(gdpa,logical,queue,family,mem,true,frame[0],frame[1],frame[2],true);if(captured)break;}}else captured=(capture_render||execute_render)?render_probe(gdpa,logical,queue,family,mem,execute_render):(capture_copy||execute_copy)?copy_probe(gdpa,logical,queue,family,mem,execute_copy):(capture_test||execute_test)?capture_fill(gdpa,logical,queue,family,mem,execute_test):0;
  destroy_device(logical,nullptr);if(captured)return captured;
  std::printf("ACE6 TURNIP LOGICAL queue-family=%u queue=1 host-signaled-fence=1 destroyed=1\n",family);
 }
 destroy(instance,nullptr);
 /* Darwin device_init registers a process-lifetime memory-pressure handler.
  * Keep its image mapped until process exit after the device test. */
 if(!device_test&&dlclose(library))return fail("dlclose",-1);
 if(texture_render)std::puts("ACE6 AUTOMATIC TEXTURE PASS; three runtime texture submissions and full readbacks verified.");
 else if(auto_render)std::puts("ACE6 AUTOMATIC RENDER PASS; three fresh runtime submissions and pixel readbacks verified.");
 else if(capture_render)std::puts("ACE6 TURNIP RENDER CAPTURE PASS; graphics request refused as expected; no GPU completion claimed.");
 else if(execute_render)std::puts("ACE6 TURNIP RENDER PASS; vertex/fragment draw and complete pixel readback verified.");
 else if(capture_copy)std::puts("ACE6 TURNIP COPY CAPTURE PASS; standard copy request refused as expected; no GPU completion claimed.");
 else if(execute_copy)std::puts("ACE6 TURNIP COPY PASS; real queue fence and both buffers verified.");
 else if(execute_test)std::puts("ACE6 TURNIP FILL PASS; real queue fence and full target readback verified.");
 else if(capture_test)std::puts("ACE6 TURNIP CAPTURE PASS; standard fill queue request refused as expected; no GPU completion claimed.");
 else if(device_test)std::puts("ACE6 TURNIP DEVICE PASS; real logical device, queue and host fence lifecycle; no GPU commands.");
 else std::puts("ACE6 TURNIP ENUM PASS; real Vulkan physical device discovered; no device or command created.");return 0;
}
