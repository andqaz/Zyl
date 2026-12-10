// Вызывает службу через системный диспетчер AppKit из отдельного процесса.
// В отличие от прямого вызова делегата проверяет регистрацию и доставку URL.
#import <AppKit/AppKit.h>

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc < 4) return 2;
        [NSApplication sharedApplication];
        NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
        NSMutableArray<NSURL *> *files = [NSMutableArray arrayWithObject:[NSURL fileURLWithPath:@(argv[1])]];
        for (int i = 4; i < argc; ++i) [files addObject:[NSURL fileURLWithPath:@(argv[i])]];
        [board writeObjects:files];
        [board setPropertyList:[files valueForKey:@"path"] forType:NSFilenamesPboardType];
        BOOL accepted = NSPerformService(@(argv[2]), board);
        if (!accepted) NSLog(@"AppKit could not invoke %@", @(argv[2]));
        // Службы без возвращаемого значения могут доставить запрос уже после
        // возврата NSPerformService. В Finder владелец pasteboard остаётся жив.
        NSString *result = @(argv[3]);
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:25];
        while (accepted && ![NSFileManager.defaultManager fileExistsAtPath:result] && deadline.timeIntervalSinceNow > 0)
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
        [board releaseGlobally];
        return accepted ? 0 : 1;
    }
}
