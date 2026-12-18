/* 23G90 Settings asks Sharing synchronously before showing the Wi-Fi password sheet. */
#include <dlfcn.h>
#include <net/if.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

static int32_t (*original_availability)(id, SEL);

static int32_t
sharing_availability(id service, SEL selector)
{
    /* Follow K90's awdl0 availability check (inject_sb26_airdrop.inc). */
    if (if_nametoindex("awdl0") != 0) {
        return original_availability(service, selector);
    }

    /* Sharing returns 1 after its ten-second timeout. WiFiKit treats 0 as available. */
    char message[] = "ace6-wifi: nearby password sharing unavailable, using manual entry";
    sysctlbyname("kern.annibale.say", NULL, NULL, message, sizeof(message));
    return 1;
}

__attribute__((constructor)) static void
wifi_settings_init(void)
{
    if (strcmp(getprogname(), "Preferences") != 0) {
        return;
    }
    Class service = objc_getClass("SFPasswordSharingService");
    if (!service) {
        /* WiFiKit can be loaded later, when Settings opens the network list. */
        dlopen("/System/Library/PrivateFrameworks/Sharing.framework/Sharing", RTLD_LAZY | RTLD_LOCAL);
        service = objc_getClass("SFPasswordSharingService");
    }
    Method method = class_getClassMethod(service, sel_registerName("passwordSharingAvailability"));
    if (!method || method_getNumberOfArguments(method) != 2) {
        return;
    }
    char type[8];
    method_getReturnType(method, type, sizeof(type));
    if (strcmp(type, "i") != 0 && strcmp(type, "I") != 0) {
        return;
    }
    original_availability = (int32_t (*)(id, SEL))method_getImplementation(method);
    method_setImplementation(method, (IMP)sharing_availability);
}
