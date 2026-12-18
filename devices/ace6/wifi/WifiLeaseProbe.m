/* Launch only from a RAM qualification image with an ephemeral WPA2 profile. */
#import <Foundation/Foundation.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <arpa/inet.h>
#include <dlfcn.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static CFPropertyListRef (*copy_value)(SCDynamicStoreRef, CFStringRef);
static CFArrayRef (*copy_keys)(SCDynamicStoreRef, CFStringRef);
static SCDynamicStoreRef (*create_store)(CFAllocatorRef, CFStringRef, SCDynamicStoreCallBack, SCDynamicStoreContext *);
static CFDictionaryRef (*copy_dhcp)(SCDynamicStoreRef, CFStringRef);
static CFDataRef (*dhcp_option)(CFDictionaryRef, uint8_t);

/* Match the PLQ110 CoreWiFi test's scan and association calls. */
@interface NSObject (CoreWiFi)
- (instancetype)initWithInterfaceName:(NSString *)name;
- (void)activate;
- (NSData *)SSID;
- (NSString *)networkName;
- (void)setSSID:(NSString *)ssid;
- (void)performScanWithParameters:(id)parameters reply:(void (^)(NSError *, id))reply;
- (instancetype)initWithScanResult:(id)result;
- (void)setScanResult:(id)result;
- (void)setPassword:(NSString *)password;
- (void)setUserInitiated:(BOOL)userInitiated;
- (void)setRememberUponSuccessfulAssociation:(BOOL)remember;
- (void)associateWithParameters:(id)parameters reply:(void (^)(NSError *))reply;
@end

static id
matching_network(id results, NSString *ssid)
{
    if (!ssid.length) {
        return nil;
    }
    NSData *ssidBytes = [ssid dataUsingEncoding:NSUTF8StringEncoding];
    for (id result in results) {
        if (([result respondsToSelector:@selector(networkName)] && [ssid isEqual:[result networkName]]) ||
            ([result respondsToSelector:@selector(SSID)] && [ssidBytes isEqual:[result SSID]])) {
            return result;
        }
    }
    return nil;
}

static void
scan_networks(id interface, NSString *ssid, void (^completion)(id))
{
    id parameters = [NSClassFromString(@"CWFScanParameters") new];
    if (!parameters) {
        puts("ace6-wifi-test: CoreWiFi scan parameters unavailable");
        completion(nil);
        return;
    }
    if (ssid && ![parameters respondsToSelector:@selector(setSSID:)]) {
        completion(nil);
        return;
    }
    if (ssid) {
        [parameters setSSID:ssid];
    }
    [interface performScanWithParameters:parameters reply:^(NSError *error, id results) {
        if (error) {
            printf("ace6-wifi-test: CoreWiFi scan failed (%ld)\n", (long)error.code);
            completion(nil);
            return;
        }
        printf("ace6-wifi-test: CoreWiFi %s scan result count=%lu\n", ssid ? "directed" : "full",
            (unsigned long)[results count]);
        completion(results);
    }];
}

static void
join_network(id interface, NSString *ssid, NSString *fallback, NSString *password, void (^completion)(BOOL))
{
    void (^associate)(id, BOOL) = ^(id selected, BOOL preferred) {
        if (!selected) {
            puts("ace6-wifi-test: requested network absent from CoreWiFi results");
            completion(NO);
            return;
        }
        id association = [NSClassFromString(@"CWFAssocParameters") alloc];
        if ([association respondsToSelector:@selector(initWithScanResult:)]) {
            association = [association initWithScanResult:selected];
        } else {
            association = [association init];
            if ([association respondsToSelector:@selector(setScanResult:)]) {
                [association setScanResult:selected];
            } else {
                association = nil;
            }
        }
        if (![association respondsToSelector:@selector(setPassword:)] ||
            ![association respondsToSelector:@selector(setRememberUponSuccessfulAssociation:)]) {
            puts("ace6-wifi-test: CoreWiFi association parameters unavailable");
            completion(NO);
            return;
        }
        [association setPassword:password];
        if ([association respondsToSelector:@selector(setUserInitiated:)]) {
            [association setUserInitiated:YES];
        }
        [association setRememberUponSuccessfulAssociation:NO];
        puts(preferred ? "ace6-wifi-test: CoreWiFi associating with preferred network" :
            "ace6-wifi-test: CoreWiFi associating with fallback network");
        [interface associateWithParameters:association reply:^(NSError *failure) {
            printf("ace6-wifi-test: CoreWiFi association result=%ld\n", (long)failure.code);
            completion(failure == nil);
        }];
    };
    scan_networks(interface, ssid, ^(id results) {
        id preferred = matching_network(results, ssid);
        if (preferred) {
            associate(preferred, YES);
            return;
        }
        scan_networks(interface, nil, ^(id all) {
            id match = matching_network(all, ssid);
            associate(match ?: matching_network(all, fallback), match != nil);
        });
    });
}

