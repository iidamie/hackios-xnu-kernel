#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurfaceRef.h>
#include <IOKit/IOKitLib.h>
#include <objc/runtime.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <mach/mach_time.h>
#include "NativeBridgeMetalFrontend.h"
#include "bridge/NativeMetalObjects.h"
#include "DisplayClientWire.h"
#if defined(ACE6_DISPLAY_PROOF_CHECKPOINT) && !defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC) && !defined(ACE6_DISPLAY_FULL_SYSMEM_DIAGNOSTIC)
#error "Select a bounded display diagnostic for the proof checkpoint"
#endif
#if defined(ACE6_DISPLAY_INSET_DIAGNOSTIC) && !defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC)
#error "Inset presentation requires the small-target diagnostic"
#endif
static unsigned missing_calls;
static void missing(const char *c,const char *m){++missing_calls;std::printf("ACE6 METAL FRONTEND MISSING class=%s selector=%s\n",c,m);}
static bool complete(id<MTLCommandBuffer> command){
 [command commit];mach_timebase_info_data_t tb{};mach_timebase_info(&tb);const uint64_t began=mach_absolute_time();
 for(;;){const auto status=command.status;if(status==MTLCommandBufferStatusCompleted)return true;
  if(status==MTLCommandBufferStatusError){std::printf("ACE6 DISPLAY COMMAND ERROR %s\n",[[command.error description] UTF8String]);return false;}
  if((mach_absolute_time()-began)*tb.numer/tb.denom>30000000000ULL)return false;usleep(1000);}
}
static int run(){
 Class base=objc_getClass("_MTLDevice");const size_t bytes=base?class_getInstanceSize(base):0;
 std::printf("ACE6 METAL FRONTEND ABI bytes=%zu expected=528\n",bytes);if(bytes!=528)return 1;
 const char *loader="/redwood/lib/libvulkan_freedreno.dylib";
 id<MTLDevice> device=native_bridge_metal_open(loader,"/tmp/ace6-m2v-cache",0,missing);
 if(!device||![[device name] containsString:@"830"])return 2;
 void *library_handle=dlopen(loader,RTLD_NOW|RTLD_LOCAL);if(!library_handle)return 3;
 auto acquire=reinterpret_cast<int(*)(Ace6DisplayClientInfo *)>(dlsym(library_handle,"tu_darwin_ace6_display_acquire"));if(!acquire)return 4;
 /* Wait for the existing CPU desktop to publish its first graphics frame.
  * Acquire itself neither submits commands nor paints any test pixels. */
 sleep(4);Ace6DisplayClientInfo mode{};int acquired=-1;
 for(unsigned n=0;n<100;++n){acquired=acquire(&mode);if(!acquired)break;usleep(100000);}
 if(acquired){std::printf("ACE6 DISPLAY ACQUIRE FAILED status=%x\n",unsigned(acquired));return 5;}
 if(mode.version!=Ace6DisplayClientVersion||mode.format!=Ace6DisplayBGRX8888||mode.reserved||!mode.sequence||
  !mode.address||(mode.address&16383)||(mode.bytes&16383)||mode.width!=1272||mode.height!=2800||mode.stride!=5088||
  mode.visible_bytes!=uint64_t(mode.stride)*mode.height||mode.bytes!=((mode.visible_bytes+16383)&~16383ULL))return 6;
 std::printf("ACE6 DISPLAY LEASE sequence=%llu width=%u height=%u stride=%u visible=%llu mapped=%llu tail=%llu\n",(unsigned long long)mode.sequence,mode.width,mode.height,mode.stride,(unsigned long long)mode.visible_bytes,(unsigned long long)mode.bytes,(unsigned long long)(mode.bytes-mode.visible_bytes));
 auto *shown=reinterpret_cast<const volatile uint32_t *>(uintptr_t(mode.address));
 const size_t tail_words=size_t((mode.bytes-mode.visible_bytes)/4);uint32_t tail[4096]{};if(tail_words>4096)return 7;
 for(size_t n=0;n<tail_words;++n)tail[n]=shown[mode.visible_bytes/4+n];
 id<MTLBuffer> scanout=[device newBufferWithBytesNoCopy:reinterpret_cast<void *>(uintptr_t(mode.address)) length:size_t(mode.bytes) options:MTLResourceStorageModeShared deallocator:nil];
 if(!scanout)return 8;
 size_t air_bytes=0;const void *air=nmb_fixture_air(&air_bytes);id<MTLLibrary> library=native_bridge_metal_library_with_air(air,air_bytes);if(!library)return 9;
 MTLRenderPipelineDescriptor *pd=[MTLRenderPipelineDescriptor new];pd.vertexFunction=[library newFunctionWithName:@"colored_vertex"];pd.fragmentFunction=[library newFunctionWithName:@"colored_fragment"];pd.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
 NSError *error=nil;id<MTLRenderPipelineState> pipeline=[device newRenderPipelineStateWithDescriptor:pd error:&error];if(!pipeline)return 10;
#if defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC)
 const unsigned target_width=64,target_height=64;
 const size_t row=256,target_bytes=16384,allocation=32768;
#if defined(ACE6_DISPLAY_INSET_DIAGNOSTIC)
 const unsigned origin_x=256,origin_y=512;
 std::puts("ACE6 DISPLAY SMALL TARGET width=64 height=64 origin-x=256 origin-y=512 background=GPU-fill placement=GPU-row-copy driver-auto=1");
#else
 const unsigned origin_x=0,origin_y=0;
 std::puts("ACE6 DISPLAY SMALL TARGET width=64 height=64 background=GPU-fill placement=GPU-row-copy driver-auto=1");
#endif
#else
 const unsigned target_width=mode.width,target_height=mode.height;
 const unsigned origin_x=0,origin_y=0;
 const size_t row=mode.stride,target_bytes=size_t(mode.visible_bytes),allocation=size_t(mode.bytes)+16384;
#endif
 if(target_width>mode.width||target_height>mode.height||origin_x>mode.width-target_width||origin_y>mode.height-target_height)return 29;
 NSDictionary *props=@{(id)kIOSurfaceWidth:@(target_width),(id)kIOSurfaceHeight:@(target_height),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfaceBytesPerRow:@(row),(id)kIOSurfaceAllocSize:@(allocation),(id)kIOSurfacePixelFormat:@((uint32_t)0x52474241)};
 IOSurfaceRef surface=IOSurfaceCreate((__bridge CFDictionaryRef)props);if(!surface)return 11;
 if(IOSurfaceGetBytesPerRow(surface)!=row||IOSurfaceGetAllocSize(surface)!=allocation)return 12;
 if(IOSurfaceLock(surface,0,nullptr))return 13;void *surface_base=IOSurfaceGetBaseAddress(surface);if(!surface_base||(uintptr_t(surface_base)&16383))return 14;
 std::memset(surface_base,0x5a,allocation);if(IOSurfaceUnlock(surface,0,nullptr))return 15;
 MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:target_width height:target_height mipmapped:NO];td.storageMode=MTLStorageModeShared;td.usage=MTLTextureUsageRenderTarget;
 id<MTLTexture> target=[device newTextureWithDescriptor:td iosurface:surface plane:0];if(!target)return 16;
 id<MTLBuffer> source=[device newBufferWithBytesNoCopy:surface_base length:allocation options:MTLResourceStorageModeShared deallocator:nil];id<MTLCommandQueue> queue=[device newCommandQueue];if(!source||!queue)return 17;
