/* SPDX-License-Identifier: MIT */
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <stdio.h>

int main(void)
{
    @autoreleasepool {
        MTLTextureDescriptor *descriptor =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                              width:64
                                                             height:64
                                                          mipmapped:NO];
        Class device_class = objc_lookUpClass("_MTLDevice");
        if (!descriptor || !device_class) {
            fprintf(stderr, "ACE6 METAL ABI FAILED descriptor=%d device-class=%d\n",
                    descriptor != nil, device_class != Nil);
            return 1;
        }
        printf("ACE6 METAL ABI PASS device-bytes=%zu texture=%lux%lu\n",
               class_getInstanceSize(device_class), (unsigned long)descriptor.width,
               (unsigned long)descriptor.height);
    }
    return 0;
}
