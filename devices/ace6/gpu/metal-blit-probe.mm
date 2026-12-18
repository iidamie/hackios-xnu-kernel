// SPDX-License-Identifier: MIT
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurfaceObjC.h>
#import <IOKit/IOKitLib.h>
#import <dispatch/dispatch.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if ACE6_SYSTEM_METAL_PROBE
#include <dlfcn.h>
#include "SystemMetalDiscovery.h"
#else
#include "NativeBridgeMetalFrontend.h"
#endif

static int fail(const char *stage, const char *test = "BLIT") {
    fprintf(stderr, "ACE6 METAL %s FAIL stage=%s\n", test, stage);
    return 1;
}

static int submit(id<MTLCommandBuffer> commands, const char *test) {
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    [commands addCompletedHandler:^(__unused id<MTLCommandBuffer> completed) {
        dispatch_semaphore_signal(finished);
    }];
    [commands commit];
    if (dispatch_semaphore_wait(finished, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)))
        return fail("completion-timeout", test);
    if (commands.status != MTLCommandBufferStatusCompleted) {
        fprintf(stderr, "ACE6 METAL %s status=%lu error=%s\n", test,
                (unsigned long)commands.status, commands.error.description.UTF8String ?: "");
        return fail("completion-status", test);
    }
    return 0;
}

static int surfaceBlit(id<MTLDevice> device, id<MTLCommandQueue> queue) {
    constexpr char test[] = "IOSURFACE";
    constexpr NSUInteger width = 64;
    constexpr NSUInteger height = 64;
    constexpr NSUInteger rowBytes = width * sizeof(uint32_t);
    constexpr NSUInteger bytes = rowBytes * height;
    constexpr uint32_t bgra = 0x42475241;
    IOSurface *surface = [[IOSurface alloc] initWithProperties:@{
        IOSurfacePropertyKeyWidth: @(width),
        IOSurfacePropertyKeyHeight: @(height),
        IOSurfacePropertyKeyBytesPerElement: @(sizeof(uint32_t)),
        IOSurfacePropertyKeyBytesPerRow: @(rowBytes),
        IOSurfacePropertyKeyPixelFormat: @(bgra),
    }];
    if (!surface || !surface.baseAddress || surface.bytesPerRow != rowBytes ||
        surface.allocationSize < static_cast<NSInteger>(bytes))
        return fail("surface-layout", test);
    if ([surface lockWithOptions:0 seed:nullptr] != KERN_SUCCESS)
        return fail("surface-init-lock", test);
    memset(surface.baseAddress, 0, bytes);
    if ([surface unlockWithOptions:0 seed:nullptr] != KERN_SUCCESS)
        return fail("surface-init-unlock", test);

    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:width
                                                                                        height:height
                                                                                     mipmapped:NO];
    descriptor.storageMode = MTLStorageModeShared;
    id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor
                                                  iosurface:(__bridge IOSurfaceRef)surface plane:0];
    if (!texture)
        return fail("texture-import", test);
    id<MTLBuffer> upload = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    id<MTLBuffer> download = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (!upload || !download || !upload.contents || !download.contents)
        return fail("staging-buffers", test);
    auto *pixels = static_cast<uint32_t *>(upload.contents);
    for (NSUInteger i = 0; i < width * height; ++i)
        pixels[i] = 0xff800000u | (static_cast<uint32_t>(i) << 4);
    memset(download.contents, 0, bytes);

    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    if (!blit)
        return fail("encoder", test);
    const MTLSize size = MTLSizeMake(width, height, 1);
    const MTLOrigin origin = MTLOriginMake(0, 0, 0);
    [blit copyFromBuffer:upload sourceOffset:0 sourceBytesPerRow:rowBytes sourceBytesPerImage:bytes
              sourceSize:size toTexture:texture destinationSlice:0 destinationLevel:0 destinationOrigin:origin];
    [blit copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:size
                 toBuffer:download destinationOffset:0 destinationBytesPerRow:rowBytes destinationBytesPerImage:bytes];
    [blit endEncoding];
    if (int status = submit(commands, test))
        return status;

    if ([surface lockWithOptions:kIOSurfaceLockReadOnly seed:nullptr] != KERN_SUCCESS)
        return fail("surface-readback-lock", test);
    const bool matches = memcmp(surface.baseAddress, pixels, bytes) == 0;
    if ([surface unlockWithOptions:kIOSurfaceLockReadOnly seed:nullptr] != KERN_SUCCESS)
        return fail("surface-readback-unlock", test);
    if (!matches)
        return fail("surface-readback", test);
    if (memcmp(download.contents, pixels, bytes) != 0)
        return fail("buffer-readback", test);
    printf("ACE6 METAL %s PASS id=%u width=%lu height=%lu bytes=%lu\n", test, surface.surfaceID,
           (unsigned long)width, (unsigned long)height, (unsigned long)bytes);
    return 0;
}