#if defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC)
 const uint32_t fg[4]={0xff0000ff,0xff00ff00,0xffff0000,0xff0000ff},bg[4]={0,0xffffffff,0,0xffffffff};
#else
 const uint32_t fg[4]={0xff0000ff,0xff00ff00,0xffff0000,0xffffffff},bg[4]={0xff000000,0xffff0000,0xff0000ff,0xff00ff00};
#endif
 std::puts("ACE6 DISPLAY BEGIN frames=4 render=Metal2Vulkan present=Metal-blit submit=driver-auto cpu-scanout-test-writes=0");
#if defined(ACE6_DISPLAY_PROOF_CHECKPOINT)
 uint64_t verified_hashes[4]{};
 unsigned verified_frames=0;
#endif
 for(unsigned frame=0;frame<4;++frame){@autoreleasepool{
  id<MTLCommandBuffer> draw=[queue commandBuffer];MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];pass.colorAttachments[0].texture=target;pass.colorAttachments[0].loadAction=MTLLoadActionClear;pass.colorAttachments[0].storeAction=MTLStoreActionStore;
  const uint32_t background=bg[frame],foreground=fg[frame];pass.colorAttachments[0].clearColor=MTLClearColorMake((background&255)/255.0,((background>>8)&255)/255.0,((background>>16)&255)/255.0,((background>>24)&255)/255.0);
  const float positions[6][2]={{-1,1},{0,1},{-1,0},{0,1},{0,0},{-1,0}};float colors[6][4];for(unsigned v=0;v<6;++v)for(unsigned c=0;c<4;++c)colors[v][c]=((foreground>>(c*8))&255)/255.0f;
  id<MTLRenderCommandEncoder> render=[draw renderCommandEncoderWithDescriptor:pass];if(!render)return 18;[render setRenderPipelineState:pipeline];[render setVertexBytes:positions length:sizeof positions atIndex:0];[render setVertexBytes:colors length:sizeof colors atIndex:1];[render drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[render endEncoding];if(!complete(draw))return 19;
  id<MTLCommandBuffer> present=[queue commandBuffer];id<MTLBlitCommandEncoder> blit=[present blitCommandEncoder];if(!blit)return 20;
#if defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC)
  [blit fillBuffer:scanout range:NSMakeRange(0,size_t(mode.visible_bytes)) value:uint8_t(background)];
  for(unsigned y=0;y<target_height;++y)
   [blit copyFromBuffer:source sourceOffset:size_t(y)*row toBuffer:scanout destinationOffset:size_t(origin_y+y)*mode.stride+size_t(origin_x)*4 size:row];
#else
  [blit copyFromBuffer:source sourceOffset:0 toBuffer:scanout destinationOffset:0 size:size_t(mode.visible_bytes)];
#endif
  [blit endEncoding];if(!complete(present))return 21;
  if(IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr))return 22;const auto *pixels=static_cast<const volatile uint32_t *>(IOSurfaceGetBaseAddress(surface));uint64_t hash=0xcbf29ce484222325ULL;
  for(unsigned y=0;y<mode.height;++y)for(unsigned x=0;x<mode.width;++x){const size_t n=size_t(y)*(mode.stride/4)+x;const uint32_t expected=x>=origin_x&&x-origin_x<target_width/2&&y>=origin_y&&y-origin_y<target_height/2?foreground:background,value=shown[n];
   const bool in_target=x>=origin_x&&x-origin_x<target_width&&y>=origin_y&&y-origin_y<target_height;
   const uint32_t surface_value=in_target?pixels[size_t(y-origin_y)*(row/4)+(x-origin_x)]:expected;
   if(surface_value!=expected||value!=expected){std::printf("ACE6 DISPLAY PIXEL MISMATCH frame=%u x=%u y=%u want=%x surface=%x scanout=%x\n",frame,x,y,expected,surface_value,value);return 23;}
   for(unsigned c=0;c<4;++c)hash=(hash^((value>>(c*8))&255))*0x100000001b3ULL;}
  for(size_t n=target_bytes/4;n<allocation/4;++n)if(pixels[n]!=0x5a5a5a5a)return 24;
  for(size_t n=0;n<tail_words;++n)if(shown[mode.visible_bytes/4+n]!=tail[n])return 25;
  if(IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr))return 26;
