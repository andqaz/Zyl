// Проверяет окно AppKit на временном наборе и сохраняет изображения только
// тестовых окон. Файлы профиля пользователя в снимки не попадают.
#define main zyl_application_main
#import "../macos/viewer.m"
#undef main

@interface WorkspaceCheck : Viewer
@property(strong) NSURL *sample;
@end

@implementation WorkspaceCheck
- (void)dailyUpdate {}
- (void)showError:(NSString *)detail {
    NSLog(@"Failed: %@", detail);
    exit(3);
}

- (void)capture:(NSWindow *)window name:(NSString *)name {
    NSView *frame = window.contentView.superview;
    [frame layoutSubtreeIfNeeded];
    [window displayIfNeeded];
    NSBitmapImageRep *image = [frame bitmapImageRepForCachingDisplayInRect:frame.bounds];
    [frame cacheDisplayInRect:frame.bounds toBitmapImageRep:image];
    NSString *file = [NSString stringWithFormat:@"build/gui/%@-%@.png", @(getenv("THEME")), name];
    NSTask *capture = [NSTask new];
    capture.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/screencapture"];
    capture.arguments = @[@"-x", @"-o", @"-l", @(window.windowNumber).stringValue, file];
    if ([capture launchAndReturnError:nil]) {
        [capture waitUntilExit];
        if (!capture.terminationStatus) return;
    }
    NSLog(@"Fallback to AppKit for %@", name);
    if (![[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES])
        exit(4);
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    [super applicationDidFinishLaunching:note];
    NSWindow *window = [self valueForKey:@"window"];
    NSApp.appearance = [NSAppearance appearanceNamed:[@(getenv("THEME")) isEqual:@"dark"]
                        ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    [self browseDirectory:self.sample];
    NSTableView *table = [self valueForKey:@"list"];
    __block NSInteger stage = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.65 repeats:YES block:^(NSTimer *timer) {
        if (![[self valueForKey:@"cancel"] isHidden]) return;
        if (stage == 0) {
            if (![[self valueForKey:@"directory"] isEqual:self.sample] || table.numberOfRows < 3) return;
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
            [self capture:window name:@"folder"];
            stage++;
            NSTimer *shot = [NSTimer timerWithTimeInterval:0.6 repeats:NO block:^(NSTimer *timer) {
                if (!NSApp.modalWindow) exit(5);
                [self capture:NSApp.modalWindow name:@"create"];
                [NSApp stopModalWithCode:NSAlertSecondButtonReturn];
            }];
            [NSRunLoop.mainRunLoop addTimer:shot forMode:NSModalPanelRunLoopMode];
            [self create:nil];
            [self run:@"catalog" source:[self.sample.path stringByAppendingPathComponent:@"Expedition.zip"] target:nil];
        } else if (stage == 1 && [self valueForKey:@"archive"] && table.numberOfRows > 2) {
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:1] byExtendingSelection:NO];
            [self capture:window name:@"archive"];
            [self openFolder:@"Photos"];
            stage++;
        } else if (stage == 2) {
            if (table.numberOfRows != 2) exit(6);
            NSSearchField *search = [self valueForKey:@"search"];
            search.stringValue = @"Almaty";
            [self renderFolder];
            if (table.numberOfRows != 1) exit(7);
            [self up:nil];
            [self up:nil];
            stage++;
        } else if (stage == 3 && ![self valueForKey:@"archive"]) {
            NSLog(@"PASS folder, creation, archive, search and up");
            exit(0);
        }
    }];
}
@end

int main(void) {
    @autoreleasepool {
        alarm(45);
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) WorkspaceCheck *viewer = [WorkspaceCheck new];
        viewer.sample = [NSURL fileURLWithPath:@(getenv("SAMPLE")) isDirectory:YES];
        app.delegate = viewer;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        return 2;
    }
}
