#import "Installer.h"
#include <stdio.h>
#include <unistd.h>

int
main(int argc, char **argv)
{
    @autoreleasepool {
        NSString *command = argc > 1 ? [NSString stringWithUTF8String:argv[1]] : nil;
        NSString *argument = argc == 3 ? [NSString stringWithUTF8String:argv[2]] : nil;
        NSError *error = nil;
        BOOL success;
        BOOL registerManager = argc == 2 && [command isEqualToString:@"register"];
        if (registerManager && geteuid() == 0) {
            success = IPARegisterManager(&error);
        } else if (argc == 2 && [command isEqualToString:@"list"]) {
            for (NSString *identifier in IPAInstalled()) {
                puts(identifier.UTF8String);
            }
            return 0;
        } else if (argument && [command isEqualToString:@"install"]) {
            NSString *identifier = IPAInstall([NSURL fileURLWithPath:argument], &error);
            success = identifier != nil;
            if (success) {
                printf("Installed %s\n", identifier.UTF8String);
            }
        } else if (argument && [command isEqualToString:@"open"]) {
            success = IPAOpen(argument, &error);
        } else if (argument && [command isEqualToString:@"remove"]) {
            success = IPARemove(argument, &error);
        } else {
            puts("usage: ipa-installer list | install FILE | open BUNDLE_ID | remove BUNDLE_ID");
            return 2;
        }
        if (!success) {
            fprintf(stderr, "ipa-installer: %s (%s:%ld)\n", error.localizedDescription.UTF8String ?: "operation failed",
                error.domain.UTF8String ?: "unknown", (long)error.code);
        } else if (registerManager) {
            puts("ipa-installer: manager registered");
        }
        return success ? 0 : 1;
    }
}
