#import "Installer.h"
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface IPAController : UITableViewController <UIDocumentPickerDelegate>
- (void)importURL:(NSURL *)source;
@end

@implementation IPAController {
    NSArray<NSString *> *_applications;
    UIActivityIndicatorView *_spinner;
    BOOL _working;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.title = @"IPA Installer";
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"Install"
        style:UIBarButtonItemStylePlain target:self action:@selector(pickPackage)];
    _spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithCustomView:_spinner];
    self.refreshControl = [[UIRefreshControl alloc] init];
    [self.refreshControl addTarget:self action:@selector(refreshApplications) forControlEvents:UIControlEventValueChanged];
    [self.tableView registerClass:UITableViewCell.class forCellReuseIdentifier:@"Application"];
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [self refreshApplications];
}

- (void)showMessage:(NSString *)message title:(NSString *)title
{
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:title message:message
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (void)runOperation:(NSString *(^)(NSError **error))operation
{
    if (_working) {
        return;
    }
    _working = YES;
    self.navigationItem.rightBarButtonItem.enabled = NO;
    [_spinner startAnimating];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        NSString *result = operation ? operation(&error) : nil;
        NSArray<NSString *> *apps = IPAInstalled();
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_applications = apps;
            self->_working = NO;
            self.navigationItem.rightBarButtonItem.enabled = YES;
            [self->_spinner stopAnimating];
            [self.refreshControl endRefreshing];
            [self.tableView reloadData];
            if (error) {
                [self showMessage:error.localizedDescription title:@"Operation Failed"];
            } else if (result) {
                [self showMessage:result title:@"Installed"];
            }
        });
    });
}

- (void)refreshApplications
{
    [self runOperation:nil];
}

- (void)pickPackage
{
    NSMutableArray<UTType *> *types = [NSMutableArray arrayWithObject:UTTypeZIP];
    for (NSString *extension in @[@"ipa", @"tipa"]) {
        UTType *type = [UTType typeWithFilenameExtension:extension];
        if (type) {
            [types addObject:type];
        }
    }
    UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:types asCopy:YES];
    picker.delegate = self;
    [self presentViewController:picker animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController *)picker didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
    if (urls.firstObject) {
        [self importURL:urls.firstObject];
    }
}

- (void)importURL:(NSURL *)source
{
    UIAlertController *confirm = [UIAlertController alertControllerWithTitle:@"Install Application"
        message:source.lastPathComponent preferredStyle:UIAlertControllerStyleAlert];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Install" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction *action) {
            [self runOperation:^NSString *(NSError **error) {
                BOOL scoped = [source startAccessingSecurityScopedResource];
                @try {
                    return IPAInstall(source, error);
                } @finally {
                    if (scoped) {
                        [source stopAccessingSecurityScopedResource];
                    }
                }
            }];
        }]];
    [self presentViewController:confirm animated:YES completion:nil];
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section
{
    return (NSInteger)_applications.count;
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:@"Application" forIndexPath:indexPath];
    UIListContentConfiguration *content = [UIListContentConfiguration cellConfiguration];
    content.text = _applications[indexPath.row];
    cell.contentConfiguration = content;
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    return cell;
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath
{
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    if (_working) {
        return;
    }
    NSString *identifier = _applications[indexPath.row];
    UIAlertController *actions = [UIAlertController alertControllerWithTitle:identifier message:nil
        preferredStyle:UIAlertControllerStyleAlert];
    [actions addAction:[UIAlertAction actionWithTitle:@"Open" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction *action) {
            [self runOperation:^NSString *(NSError **error) { IPAOpen(identifier, error); return nil; }];
        }]];
    [actions addAction:[UIAlertAction actionWithTitle:@"Uninstall" style:UIAlertActionStyleDestructive
        handler:^(UIAlertAction *action) {
            [self runOperation:^NSString *(NSError **error) { IPARemove(identifier, error); return nil; }];
        }]];
    [actions addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:actions animated:YES completion:nil];
}
@end

@interface IPAInstallerScene : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow *window;
@end

@implementation IPAInstallerScene
- (void)scene:(UIScene *)scene openURLContexts:(NSSet<UIOpenURLContext *> *)contexts
{
    NSURL *url = contexts.anyObject.URL;
    UINavigationController *navigation = (UINavigationController *)self.window.rootViewController;
    IPAController *manager = (IPAController *)navigation.topViewController;
    if (url.isFileURL) {
        [manager importURL:url];
    }
}

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session
       options:(UISceneConnectionOptions *)options
{
    if ([scene isKindOfClass:UIWindowScene.class]) {
        self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
        self.window.rootViewController = [[UINavigationController alloc]
            initWithRootViewController:[[IPAController alloc] initWithStyle:UITableViewStyleInsetGrouped]];
        [self.window makeKeyAndVisible];
        if (options.URLContexts.count) {
            dispatch_async(dispatch_get_main_queue(), ^{ [self scene:scene openURLContexts:options.URLContexts]; });
        }
    }
}
@end

@interface IPAInstallerDelegate : UIResponder <UIApplicationDelegate>
@end
@implementation IPAInstallerDelegate
@end

int
main(int argc, char **argv)
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(IPAInstallerDelegate.class));
    }
}
