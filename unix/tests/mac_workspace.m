// Проверяет окно AppKit на временном наборе и сохраняет изображения только
// тестовых окон. Файлы профиля пользователя в снимки не попадают.
#define main zyl_application_main
#import "../macos/viewer.m"
#undef main
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <libproc.h>
#include <mach/mach.h>

// Минимальный источник файловых URL для методов NSTableViewDataSource.
@interface ZylDropInput : NSObject
@property(strong) NSPasteboard *draggingPasteboard;
@property(weak) id draggingSource;
@property NSPoint draggingLocation;
@end
@implementation ZylDropInput
@end

@interface WorkspaceCheck : Viewer
@property(strong) NSURL *sample;
@property(copy) NSString *featureRoot, *expectedFailure;
@property(copy) NSArray<NSURL *> *checkedSources;
@end

@implementation WorkspaceCheck
- (void)dailyUpdate {}
- (NSURL *)initialDirectory { return self.sample; }
- (void)showError:(NSString *)detail {
    if ([detail isEqual:self.expectedFailure]) { self.expectedFailure = nil; return; }
    NSLog(@"Failed: %@", detail);
    exit(3);
}

- (void)capture:(NSWindow *)window name:(NSString *)name {
    if (window == NSApp.modalWindow || window.sheetParent) {
        window = window.childWindows.firstObject ?: window;
    }
    NSView *frame = window.contentView.superview;
    [frame layoutSubtreeIfNeeded];
    [window displayIfNeeded];
    NSString *file = [NSString stringWithFormat:@"build/gui/%@-%@.png", @(getenv("THEME")), name];
    if (@available(macOS 14.4, *)) {
        CGWindowID target = (CGWindowID)window.windowNumber;
        CGFloat scale = window.backingScaleFactor;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [SCShareableContent getCurrentProcessShareableContentWithCompletionHandler:^(SCShareableContent *content, NSError *error) {
            for (SCWindow *candidate in content.windows) {
                if (candidate.windowID != target) continue;
                SCContentFilter *filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:candidate];
                SCStreamConfiguration *config = [SCStreamConfiguration new];
                config.width = round(candidate.frame.size.width * scale);
                config.height = round(candidate.frame.size.height * scale);
                if (@available(macOS 14.2, *)) config.includeChildWindows = YES;
                config.showsCursor = NO;
                config.ignoreShadowsSingleWindow = YES;
                [SCScreenshotManager captureImageWithFilter:filter configuration:config completionHandler:^(CGImageRef image, NSError *failure) {
                    if (!image) { NSLog(@"Capture failed: %@", failure); exit(4); }
                    NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithCGImage:image];
                    if (![[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES]) exit(4);
                    dispatch_semaphore_signal(done);
                }];
                return;
            }
            NSLog(@"Window missing: %@", error);
            exit(4);
        }];
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC))) exit(8);
    } else exit(9);
}

#include "mac_operations.inc"
#include "mac_features.inc"
#include "mac_menu.inc"

#include "mac_selection.inc"

#include "mac_lifecycle.inc"
#include "mac_endurance.inc"
#include "mac_drop.inc"
#include "mac_files.inc"

