#import <Foundation/Foundation.h>

NSString *IPAInstall(NSURL *source, NSError **error);
NSArray<NSString *> *IPAInstalled(void);
BOOL IPAOpen(NSString *identifier, NSError **error);
BOOL IPARemove(NSString *identifier, NSError **error);
BOOL IPARegisterManager(NSError **error);
