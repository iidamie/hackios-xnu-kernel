// SPDX-License-Identifier: MIT
#pragma once
#ifdef __OBJC__
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
// NBSharedEvent in the pinned frontend implements this method on iOS16 too.
// This declares its message ABI for the frontend self-check; it does not add
// a method to Apple's NSObject or claim that an arbitrary MTLSharedEvent has it.
@protocol NativeMetalSharedEventWait <NSObject>
- (BOOL)waitUntilSignaledValue:(uint64_t)value timeoutMS:(uint64_t)milliseconds;
@end
#endif
