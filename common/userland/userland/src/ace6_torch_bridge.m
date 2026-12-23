/* The 23G90 FigFlashlight consumer of the K90 kernel torch ABI. */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int torch_fd = -1;
static uintptr_t cache_slide;
static id torch_vendor;
static id (*original_shared_vendor)(id, SEL);

static int
set_level(uint32_t level)
{
	ssize_t result;
	do {
		result = write(torch_fd, &level, sizeof(level));
	} while (result == -1 && errno == EINTR);
	return result == sizeof(level) ? 0 : -EIO;
}

@interface Ace6FlashlightStream : NSObject
- (NSDictionary *)supportedProperties;
- (int)setProperty:(id)key value:(id)value;
@end

@implementation Ace6FlashlightStream
- (NSDictionary *)supportedProperties
{
	return @{};
}

- (int)setProperty:(id)key value:(id)value
{
	if (![key isEqual:@"TorchLevel"]) {
		return -ENOTSUP;
	}
	if (value == nil) {
		return set_level(0);
	}
	if (![value isKindOfClass:[NSNumber class]]) {
		return -EINVAL;
	}
	double level = [value doubleValue];
	if (!isfinite(level) || level < 0 || level > 1) {
		return -EINVAL;
	}
	return set_level((uint32_t)(level * 1000 + 0.5));
}
@end

@interface Ace6FlashlightDevice : NSObject
@end

@implementation Ace6FlashlightDevice
@end

@interface Ace6FlashlightVendor : NSObject
- (BOOL)isActiveDefaultDeviceAvailableToFlashlight:(uintptr_t)client;
- (int)registerClientWithPID:(int)pid clientDescription:(id)description clientPriority:(int)priority
    canStealFromClientsWithSamePriority:(BOOL)steal deviceSharingWithOtherClientsAllowed:(BOOL)share
    clientType:(int)type deviceAvailabilityChangedHandler:(id)handler;
- (id)copyDeviceForClient:(int)client informClientWhenDeviceAvailableAgain:(BOOL)inform error:(int *)error;
- (id)copyStreamWithoutControlFromDevice:(id)device position:(int)position deviceType:(int)type error:(int *)error;
- (void)takeBackDevice:(id)device forClient:(int)client informClientWhenDeviceAvailableAgain:(BOOL)inform
    prefersDeviceInvalidatedImmediately:(BOOL)immediately;
@end

@implementation Ace6FlashlightVendor
- (BOOL)isActiveDefaultDeviceAvailableToFlashlight:(__unused uintptr_t)client
{
	uint32_t level;
	return read(torch_fd, &level, sizeof(level)) == sizeof(level);
}

- (int)registerClientWithPID:(__unused int)pid clientDescription:(__unused id)description
    clientPriority:(__unused int)priority canStealFromClientsWithSamePriority:(__unused BOOL)steal
    deviceSharingWithOtherClientsAllowed:(__unused BOOL)share clientType:(__unused int)type
    deviceAvailabilityChangedHandler:(__unused id)handler
{
	return 1;
}

- (id)copyDeviceForClient:(int)client informClientWhenDeviceAvailableAgain:(__unused BOOL)inform error:(int *)error
{
	BOOL available = client == 1 && [self isActiveDefaultDeviceAvailableToFlashlight:0];
	if (error != NULL) {
		*error = available ? 0 : -ENODEV;
	}
	return available ? [Ace6FlashlightDevice new] : nil;
}

- (id)copyStreamWithoutControlFromDevice:(id)device position:(int)position deviceType:(int)type error:(int *)error
{
	BOOL valid = [device isKindOfClass:[Ace6FlashlightDevice class]] && position == 1 && type == 2;
	if (error != NULL) {
		*error = valid ? 0 : -ENODEV;
	}
	return valid ? [Ace6FlashlightStream new] : nil;
}

- (void)takeBackDevice:(id)device forClient:(int)client informClientWhenDeviceAvailableAgain:(__unused BOOL)inform
    prefersDeviceInvalidatedImmediately:(__unused BOOL)immediately
{
	if (client == 1 && [device isKindOfClass:[Ace6FlashlightDevice class]]) {
		(void)set_level(0);
	}
}
@end

static id
shared_vendor(id self, SEL selector)
{
	uintptr_t caller = (uintptr_t)ptrauth_strip(__builtin_return_address(0), ptrauth_key_return_address) - cache_slide;
	switch (caller) {
	case 0x1aead4040: /* flashlight_IsAvailable */
	case 0x1aead4320: /* flashlight_NotifyForCurrentState */
	case 0x1aead4430: /* flashlight_setupDevice */
	case 0x1aead458c: /* request the device */
	case 0x1aead45b0: /* request the stream */
	case 0x1aead45d8: /* release the device on setup failure */
	case 0x1ae986184: /* flashlight_teardownDevice */
		return torch_vendor;
	default:
		return original_shared_vendor(self, selector);
	}
}

static bool
matching_capture_image(const void *implementation)
{
	static const uint8_t uuid[] = {
		0x3e, 0x1d, 0x7c, 0xb2, 0xf1, 0x9e, 0x37, 0xb5,
		0x85, 0x3e, 0x6d, 0x00, 0x7a, 0x21, 0x85, 0x07,
	};
	Dl_info image;
	if (dladdr(implementation, &image) == 0) {
		return false;
	}
	const struct mach_header_64 *header = image.dli_fbase;
	if (header == NULL || header->magic != MH_MAGIC_64) {
		return false;
	}
	const struct load_command *command = (const void *)(header + 1);
	for (uint32_t index = 0; index < header->ncmds; index++) {
		if (command->cmd == LC_UUID && command->cmdsize == sizeof(struct uuid_command)) {
			const struct uuid_command *found = (const void *)command;
			return memcmp(found->uuid, uuid, sizeof(uuid)) == 0;
		}
		command = (const void *)((const char *)command + command->cmdsize);
	}
	return false;
}

__attribute__((constructor)) static void
ace6_flashlight_start(void)
{
	const char *name = getprogname();
	if (name == NULL || (strcmp(name, "cameracaptured") != 0 && strcmp(name, "mediaserverd") != 0) ||
	    access("/dev/hakios-camera", F_OK) == 0 || access("/dev/annibale-camera", F_OK) == 0) {
		return;
	}
	int device = open("/dev/hakios-torch", O_RDWR | O_CLOEXEC);
	if (device < 0) {
		return;
	}
	void *capture = dlopen("/System/Library/PrivateFrameworks/CMCapture.framework/CMCapture", RTLD_LAZY | RTLD_LOCAL);
	Class vendor = capture ? objc_getClass("BWFigCaptureDeviceVendor") : Nil;
	Method method = class_getClassMethod(vendor, sel_registerName("sharedCaptureDeviceVendor"));
	IMP original = method == NULL ? NULL : method_getImplementation(method);
	const void *address = ptrauth_strip(original, ptrauth_key_function_pointer);
	if (address == NULL || !matching_capture_image(address)) {
		close(device);
		if (capture != NULL) {
			dlclose(capture);
		}
		return;
	}
	torch_fd = device;
	torch_vendor = [Ace6FlashlightVendor new];
	cache_slide = (uintptr_t)address - 0x1ae95db44;
	original_shared_vendor = (id (*)(id, SEL))original;
	method_setImplementation(method, (IMP)shared_vendor);
}
