#import "Installer.h"
#include <dlfcn.h>
#include <sys/stat.h>

/* libarchive is on 23G90. The Linux-hosted SDK omits the headers. */
struct archive;
struct archive_entry;
extern struct archive *archive_read_new(void);
extern int archive_read_support_format_zip_seekable(struct archive *);
extern int archive_read_open_filename(struct archive *, const char *, size_t);
extern int archive_read_next_header(struct archive *, struct archive_entry **);
extern const char *archive_entry_pathname(struct archive_entry *);
extern int64_t archive_entry_size(struct archive_entry *);
extern mode_t archive_entry_filetype(struct archive_entry *);
extern ssize_t archive_read_data(struct archive *, void *, size_t);
extern int archive_read_free(struct archive *);

/* LaunchServices selectors shared with the K90 port. Installation and removal use installd. */
@interface NSObject (IPAWorkspace)
+ (instancetype)defaultWorkspace;
- (NSArray *)allApplications;
- (BOOL)installApplication:(NSURL *)url withOptions:(NSDictionary *)options error:(NSError **)error;
- (BOOL)uninstallApplication:(NSString *)identifier withOptions:(NSDictionary *)options;
- (BOOL)openApplicationWithBundleID:(NSString *)identifier;
- (BOOL)registerApplicationDictionary:(NSDictionary *)properties;
- (NSString *)bundleIdentifier;
- (NSString *)applicationType;
- (NSURL *)bundleURL;
@end

static NSString *const managerID = @"org.hakios.ace6.ipainstaller";
static NSString *const managerPath = @"/hakios/Applications/IPAInstaller.app";

static void
fail(NSError **error, NSString *message)
{
    if (error && !*error) {
        *error = [NSError errorWithDomain:@"IPAInstaller" code:1
            userInfo:@{NSLocalizedDescriptionKey: message}];
    }
}

static id
workspace(void)
{
    Class cls = NSClassFromString(@"LSApplicationWorkspace");
    if (!cls) {
        dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_LAZY | RTLD_LOCAL);
        cls = NSClassFromString(@"LSApplicationWorkspace");
    }
    return [cls defaultWorkspace];
}

static BOOL
userApp(id proxy)
{
    if (![[proxy applicationType] isEqualToString:@"User"]) {
        return NO;
    }
    NSString *path = [proxy bundleURL].URLByResolvingSymlinksInPath.path;
    return [path hasPrefix:@"/private/var/containers/Bundle/Application/"];
}

static id
application(id ws, NSString *identifier)
{
    for (id proxy in [ws allApplications]) {
        NSString *installed = [proxy bundleIdentifier];
        if (installed && [installed caseInsensitiveCompare:identifier] == NSOrderedSame) {
            return proxy;
        }
    }
    return nil;
}

static BOOL
validIdentifier(NSString *identifier)
{
    if (identifier.length == 0 || identifier.length > 255 ||
        [identifier.lowercaseString hasPrefix:@"com.apple."] ||
        [identifier.lowercaseString isEqualToString:managerID]) {
        return NO;
    }
    NSCharacterSet *allowed = [NSCharacterSet characterSetWithCharactersInString:
        @"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-"];
    NSArray<NSString *> *parts = [identifier componentsSeparatedByString:@"."];
    for (NSString *part in parts) {
        if (!part.length || [part rangeOfCharacterFromSet:allowed.invertedSet].location != NSNotFound) {
            return NO;
        }
    }
    return parts.count >= 2;
}

static NSString *
archiveIdentifier(NSURL *url, NSError **error)
{
    enum { archiveOK = 0, archiveEOF = 1, maxPlist = 1024 * 1024 };
    struct archive *zip = archive_read_new();
    struct archive_entry *entry;
    NSString *identifier = nil;
    unsigned count = 0;
    int status = zip ? archive_read_support_format_zip_seekable(zip) : -1;
    if (status == archiveOK) {
        status = archive_read_open_filename(zip, url.fileSystemRepresentation, 65536);
    }
    if (status == archiveOK) {
        while ((status = archive_read_next_header(zip, &entry)) == archiveOK && ++count <= 250000) {
            const char *path = archive_entry_pathname(entry);
            NSString *name = path ? [NSString stringWithUTF8String:path] : nil;
            NSArray<NSString *> *parts = [name componentsSeparatedByString:@"/"];
            if (parts.count != 3 || ![parts[0] isEqualToString:@"Payload"] ||
                ![parts[1].pathExtension isEqualToString:@"app"] || ![parts[2] isEqualToString:@"Info.plist"]) {
                continue;
            }
            int64_t size = archive_entry_size(entry);
            if (identifier || size <= 0 || size > maxPlist || archive_entry_filetype(entry) != S_IFREG) {
                break;
            }
            NSMutableData *data = [NSMutableData dataWithLength:(NSUInteger)size];
            size_t used = 0;
            while (used < data.length) {
                ssize_t bytes = archive_read_data(zip, (char *)data.mutableBytes + used, data.length - used);
                if (bytes <= 0) {
                    break;
                }
                used += (size_t)bytes;
            }
            id info = used == data.length ?
                [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:NULL] : nil;
            id value = [info isKindOfClass:NSDictionary.class] ? info[@"CFBundleIdentifier"] : nil;
            if (![value isKindOfClass:NSString.class] || !validIdentifier(value)) {
                break;
            }
            identifier = value;
        }
    }
    if (zip) {
        archive_read_free(zip);
    }
    if (status != archiveEOF || !identifier) {
        fail(error, @"The archive must contain one Payload/*.app/Info.plist with a third-party bundle identifier.");
        return nil;
    }
    return identifier;
}

