// Проверка настоящего контроллера AppKit через обычный цикл NSApplication.
// Тестовая копия комплекта загружает ZIP и сверяет строки NSTableView.
#define main zyl_desktop_main
#import "../macos/viewer.m"
#undef main

@interface SmokeViewer : Viewer
@property(copy) NSString *fixture;
@end

@implementation SmokeViewer
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    [super applicationDidFinishLaunching:note];
    [self handleFiles:@[[NSURL fileURLWithPath:self.fixture]] action:@"view"];
    __block BOOL saving=NO;
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:18];
    [NSTimer
        scheduledTimerWithTimeInterval:.1
                               repeats:YES
                                 block:^(NSTimer *timer) {
                                   NSTableView *table = [self valueForKey:@"list"];
                                   NSString *entry =
                                       table.numberOfRows
                                           ? [self tableView:table
                                                 objectValueForTableColumn:table.tableColumns.firstObject
                                                                       row:0]
                                           : nil;
                                   if([entry isEqual:@"Құжаттар"]){[self openFolder:@"Құжаттар"];return;}
                                   if(!saving && [entry isEqual:@"Отчёт.txt"]){
                                      saving=YES;[self queueOp:@"rename" name:@"Құжаттар/Отчёт.txt" target:@"Құжаттар/Жаңа.txt"];[self saveQueue:nil];return;
                                   }
                                   if ([entry isEqual:@"Жаңа.txt"]) {
                                       NSLog(@"AppKit rendered %@", entry);
                                       exit(EXIT_SUCCESS);
                                   }
                                   if (deadline.timeIntervalSinceNow <= 0) {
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
