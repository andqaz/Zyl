// Проверка настоящего контроллера AppKit через обычный цикл NSApplication.
// Тестовая копия комплекта загружает ZIP и сверяет строки NSTableView.
#define main zyl_desktop_main
#import "../macos/viewer.m"
#undef main

@interface SmokeViewer : Viewer
@property(copy) NSString *fixture;
@end

@implementation SmokeViewer
- (void)dailyUpdate {}
- (NSURL *)initialDirectory { return [NSURL fileURLWithPath:self.fixture.stringByDeletingLastPathComponent]; }


- (void)capture:(NSString *)name {
    NSWindow *window = [self valueForKey:@"window"];
    NSView *frame = window.contentView.superview;
    [window displayIfNeeded];
    NSBitmapImageRep *bitmap = [frame bitmapImageRepForCachingDisplayInRect:frame.bounds];
    [frame cacheDisplayInRect:frame.bounds toBitmapImageRep:bitmap];
    NSData *png = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    NSString *file = [@"build/gui" stringByAppendingPathComponent:name];
    if (![png writeToFile:file atomically:YES])
        exit(5);
}


// Тест открывает документ после ввода пароля. AppKit также может доставить
// аргумент запуска отдельным событием Finder до applicationDidFinishLaunching.
- (BOOL)application:(NSApplication *)app openFile:(NSString *)path {
    return YES;
}

- (void)application:(NSApplication *)app openFiles:(NSArray<NSString *> *)paths {
    [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    [super applicationDidFinishLaunching:note];
    NSString *mode = NSProcessInfo.processInfo.environment[@"ZYL_TEST_CANCEL"];
    if (mode) {
        NSString *out = [self.fixture stringByAppendingString:[mode isEqual:@"pack"] ? @".out.zip" : @".out"];
        [self run:mode source:self.fixture target:out];
        ZylOperation *operation = [[self valueForKey:@"active"] firstObject];
        if (!operation) exit(6);
        [operation pauseOrResume];
        __block BOOL clicked = NO;
        [NSTimer scheduledTimerWithTimeInterval:0.04 repeats:YES block:^(NSTimer *timer) {
            if (operation.finished) {
                if (!clicked || !operation.cancelled || [NSFileManager.defaultManager fileExistsAtPath:out]) exit(7);
                NSLog(@"PASS cancel %@", mode);
                exit(0);
            }
            if (clicked || !operation->task.paused) return;
            NSPanel *panel = [self valueForKey:@"panel"];
            for (ZylOperationCard *card in [[self valueForKey:@"cards"] allObjects]) {
                if (card.window != panel || card.operation != operation || !panel.visible) continue;
                NSButton *button = card.cancelButton;
                if (button.isHiddenOrHasHiddenAncestor || !button.enabled || NSIsEmptyRect(button.bounds)) exit(6);
                [button performClick:nil];
                clicked = YES;
                break;
            }
        }];
        return;
    }
    [self capture:@"workspace.png"];
    [self run:@"catalog" source:self.fixture target:nil];
    __block int stage = 0;
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:35];
    [NSTimer
        scheduledTimerWithTimeInterval:.1
                               repeats:YES
                                 block:^(NSTimer *timer) {
                                   NSAlert *alert = [self valueForKey:@"passwordDialog"];
                                   if (alert.window.sheetParent) {
                                       [(ZylSecret *)alert.accessoryView setStringValue:@"fixture"];
                                       [alert.buttons.firstObject performClick:nil];
                                       return;
                                   }
                                   NSTableView *table = [self valueForKey:@"list"];
                                   NSString *entry =
                                       table.numberOfRows
                                           ? [self tableView:table
                                                 objectValueForTableColumn:table.tableColumns.firstObject
                                                                       row:0]
                                           : nil;
                                   if ([entry isEqual:@"Құжаттар"]) {
                                       [self capture:@"archive.png"];
                                       [self openFolder:@"Құжаттар"];
                                       return;
                                   }
                                   if (stage == 1 && [entry isEqual:@"Отчёт.txt"] &&
                                       [(NSButton *)[self valueForKey:@"cancel"] isHidden]) {
                                       stage = 2;
                                       [self saveQueue:nil];
                                       return;
                                   }
                                   if (stage == 0 && [entry isEqual:@"Отчёт.txt"]) {
                                       stage = 1;
                                       [(NSButton *)[self valueForKey:@"batchToggle"]
                                           setState:NSControlStateValueOn];
                                       [self queueOp:@"rename"
                                                name:@"Құжаттар/Отчёт.txt"
                                              target:@"Құжаттар/Жаңа.txt"];
                                       [self saveQueue:nil];
                                       [self cancel:nil];
                                       return;
                                   }
                                   if (stage == 2 && [entry isEqual:@"Жаңа.txt"]) {
                                       stage = 3;
                                       NSLog(@"AppKit rendered %@", entry);
                                       NSFilePromiseProvider *provider =
                                           (NSFilePromiseProvider *)[self tableView:table
                                                             pasteboardWriterForRow:0];
                                       NSURL *target =
                                           [NSURL fileURLWithPath:[self.fixture
                                                                      stringByAppendingString:@".export"]];
                                       [self
                                           filePromiseProvider:provider
                                             writePromiseToURL:target
                                             completionHandler:^(NSError *err) {
                                               NSData *data = [NSData dataWithContentsOfURL:target];
                                               if (err ||
                                                   ![data
                                                       isEqual:[@"Zyl"
                                                                   dataUsingEncoding:NSUTF8StringEncoding]])
                                                   exit(EXIT_FAILURE);
                                               NSPasteboard *pasteboard =
                                                   [NSPasteboard pasteboardWithUniqueName];
                                               [pasteboard writeObjects:@[ target ]];
                                               NSString *serviceError = nil;
                                               [self zylFiles:pasteboard
                                                     userData:@"pack"
                                                        error:&serviceError];
                                               [pasteboard releaseGlobally];
                                               if (serviceError)
                                                   exit(EXIT_FAILURE);
                                               stage = 4;
                                             }];
                                       return;
                                   }
                                   if (stage == 4 &&
                                       [NSFileManager.defaultManager
                                           fileExistsAtPath:[self.fixture
                                                                stringByAppendingString:@".export.zip"]])
                                       exit(EXIT_SUCCESS);
                                   if (deadline.timeIntervalSinceNow <= 0) {
                                       NSLog(@"catalog=%@ folder=%@ progress=%d",
                                             [self valueForKey:@"catalog"], [self valueForKey:@"folder"],
                                             stage);
                                       NSLog(@"AppKit check failed: rows=%ld entry=%@ status=%@ bundle=%@",
                                             (long)table.numberOfRows, entry,
                                             [[self valueForKey:@"status"] stringValue],
                                             NSBundle.mainBundle.bundlePath);
                                       exit(EXIT_FAILURE);
                                   }
                                 }];
}

- (void)showError:(NSString *)detail {
    NSLog(@"AppKit operation failed: %@", detail);
    exit(EXIT_FAILURE);
}

@end

int main(int argc, char **argv) {
    @autoreleasepool {
        alarm(50);
        if (argc != 2)
            return 1;
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) SmokeViewer *viewer = [SmokeViewer new];
        viewer.fixture = [NSString stringWithUTF8String:argv[1]];
        app.delegate = viewer;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        return 2;
    }
}
