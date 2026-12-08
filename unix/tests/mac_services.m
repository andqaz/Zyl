// Вызывает службу через системный диспетчер AppKit из отдельного процесса.
// В отличие от прямого вызова делегата проверяет регистрацию и доставку URL.
#import <AppKit/AppKit.h>

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc != 2) return 2;
        [NSApplication sharedApplication];
        NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
        NSURL *file = [NSURL fileURLWithPath:@(argv[1])];
        [board writeObjects:@[file]];
        [board setPropertyList:@[file.path] forType:NSFilenamesPboardType];
        BOOL accepted = NSPerformService(@"Extract with Zyl", board);
        if (!accepted) NSLog(@"AppKit could not invoke Extract with Zyl");
        // Службы без возвращаемого значения могут доставить запрос уже после
        // возврата NSPerformService. В Finder владелец pasteboard остаётся жив.
        NSString *result = [file.path.stringByDeletingPathExtension stringByAppendingPathComponent:@"Отчёт №1.txt"];
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:25];
        while (accepted && ![NSFileManager.defaultManager fileExistsAtPath:result] && deadline.timeIntervalSinceNow > 0)
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
        [board releaseGlobally];
        return accepted ? 0 : 1;
    }
}