#if defined(ACE6_DISPLAY_PROOF_CHECKPOINT)
  verified_hashes[frame]=hash;++verified_frames;
#endif
  std::printf("ACE6 DISPLAY FRAME PASS frame=%u pixels=%llu foreground=%08x background=%08x fnv=%llx tail-words=%zu surface-guard=%zu\n",frame,(unsigned long long)mode.width*mode.height,foreground,background,(unsigned long long)hash,tail_words,allocation-target_bytes);sleep(2);
 }}
 char problem[1024]{};const auto notes=native_bridge_metal_first_problem(problem,sizeof problem);if(problem[0]||missing_calls){std::printf("ACE6 DISPLAY FRONTEND ERROR notes=%llu missing=%u text=%s\n",(unsigned long long)notes,missing_calls,problem);return 27;}
#if defined(ACE6_DISPLAY_PROOF_CHECKPOINT)
 /* Repeat measured results after startup traffic. Failures exit before this
  * bounded checkpoint; kernel lease/fence evidence remains independent. */
 if(verified_frames!=4)return 28;
 std::printf("ACE6 DISPLAY CHECKPOINT BEGIN sequence=%llu frames=%u\n",(unsigned long long)mode.sequence,verified_frames);
 std::printf("ACE6 DISPLAY LEASE sequence=%llu width=%u height=%u stride=%u visible=%llu mapped=%llu tail=%llu\n",(unsigned long long)mode.sequence,mode.width,mode.height,mode.stride,(unsigned long long)mode.visible_bytes,(unsigned long long)mode.bytes,(unsigned long long)(mode.bytes-mode.visible_bytes));