static bool
have_dhcp(void)
{
    CFDictionaryRef ipv4 = copy_value(NULL, CFSTR("State:/Network/Global/IPv4"));
    if (!ipv4) {
        return false;
    }
    CFStringRef service = CFDictionaryGetValue(ipv4, CFSTR("PrimaryService"));
    CFStringRef interface = CFDictionaryGetValue(ipv4, CFSTR("PrimaryInterface"));
    CFDictionaryRef lease = service && interface && CFEqual(interface, CFSTR("en0")) ?
        copy_dhcp(NULL, service) : NULL;
    CFDataRef server = lease ? dhcp_option(lease, 54) : NULL;
    bool valid = server && CFDataGetLength(server) == sizeof(struct in_addr);
    if (lease) {
        CFRelease(lease);
    }
    CFRelease(ipv4);
    return valid;
}

static bool
have_en0_ipv4(void)
{
    struct ifaddrs *interfaces;
    if (getifaddrs(&interfaces) != 0) {
        return false;
    }
    bool ready = false;
    for (struct ifaddrs *ifa = interfaces; ifa; ifa = ifa->ifa_next) {
        if (strcmp(ifa->ifa_name, "en0") || !ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        uint32_t address = ntohl(((const struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr);
        ready = address != 0 && (address >> 16) != 0xa9fe;
        if (ready) {
            break;
        }
    }
    freeifaddrs(interfaces);
    return ready;
}

static bool
probe_http(void)
{
    const char host[] = "captive.apple.com";
    const char request[] = "GET /hotspot-detect.html HTTP/1.0\r\nHost: captive.apple.com\r\n\r\n";
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *address = NULL;
    int error = getaddrinfo(host, "80", &hints, &address);
    if (error) {
        printf("ace6-wifi-test: DNS failed (%d)\n", error);
        return false;
    }
    puts("ace6-wifi-test: DNS lookup completed");

    unsigned interface = if_nametoindex("en0");
    struct timeval timeout = { .tv_sec = 3 };
    bool success = false;
    for (const struct addrinfo *item = address; interface && item && !success; item = item->ai_next) {
        int fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
        if (fd < 0) {
            break;
        }
        if (!setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &interface, sizeof(interface)) &&
            !setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) &&
            !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) &&
            !connect(fd, item->ai_addr, item->ai_addrlen) &&
            send(fd, request, sizeof(request) - 1, 0) == sizeof(request) - 1) {
            char reply[2048];
            size_t used = 0;
            while (used < sizeof(reply) - 1) {
                ssize_t count = recv(fd, reply + used, sizeof(reply) - 1 - used, 0);
                if (count <= 0) {
                    break;
                }
                used += (size_t)count;
            }
            reply[used] = '\0';
            success = !strncmp(reply, "HTTP/1.", 7) && !strncmp(reply + 8, " 200 ", 5) &&
                strstr(reply, "<BODY>Success</BODY>");
        }
        close(fd);
    }
    freeaddrinfo(address);
    return success;
}

