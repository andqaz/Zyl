// Проверка настоящего контроллера AppKit через системный цикл событий.
// Собирается в отдельной копии комплекта, открывает ZIP и сверяет строки NSTableView.
#define main zyl_desktop_main
#import "../macos/viewer.m"
#undef main

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 2)
            return 1;
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) Viewer *viewer = [Viewer new];
        app.delegate = viewer;
        [app finishLaunching];
        NSString *file = [NSString stringWithUTF8String:argv[1]];
        [viewer application:app openFile:file];
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:15];
        while ([deadline timeIntervalSinceNow] > 0) {
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
            NSTableView *list = [viewer valueForKey:@"list"];
            if (list.numberOfRows == 1 && [[viewer tableView:list
                                              objectValueForTableColumn:list.tableColumns.firstObject
                                                                    row:0] isEqual:@"Құжаттар/Отчёт.txt"])
                return 0;
        }
        return 2;
    }
}