#if defined(ACE6_DISPLAY_FULL_SYSMEM_DIAGNOSTIC)
 std::printf("ACE6 DISPLAY FULL TARGET width=%u height=%u flags=%s process-only=1 driver-auto=1\n",target_width,target_height,getenv("TU_DEBUG"));
#elif defined(ACE6_DISPLAY_INSET_DIAGNOSTIC)
 std::puts("ACE6 DISPLAY SMALL TARGET width=64 height=64 origin-x=256 origin-y=512 background=GPU-fill placement=GPU-row-copy driver-auto=1");
#else
 std::puts("ACE6 DISPLAY SMALL TARGET width=64 height=64 background=GPU-fill placement=GPU-row-copy driver-auto=1");
#endif
 std::puts("ACE6 DISPLAY BEGIN frames=4 render=Metal2Vulkan present=Metal-blit submit=driver-auto cpu-scanout-test-writes=0");
 for(unsigned frame=0;frame<verified_frames;++frame)
  std::printf("ACE6 DISPLAY FRAME PASS frame=%u pixels=%llu foreground=%08x background=%08x fnv=%llx tail-words=%zu surface-guard=%zu\n",frame,(unsigned long long)mode.width*mode.height,fg[frame],bg[frame],(unsigned long long)verified_hashes[frame],tail_words,allocation-target_bytes);
 std::printf("ACE6 DISPLAY CHECKPOINT END sequence=%llu frames=%u\n",(unsigned long long)mode.sequence,verified_frames);
#endif
#if defined(ACE6_DISPLAY_FULL_SYSMEM_DIAGNOSTIC)
 std::puts("ACE6 DISPLAY FULL PASS; four full-resolution Metal frames automatically GPU-blitted to firmware scanout; kernel restoration pending process exit");
#elif defined(ACE6_DISPLAY_SMALL_TARGET_DIAGNOSTIC)
 std::puts("ACE6 DISPLAY SMALL PASS; four 64x64 Metal frames with GPU background fill and row copies; kernel restoration pending process exit");
#else
 std::puts("ACE6 DISPLAY PASS; four Metal-rendered frames GPU-blitted to firmware scanout; kernel restoration pending process exit");
#endif
 return 0;
}
int main(){setvbuf(stdout,nullptr,_IONBF,0);if(geteuid())return 1;setenv("TU_DARWIN_SERVICE","Ace6NativeVmDiagnostic",1);setenv("TU_DARWIN_OPEN_TYPE","2",1);setenv("TU_DARWIN_BO_CACHE","0",1);setenv("MESA_SHADER_CACHE_DISABLE","true",1);setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL","1",1);
#if defined(ACE6_DISPLAY_FULL_SYSMEM_DIAGNOSTIC)
 setenv("TU_DEBUG","sysmem,noubwc,nocb",1);
#endif
#if defined(ACE6_DISPLAY_SYSMEM_DIAGNOSTIC)
 /* Per-process isolation of presentation from GMEM descriptor support.
  * Production/default rendering policy and driver grammar remain unchanged. */
 setenv("TU_DEBUG","sysmem",1);std::puts("ACE6 DISPLAY DIAGNOSTIC render-mode=sysmem process-only=1 driver-auto=1");
#endif
 for(unsigned n=0;;++n){io_service_t s=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(s){IOObjectRelease(s);break;}if(n==600)return 2;usleep(100000);}
 int status=0;@autoreleasepool{status=run();}if(status)std::printf("ACE6 DISPLAY FAILED stage=%d\n",status);_exit(status);
}