static int
run_test(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    puts("ace6-wifi-test: qualification job started");
    void *sc = dlopen("/System/Library/Frameworks/SystemConfiguration.framework/SystemConfiguration", RTLD_NOW);
    if (sc) {
        copy_value = dlsym(sc, "SCDynamicStoreCopyValue");
        copy_keys = dlsym(sc, "SCDynamicStoreCopyKeyList");
        create_store = dlsym(sc, "SCDynamicStoreCreate");
        copy_dhcp = dlsym(sc, "SCDynamicStoreCopyDHCPInfo");
        dhcp_option = dlsym(sc, "DHCPInfoGetOptionData");
    }
    if (!copy_value || !copy_keys || !create_store) {
        puts("ace6-wifi-test: SystemConfiguration queries unavailable");
        return 1;
    }
    NSDictionary *profile = [NSDictionary dictionaryWithContentsOfFile:@"/hakios/fw/ace6-wifi-test.plist"];
    NSString *ssid = profile[@"ssid"], *password = profile[@"password"], *fallback = profile[@"fallback"];
    if (![ssid isKindOfClass:NSString.class] || !ssid.length || ![password isKindOfClass:NSString.class] ||
        (fallback && ![fallback isKindOfClass:NSString.class])) {
        puts("ace6-wifi-test: invalid RAM-only test profile");
        return 1;
    }
    puts("ace6-wifi-test: waiting for en0 configuration");
    for (unsigned second = 0; second < 15; ++second) {
        SCDynamicStoreRef store = create_store(NULL, CFSTR("ace6-wifi-test"), NULL, NULL);
        NSArray *keys = store ? CFBridgingRelease(copy_keys(store,
            CFSTR("Setup:/Network/Service/[^/]+/Interface"))) : nil;
        BOOL ready = NO;
        for (NSString *key in keys) {
            NSDictionary *settings = CFBridgingRelease(copy_value(store, (__bridge CFStringRef)key));
            if ([settings isKindOfClass:NSDictionary.class] && [settings[@"DeviceName"] isEqual:@"en0"]) {
                ready = YES;
                break;
            }
        }
        if (store) {
            CFRelease(store);
        }
        if (ready && if_nametoindex("en0")) {
            break;
        }
        if (second == 14) {
            puts("ace6-wifi-test: en0 configuration unavailable");
            return 1;
        }
        sleep(1);
    }
    puts("ace6-wifi-test: loading CoreWiFi");
    if (!dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_NOW)) {
        puts("ace6-wifi-test: CoreWiFi unavailable");
        return 1;
    }
    id interface = [NSClassFromString(@"CWFInterface") alloc];
    interface = [interface respondsToSelector:@selector(initWithInterfaceName:)] ?
        [interface initWithInterfaceName:@"en0"] : [interface init];
    if (![interface respondsToSelector:@selector(performScanWithParameters:reply:)] ||
        ![interface respondsToSelector:@selector(associateWithParameters:reply:)]) {
        puts("ace6-wifi-test: CoreWiFi interface unavailable");
        return 1;
    }
    if ([interface respondsToSelector:@selector(activate)]) {
        [interface activate];
    }
    __block BOOL joining = NO, joined = NO;
    puts("ace6-wifi-test: waiting for CoreWiFi and en0 DHCP");
    for (unsigned second = 0; second < 75; ++second) {
        if (joined && have_en0_ipv4()) {
            bool lease = copy_value && copy_dhcp && dhcp_option && have_dhcp();
            puts(lease ? "ace6-wifi-test: en0 DHCP lease confirmed" :
                "ace6-wifi-test: en0 IPv4 address assigned, DHCP lease not visible");
            bool success = probe_http();
            puts(success ? "ace6-wifi-test: en0 HTTP response verified" :
                "ace6-wifi-test: en0 HTTP verification failed");
            return success ? 0 : 1;
        }
        if (second >= 5 && second % 5 == 0 && !joining && !joined && if_nametoindex("en0")) {
            joining = YES;
            puts("ace6-wifi-test: requesting CoreWiFi scan");
            join_network(interface, ssid, fallback, password, ^(BOOL success) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    joining = NO;
                    joined = success;
                });
            });
        }
        NSDate *next = [NSDate dateWithTimeIntervalSinceNow:1];
        [[NSRunLoop currentRunLoop] runUntilDate:next];
    }
    puts(joined ? "ace6-wifi-test: en0 DHCP lease timed out" :
        "ace6-wifi-test: CoreWiFi association not completed before deadline");
    return 1;
}

int
main(void)
{
    @autoreleasepool {
        return run_test();
    }
}
