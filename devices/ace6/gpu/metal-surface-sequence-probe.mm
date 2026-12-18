#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurfaceRef.h>
#include <IOKit/IOKitLib.h>
#include <objc/runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <mach/mach_time.h>
#include <atomic>
#include "NativeBridgeMetalFrontend.h"
#include "bridge/NativeMetalObjects.h"
static unsigned missing_calls;
static void missing(const char *c,const char *m){++missing_calls;std::printf("ACE6 METAL FRONTEND MISSING class=%s selector=%s\n",c,m);}
static int run(){
 Class base=objc_getClass("_MTLDevice");const size_t bytes=base?class_getInstanceSize(base):0;
 std::printf("ACE6 METAL FRONTEND ABI bytes=%zu expected=528\n",bytes);if(bytes!=528)return 1;
 id<MTLDevice> device=native_bridge_metal_open("/redwood/lib/libvulkan_freedreno.dylib","/tmp/ace6-m2v-cache",0,missing);
 if(!device||![[device name] containsString:@"830"]||![device conformsToProtocol:@protocol(MTLDevice)])return 2;
 std::printf("ACE6 METAL FRONTEND DEVICE class=%s name=%s\n",object_getClassName(device),[[device name] UTF8String]);

 size_t air_bytes=0;const void *air=nmb_fixture_air(&air_bytes);id<MTLLibrary> library=native_bridge_metal_library_with_air(air,air_bytes);if(!library)return 20;
 MTLRenderPipelineDescriptor *pd=[MTLRenderPipelineDescriptor new];pd.vertexFunction=[library newFunctionWithName:@"colored_vertex"];pd.fragmentFunction=[library newFunctionWithName:@"colored_fragment"];pd.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
 NSError *error=nil;id<MTLRenderPipelineState> state=[device newRenderPipelineStateWithDescriptor:pd error:&error];if(!state){std::printf("ACE6 METAL DRAW PIPELINE ERROR %s\n",[[error description] UTF8String]);return 21;}
 std::printf("ACE6 METAL DRAW PIPELINE PASS air-bytes=%zu vertex=1 fragment=1\n",air_bytes);
 MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:64 mipmapped:NO];td.storageMode=MTLStorageModeShared;td.usage=MTLTextureUsageRenderTarget;
 NSDictionary *properties=@{(id)kIOSurfaceWidth:@64,(id)kIOSurfaceHeight:@64,(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfaceBytesPerRow:@256,(id)kIOSurfaceAllocSize:@32768,(id)kIOSurfacePixelFormat:@((uint32_t)0x52474241)};
 IOSurfaceRef surface=IOSurfaceCreate((__bridge CFDictionaryRef)properties);if(!surface)return 23;const size_t row=IOSurfaceGetBytesPerRow(surface),allocation=IOSurfaceGetAllocSize(surface);
 if(IOSurfaceGetWidth(surface)!=64||IOSurfaceGetHeight(surface)!=64||row<256||(row&3)||allocation<row*64||allocation>1048576)return 24;
 if(IOSurfaceLock(surface,0,nullptr)!=kIOReturnSuccess)return 25;void *surface_base=IOSurfaceGetBaseAddress(surface);if(!surface_base||((uintptr_t)surface_base&16383))return 26;std::memset(surface_base,0x5a,allocation);if(IOSurfaceUnlock(surface,0,nullptr)!=kIOReturnSuccess)return 27;
 std::printf("ACE6 SURFACE LAYOUT width=64 height=64 row=%zu bytes=%zu guard=%zu\n",row,allocation,allocation-16384);
 id<MTLTexture> target=[device newTextureWithDescriptor:td iosurface:surface plane:0];if(!target||target.iosurface!=surface)return 28;
 id<MTLCommandQueue> queue=[device newCommandQueue];if(!queue)return 32;
 const unsigned char foreground[8][4]={{255,51,0,255},{255,0,255,255},{255,255,255,255},{255,255,0,255},{0,255,255,255},{0,255,0,255},{0,0,255,255},{255,0,0,255}};
 const unsigned char background[8][4]={{0,0,255,255},{0,255,0,255},{255,0,0,255},{0,255,255,255},{255,0,255,255},{255,255,255,255},{255,255,0,255},{0,0,0,255}};
 std::puts("ACE6 SURFACE SEQUENCE BEGIN frames=8 surfaces=1 textures=1 cpu-pixel-writes=0");
 for(unsigned frame=0;frame<8;++frame){@autoreleasepool{
 const unsigned quadrant=frame%4;const auto *fg=foreground[frame],*bg=background[frame];
 id<MTLCommandBuffer> command=[queue commandBuffer];if(!command)return 33;
 MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];pass.colorAttachments[0].texture=target;pass.colorAttachments[0].loadAction=MTLLoadActionClear;pass.colorAttachments[0].storeAction=MTLStoreActionStore;pass.colorAttachments[0].clearColor=MTLClearColorMake(bg[0]/255.0,bg[1]/255.0,bg[2]/255.0,bg[3]/255.0);
 const float left=(quadrant&1)?0.0f:-1.0f,right=left+1.0f,top=(quadrant&2)?0.0f:1.0f,bottom=top-1.0f;
 const float positions[6][2]={{left,top},{right,top},{left,bottom},{right,top},{right,bottom},{left,bottom}};float colors[6][4];for(unsigned v=0;v<6;++v)for(unsigned c=0;c<4;++c)colors[v][c]=fg[c]/255.0f;
 id<MTLRenderCommandEncoder> render=[command renderCommandEncoderWithDescriptor:pass];if(!render)return 24;[render setRenderPipelineState:state];[render setVertexBytes:positions length:sizeof positions atIndex:0];[render setVertexBytes:colors length:sizeof colors atIndex:1];[render drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[render endEncoding];
 [command commit];
 mach_timebase_info_data_t tb{};mach_timebase_info(&tb);const uint64_t began=mach_absolute_time();for(;;){const auto status=command.status;if(status==MTLCommandBufferStatusCompleted)break;if(status==MTLCommandBufferStatusError){std::printf("ACE6 METAL DRAW ERROR %s\n",[[command.error description] UTF8String]);return 26;}if((mach_absolute_time()-began)*tb.numer/tb.denom>30000000000ULL)return 27;usleep(1000);}
 if(IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr)!=kIOReturnSuccess)return 29;const auto *out=static_cast<const volatile unsigned char *>(IOSurfaceGetBaseAddress(surface));uint64_t hash=0xcbf29ce484222325ULL;
 for(size_t n=0;n<allocation;++n){const size_t y=n/row,x=(n%row)/4,channel=n&3;unsigned expected=0x5a;if(y<64&&n%row<256){const bool inside=(x>=32)==bool(quadrant&1)&&(y>=32)==bool(quadrant&2);expected=(inside?fg:bg)[channel];}const unsigned value=out[n];if(value!=expected){std::printf("ACE6 SURFACE SEQUENCE MISMATCH frame=%u offset=%zu expected=%x actual=%x\n",frame,n,expected,value);return 30;}hash=(hash^value)*0x100000001b3ULL;}
 if(IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr)!=kIOReturnSuccess)return 31;
 std::printf("ACE6 SURFACE FRAME PASS frame=%u quadrant=%u foreground=%02x%02x%02x%02x background=%02x%02x%02x%02x pixels=4096 colored=1024 clear=3072 row=%zu bytes=%zu guard=%zu fnv=%llx status=%lu\n",frame,quadrant,fg[0],fg[1],fg[2],fg[3],bg[0],bg[1],bg[2],bg[3],row,allocation,allocation-16384,(unsigned long long)hash,(unsigned long)command.status);
 }}
 std::puts("ACE6 SURFACE SEQUENCE END frames=8 surfaces=1 textures=1 pixel-checks=32768 cpu-pixel-writes=0");
 target=nil;CFRelease(surface);native_bridge_metal_trim_surface_imports();
 char problem[1024]{};const uint64_t problems=native_bridge_metal_first_problem(problem,sizeof problem);if(problem[0]||missing_calls){std::printf("ACE6 METAL FRONTEND PROBLEM count=%llu text=%s\n",(unsigned long long)problems,problem);return 8;}
 std::printf("ACE6 METAL FRONTEND DIAGNOSTICS notes=%llu real-error=0 missing=%u\n",(unsigned long long)problems,missing_calls);
 return 0;
}
int main(){setvbuf(stdout,nullptr,_IONBF,0);if(geteuid())return 1;setenv("TU_DARWIN_SERVICE","Ace6NativeVmDiagnostic",1);setenv("TU_DARWIN_OPEN_TYPE","2",1);setenv("TU_DARWIN_BO_CACHE","0",1);setenv("MESA_SHADER_CACHE_DISABLE","true",1);setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL","1",1);
 for(unsigned n=0;;++n){io_service_t service=IOServiceGetMatchingService(MACH_PORT_NULL,IOServiceNameMatching("Ace6NativeVmDiagnostic"));if(service){IOObjectRelease(service);break;}if(n==600)return 2;usleep(100000);}
 int status=0;@autoreleasepool{status=run();}if(status)std::printf("ACE6 IOSURFACE SEQUENCE FAILED stage=%d\n",status);else std::puts("ACE6 IOSURFACE SEQUENCE PASS; eight changing frames on one shared surface and texture; process exit follows.");_exit(status);
}