#if ACE6_SYSTEM_METAL_PROBE
static int quartzCoreLibrary(id<MTLDevice> device) {
    NSString *path = @"/System/Library/Frameworks/QuartzCore.framework/default.metallib";
    NSError *error = nil;
    id<MTLLibrary> library = [device newLibraryWithFile:path error:&error];
    if (!library.functionNames.count) {
        fprintf(stderr, "ACE6 QUARTZCORE METALLIB FAIL path=%s error=%s\n",
                path.UTF8String, error.description.UTF8String ?: "");
        return 1;
    }
    printf("ACE6 QUARTZCORE METALLIB PASS functions=%lu\n", (unsigned long)library.functionNames.count);
    return 0;
}
#else
static void missing(const char *className, const char *selector) {
    fprintf(stderr, "ACE6 METAL BLIT MISSING class=%s selector=%s\n", className, selector);
}

static id<MTLDevice> directDevice() {
    constexpr char serviceClass[] = "Ace6NativeVmDiagnosticService";
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(serviceClass));
    if (!service)
        return nil;
    uint64_t registry = 0;
    kern_return_t result = IORegistryEntryGetRegistryEntryID(service, &registry);
    IOObjectRelease(service);
    if (result != KERN_SUCCESS || !registry)
        return nil;

    setenv("TU_DARWIN_SERVICE", serviceClass, 1);
    setenv("TU_DARWIN_OPEN_TYPE", "2", 1);
    setenv("TU_DARWIN_BO_CACHE", "0", 1);
    setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
    setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL", "1", 1);
    return native_bridge_metal_open("/hakios/lib/libvulkan_freedreno.dylib",
                                    "/tmp/ace6-m2v-cache", registry, missing);
}
#endif

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    @autoreleasepool {
        Class base = objc_getClass("_MTLDevice");
        if (!base || class_getInstanceSize(base) != 656)
            return fail("metal-abi");

#if ACE6_SYSTEM_METAL_PROBE
        id<MTLDevice> device = ace6_system_metal_device();
        constexpr char sourceKind[] = "system";
#else
        id<MTLDevice> device = directDevice();
        constexpr char sourceKind[] = "direct";
#endif
        if (!device)
            return fail(sourceKind);
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (!queue)
            return fail("queue");

        const NSUInteger bytes = 4096;
        const uint8_t pattern = 0x5a;
        id<MTLBuffer> source = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        id<MTLBuffer> target = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        if (!source || !target || !source.contents || !target.contents)
            return fail("buffers");
        memset(source.contents, 0, bytes);
        memset(target.contents, 0, bytes);

        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        if (!blit)
            return fail("encoder");
        [blit fillBuffer:source range:NSMakeRange(0, bytes) value:pattern];
        [blit copyFromBuffer:source sourceOffset:0 toBuffer:target destinationOffset:0 size:bytes];
        [blit endEncoding];
        if (int status = submit(commands, "BLIT"))
            return status;
        const auto *filled = static_cast<const uint8_t *>(source.contents);
        const auto *copied = static_cast<const uint8_t *>(target.contents);
        for (NSUInteger offset = 0; offset < bytes; ++offset) {
            if (filled[offset] != pattern || copied[offset] != pattern)
                return fail("readback");
        }
        printf("ACE6 METAL BLIT PASS registry=%llu bytes=%lu pattern=%02x source=%s\n",
               (unsigned long long)device.registryID, (unsigned long)bytes, (unsigned)pattern,
               sourceKind);
        fflush(stdout);
        const int surfaceStatus = surfaceBlit(device, queue);
#if ACE6_SYSTEM_METAL_PROBE
        const int libraryStatus = quartzCoreLibrary(device);
        return surfaceStatus ? surfaceStatus : libraryStatus;
#else
        return surfaceStatus;
#endif
    }
}