NSString *
IPAInstall(NSURL *source, NSError **error)
{
    NSString *extension = source.pathExtension.lowercaseString;
    struct stat input;
    if (!source.isFileURL || ![@[@"ipa", @"tipa"] containsObject:extension] ||
        lstat(source.fileSystemRepresentation, &input) != 0 || !S_ISREG(input.st_mode)) {
        fail(error, @"Select a local IPA or TIPA file.");
        return nil;
    }
    id ws = workspace();
    if (![ws respondsToSelector:@selector(installApplication:withOptions:error:)]) {
        fail(error, @"LaunchServices installation is unavailable.");
        return nil;
    }
    char directory[] = "/private/var/tmp/hakios-ipa.XXXXXXXX";
    if (!mkdtemp(directory)) {
        fail(error, @"Could not create the installation staging directory.");
        return nil;
    }
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *temp = [NSURL fileURLWithFileSystemRepresentation:directory isDirectory:YES relativeToURL:nil];
    NSURL *package = [temp URLByAppendingPathComponent:@"application.ipa" isDirectory:NO];
    NSString *installed = nil;
    @try {
        if (![fm copyItemAtURL:source toURL:package error:error]) {
            return nil;
        }
        /* installd runs as _installd on the Ace 6 UFS System image. */
        if (chmod(package.fileSystemRepresentation, 0644) != 0 || chmod(directory, 0711) != 0) {
            fail(error, @"Could not grant the system installer access to the staged archive.");
            return nil;
        }
        NSString *identifier = archiveIdentifier(package, error);
        if (!identifier) {
            return nil;
        }
        id existing = application(ws, identifier);
        if (existing && !userApp(existing)) {
            fail(error, @"The bundle identifier belongs to a system-managed application.");
            return nil;
        }
        NSDictionary *options = @{@"ApplicationType": @"User", @"CFBundleIdentifier": identifier};
        if ([ws installApplication:package withOptions:options error:error]) {
            installed = identifier;
        } else {
            fail(error, @"The system installer rejected the archive.");
        }
    } @catch (NSException *exception) {
        fail(error, exception.reason ?: @"LaunchServices could not complete the installation.");
    } @finally {
        [fm removeItemAtURL:temp error:NULL];
    }
    return installed;
}

NSArray<NSString *> *
IPAInstalled(void)
{
    NSMutableArray<NSString *> *identifiers = [NSMutableArray array];
    for (id proxy in [workspace() allApplications]) {
        NSString *identifier = [proxy bundleIdentifier];
        if (userApp(proxy) && validIdentifier(identifier)) {
            [identifiers addObject:identifier];
        }
    }
    return [identifiers sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

BOOL
IPAOpen(NSString *identifier, NSError **error)
{
    id ws = workspace();
    if (validIdentifier(identifier) && userApp(application(ws, identifier)) &&
        [ws respondsToSelector:@selector(openApplicationWithBundleID:)] &&
        [ws openApplicationWithBundleID:identifier]) {
        return YES;
    }
    fail(error, @"LaunchServices could not open the user application.");
    return NO;
}

BOOL
IPARemove(NSString *identifier, NSError **error)
{
    id ws = workspace();
    if (validIdentifier(identifier) && userApp(application(ws, identifier)) &&
        [ws respondsToSelector:@selector(uninstallApplication:withOptions:)] &&
        [ws uninstallApplication:identifier withOptions:@{}]) {
        return YES;
    }
    fail(error, @"LaunchServices could not remove the user application.");
    return NO;
}

BOOL
IPARegisterManager(NSError **error)
{
    id ws = workspace();
    id current = application(ws, managerID);
    if ([[current bundleURL].path isEqualToString:managerPath]) {
        return YES;
    }
    if (![ws respondsToSelector:@selector(registerApplicationDictionary:)]) {
        fail(error, @"LaunchServices application registration is unavailable.");
        return NO;
    }
    NSDictionary *info = [NSBundle bundleWithPath:managerPath].infoDictionary;
    if (![info[@"CFBundleIdentifier"] isEqual:managerID]) {
        fail(error, @"The bundled IPA Installer metadata is missing or invalid.");
        return NO;
    }
    NSMutableDictionary *properties = [@{
        @"ApplicationType": @"System", @"CFBundleIdentifier": managerID,
        @"CodeInfoIdentifier": managerID, @"CompatibilityState": @0,
        @"Path": managerPath, @"IsContainerized": @NO, @"IsDeletable": @NO,
        @"IsAdHocSigned": @YES, @"LSInstallType": @1
    } mutableCopy];
    for (NSString *key in @[@"CFBundleName", @"CFBundleDisplayName", @"CFBundlePackageType",
                            @"CFBundleShortVersionString", @"CFBundleVersion"]) {
        if (info[key]) {
            properties[key] = info[key];
        }
    }
    if ([ws registerApplicationDictionary:properties]) {
        return YES;
    }
    fail(error, @"Could not register the IPA Installer application.");
    return NO;
}