// Проверяет лист подтверждения до публикации файлов быстрой распаковки.
- (void)confirmExternalLinks:(ZylOperation *)op {
    if (!getenv("CHECK_LINKS") || op->task.absoluteLinks != 1) exit(170);
    [super confirmExternalLinks:op];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{
        NSWindow *sheet = op.prompt;
        if (!sheet.sheetParent || [NSFileManager.defaultManager fileExistsAtPath:op.target]) exit(171);
        BOOL skip = !strcmp(getenv("CHECK_LINKS"), "skip");
        if (skip) [self capture:sheet name:@"external-links"];
        NSLog(@"PASS link prompt %@", @(getenv("CHECK_LINKS")));
        [sheet.sheetParent endSheet:sheet returnCode:skip ? NSAlertFirstButtonReturn : NSAlertSecondButtonReturn];
    });
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    // AppKit может классифицировать прямой запуск из shell как вызов службы.
    // Для тестов рабочего окна (включая его закрытие) явно задаём обычный
    // запуск. Сценарии Finder с документами получают исходное событие.
    if (!getenv("CHECK_DOCUMENT") && !getenv("CHECK_LINKS")) {
        NSMutableDictionary *info = [note.userInfo mutableCopy] ?: [NSMutableDictionary new];
        info[NSApplicationLaunchIsDefaultLaunchKey] = @YES;
        note = [NSNotification notificationWithName:note.name object:note.object userInfo:info];
    }
    if (getenv("CHECK_DOCUMENT"))
        [self application:NSApp openFiles:@[@(getenv("CHECK_DOCUMENT"))]];
    [super applicationDidFinishLaunching:note];
    if (getenv("CHECK_LINKS")) return;
    if (getenv("CHECK_FILES")) {
        [self checkArchiveFiles];
        return;
    }
    if (getenv("CHECK_DROP")) {
        [self checkFileDrop];
        return;
    }
    if (getenv("CHECK_LIFECYCLE")) {
        [self checkLifecycle:@(getenv("CHECK_LIFECYCLE"))];
        return;
    }
    NSWindow *window = [self valueForKey:@"window"];
    NSApp.appearance = [NSAppearance appearanceNamed:[@(getenv("THEME")) isEqual:@"dark"]
                        ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    if (getenv("CHECK_RESTART")) {
        NSString *code = @(getenv("CHECK_RESTART"));
        if (![[self valueForKey:@"language"] isEqual:code]) exit(99);
        [NSUserDefaults.standardUserDefaults removeObjectForKey:@"ZYL_LANGUAGE"];
        [NSUserDefaults.standardUserDefaults synchronize];
        NSLog(@"PASS restart %@", code);
        exit(0);
    }
    if (getenv("CHECK_LOCALE")) {
        NSString *code = @(getenv("CHECK_LOCALE"));
        if (![[self valueForKey:@"language"] isEqual:code]) exit(90);
        if (![ZylLanguage("System", @[@"nl-NL", @"de-AT"]) isEqual:@"de"] ||
            ![ZylLanguage("System", @[@"zh-Hans-CN"]) isEqual:@"zh"] ||
            ![ZylLanguage("System", @[@"pt-BR"]) isEqual:@"pt"] ||
            ![ZylLanguage("kk", @[@"ja"]) isEqual:@"kk"]) exit(91);
        if ([@[@"ja", @"pt", @"it", @"ko", @"ru"] containsObject:code])
            NSApp.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    }
    [self verifyMainMenu:window];
    [self browseDirectory:self.sample];
    if (getenv("CHECK_DISK_COMMANDS")) { [self checkFolderCommands]; return; }
    if (getenv("CHECK_ENDURANCE")) { [self checkEndurance]; return; }
    if (getenv("CHECK_LARGE")) { [self checkLargeSearch]; return; }
    if (getenv("CHECK_MENU")) { [self checkMenuWindows]; return; }
    if (getenv("CHECK_NESTED")) { [self checkNested]; return; }
    if (getenv("CHECK_FEATURES")) { [self checkFeatures]; return; }
    if (getenv("CHECK_OPERATIONS")) {
        [self checkOperations];
        return;
    }
    NSTableView *table = [self valueForKey:@"list"];
    NSSplitViewController *split = [self valueForKey:@"split"];
    NSSplitView *panels = split.splitView;
    BOOL light = getenv("CHECK_LOCALE") || [@(getenv("THEME")) isEqual:@"light"];
    __block NSInteger stage = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.65 repeats:YES block:^(NSTimer *timer) {
        if (![[self valueForKey:@"cancel"] isHidden]) return;
        if (stage == 0) {
            if (![[self valueForKey:@"directory"] isEqual:self.sample] || table.numberOfRows < 3) return;
            if (light) {
                [panels setPosition:224 ofDividerAtIndex:0];
                [panels setPosition:NSWidth(panels.bounds) - 302 ofDividerAtIndex:1];
                [self savePanelWidths];
            } else {
                NSLog(@"Restored widths %.1f / %.1f", NSWidth(split.splitViewItems.firstObject.viewController.view.frame), NSWidth(split.splitViewItems.lastObject.viewController.view.frame));
                if (fabs(NSWidth(split.splitViewItems.firstObject.viewController.view.frame) - 224) > 1 ||
                    fabs(NSWidth(split.splitViewItems.lastObject.viewController.view.frame) - 302) > 1) exit(15);
            }
            NSSplitViewItem *right = split.splitViewItems.lastObject;
            right.collapsed = YES;
            [window.contentView layoutSubtreeIfNeeded];
            right.collapsed = NO;
            [window.contentView layoutSubtreeIfNeeded];
            NSLog(@"After toggle %.1f / %.1f", NSWidth(split.splitViewItems.firstObject.viewController.view.frame), NSWidth(right.viewController.view.frame));
            if (fabs(NSWidth(right.viewController.view.frame) - 302) > 1) exit(18);
            if (getenv("CHECK_LOCALE")) {
                [self capture:window name:@"workspace"];
                [self run:@"catalog" source:[self.sample.path stringByAppendingPathComponent:@"Expedition.zip"] target:nil];
                stage = 20;
                return;
            }
            if (getenv("CHECK_SETTINGS")) {
                [self capture:window name:@"workspace"];
                stage = 3;
                return;
            }
            [self checkFileSelection:table];
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
            stage = 10;
        } else if (stage == 20) {
            if (![self valueForKey:@"archive"] || table.numberOfRows != 7) exit(94);
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
            stage++;
        } else if (stage == 21) {
            NSTextField *status = [self valueForKey:@"status"];
            if (NSWidth(status.frame) + 1 < status.intrinsicContentSize.width) exit(98);
            NSLog(@"status %@ %.1f %.1f", [self valueForKey:@"language"], NSWidth(status.frame), status.intrinsicContentSize.width);
            [self capture:window name:@"archive"];
            [self up:nil];
            stage = 3;
        } else if (stage == 10) {
            [self capture:window name:@"folder"];
            NSArray *rows = [self valueForKey:@"rows"];
            NSUInteger ini = [[rows valueForKey:@"Leaf"] indexOfObject:@"Travel.ini"];
            if (ini == NSNotFound) exit(114);
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:ini] byExtendingSelection:NO];
            if ([self canRunArchiveCommand]) exit(201);
            [self togglePreview:nil];
            stage = 16;
        } else if (stage == 16) {
            ZylTextPreview *text = [self valueForKey:@"preview"];
            NSLog(@"Encoding %@ %@", text.encoding.title, text.text.string);
            if (![text.text.string containsString:@"Алматы"]) exit(115);
            [text.encoding selectItemWithTitle:@"Windows-1252"];
            [text decode:nil];
            if ([text.text.string containsString:@"Алматы"]) exit(116);
            [text.encoding selectItemWithTitle:@"Windows-1251"];
            [text decode:nil];
            if (![text.text.string containsString:@"Алматы"]) exit(117);
            stage = 17;
        } else if (stage == 17) {
            [self capture:window name:@"encoding"];
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
            stage = 1;
            NSTimer *shot = [NSTimer timerWithTimeInterval:0.6 repeats:NO block:^(NSTimer *timer) {
                if (!NSApp.modalWindow) exit(5);
                [self capture:NSApp.modalWindow name:@"create"];
                [NSApp stopModalWithCode:NSAlertSecondButtonReturn];
            }];
            [NSRunLoop.mainRunLoop addTimer:shot forMode:NSModalPanelRunLoopMode];
            [self create:nil];
            NSArray *rows = [self valueForKey:@"rows"];
            NSUInteger zip = [[rows valueForKey:@"Leaf"] indexOfObject:@"Expedition.zip"];
            if (zip == NSNotFound || table.doubleAction != @selector(saveEntry:)) exit(202);
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:zip] byExtendingSelection:NO];
            if (![self canRunArchiveCommand] || [self archiveInputs].count != 1) exit(203);
            stage = 22;
        } else if (stage == 22) {
            [self capture:window name:@"selected-archive"];
            stage = 1;
            [NSApp sendAction:table.doubleAction to:table.target from:nil];
        } else if (stage == 1 && [self valueForKey:@"archive"] && table.numberOfRows > 2) {
            if ([[self valueForKey:@"active"] count] ||
                [NSFileManager.defaultManager fileExistsAtPath:[self.sample.path stringByAppendingPathComponent:@"Expedition"]]) exit(204);
            if ([table.menu indexOfItemWithTarget:self andAction:@selector(extractAll:)] < 0) exit(213);
            NSLog(@"PASS internal archive activation without extraction and extract all menu");
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
            stage = 11;
        } else if (stage == 11) {
            ZylSelectionIcon *icon = [self selectionIcon:table row:2];
            if (!icon.check.hidden || icon.icon.hidden) exit(125);
            [self capture:window name:@"archive"];
            NSSegmentedControl *mode = [self valueForKey:@"detailMode"];
            mode.selectedSegment = 1;
            [self changeDetails:mode];
            stage = 13;
        } else if (stage == 13) {
            if (![self valueForKey:@"preview"]) exit(10);
            stage = 14;
        } else if (stage == 14) {
            ZylTextPreview *text = [self valueForKey:@"preview"];
            if (![text isKindOfClass:ZylTextPreview.class] || ![text.text.string containsString:@"Almaty"] || text.text.editable) exit(111);
            [self capture:window name:@"preview"];
            [self openFolder:@"Photos"];
            stage = 2;
        } else if (stage == 2) {
            if (table.numberOfRows != 2) exit(6);
            NSSearchField *search = [self valueForKey:@"search"];
            search.stringValue = @"Almaty";
            [self renderFolder];
            if (table.numberOfRows != 1) exit(7);
            stage = 12;
        } else if (stage == 12) {
            [self capture:window name:@"search"];
            NSSearchField *field = [self valueForKey:@"search"];
            field.stringValue = @"*.jpg size:>1KB date:>=2020-01-01";
            [self changeSearchScope:[field.searchMenuTemplate itemAtIndex:1]];
            if (table.numberOfRows != 2) exit(112);
            field.stringValue = @"*.txt";
            [self renderFolder];
            if (table.numberOfRows != 2) exit(113);
            field.stringValue = @"*.jpg";
            [self renderFolder];
            stage = 15;
        } else if (stage == 15) {
            [self capture:window name:@"scope"];
            NSSearchField *field = [self valueForKey:@"search"];
            [self changeSearchScope:[field.searchMenuTemplate itemAtIndex:0]];
            [self goHistory:[self valueForKey:@"back"]];
            if (table.numberOfRows != 7) exit(11);
            [self goHistory:[self valueForKey:@"forward"]];
            if (table.numberOfRows != 2) exit(12);
            [self up:nil];
            [self up:nil];
            stage = 3;
        } else if (stage == 3 && ![self valueForKey:@"archive"]) {
            [self performMenuShortcut:@"," keyCode:43];
            stage = 4;
        } else if (stage == 4) {
            NSWindow *settings = [self valueForKey:@"preferencesWindow"];
            NSTabViewController *tabs = (NSTabViewController *)settings.contentViewController;
            NSInteger index = tabs.selectedTabViewItemIndex;
            if (!settings.visible || settings.toolbar.visibleItems.count < PreferenceGroupCount) exit(19);
            NSArray *names = @[@"settings", @"extraction", @"appearance", @"finder", @"updates"];
            NSView *page = tabs.tabViewItems[index].view;
            NSView *fields = page.subviews.firstObject;
            NSLog(@"%@ %@ %@ %@", [self valueForKey:@"language"], names[index], NSStringFromRect(page.bounds), NSStringFromRect(fields.frame));
            if (!NSContainsRect(NSInsetRect(page.bounds, -1, -1), fields.frame)) exit(21);
            if (fabs(NSMinY(fields.frame) - (NSHeight(page.bounds) - NSMaxY(fields.frame))) > 1) exit(22);
            if (getenv("CHECK_LOCALE") && index == Appearance) {
                NSString *code = @(getenv("CHECK_LOCALE"));
                NSURL *help = [NSBundle.mainBundle URLForResource:code withExtension:@"html" subdirectory:@"Help"];
                if (!help || ![[NSString stringWithContentsOfURL:help encoding:NSUTF8StringEncoding error:nil]
                    containsString:[NSString stringWithFormat:@"<html lang=\"%@\"", code]]) exit(97);
                NSGridView *grid = (NSGridView *)fields.subviews.firstObject;
                NSPopUpButton *language = (NSPopUpButton *)[grid cellAtColumnIndex:1 rowIndex:1].contentView;
                if (language.numberOfItems != 12) exit(92);
                for (NSString *code in ZylLanguageNames()) {
                    if (![[language itemWithTitle:ZylLanguageNames()[code]].representedObject isEqual:code]) exit(93);
                }
            }
            [self capture:settings name:names[index]];
            if (index + 1 < PreferenceGroupCount) tabs.selectedTabViewItemIndex = index + 1;
            else {
                if (settings.keyWindow) {
                    [self performMenuShortcut:@"w" keyCode:13];
                    if (settings.visible) exit(107);
                } else [settings close];
                if (getenv("CHECK_SETTINGS")) {
                    if (getenv("CHECK_LOCALE")) {
                        NSString *code = @(getenv("CHECK_LOCALE"));
                        NSView *appearance = tabs.tabViewItems[Appearance].view;
                        NSGridView *grid = (NSGridView *)appearance.subviews.firstObject.subviews.firstObject;
                        NSPopUpButton *field = (NSPopUpButton *)[grid cellAtColumnIndex:1 rowIndex:1].contentView;
                        [field selectItemWithTitle:ZylLanguageNames()[code]];
                        [self preferenceChanged:field];
                        [self loadPreferences];
                        if (strcmp(getenv("ZYL_LANGUAGE"), code.UTF8String)) exit(95);
                        [NSUserDefaults.standardUserDefaults synchronize];
                    }
                    exit(0);
                }
                stage = 6;
            }
        } else if (stage == 6) {
            NSString *protectedPath = [self.sample.path.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"Protected.zip"];
            [self run:@"catalog" source:protectedPath target:nil];
            stage = 7;
        } else if (stage == 7) {
            if (table.numberOfRows != 1) exit(16);
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
            NSSegmentedControl *mode = [self valueForKey:@"detailMode"];
            mode.selectedSegment = 1;
            [self changeDetails:mode];
            stage = 8;
        } else if (stage == 8 && window.attachedSheet) {
            [self capture:window.attachedSheet name:@"password"];
            NSAlert *alert = [self valueForKey:@"passwordDialog"];
            [(ZylSecret *)alert.accessoryView setStringValue:@"sample"];
            [alert.buttons.firstObject performClick:nil];
            stage = 9;
        } else if (stage == 9 && !window.attachedSheet) {
            if (![self valueForKey:@"preview"] || [self valueForKey:@"operationPassword"]) exit(17);
            [self applicationWillTerminate:[NSNotification notificationWithName:NSApplicationWillTerminateNotification object:NSApp]];
            [NSUserDefaults.standardUserDefaults synchronize];
            NSLog(@"PASS folder, creation, archive, search and up");
            exit(0);
        }
    }];
}
@end

int main(void) {
    @autoreleasepool {
        alarm(getenv("CHECK_ENDURANCE") ? 180 : 45);
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) WorkspaceCheck *viewer = [WorkspaceCheck new];
        viewer.sample = [NSURL fileURLWithPath:@(getenv("SAMPLE")) isDirectory:YES];
        app.delegate = viewer;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        return 2;
    }
}
