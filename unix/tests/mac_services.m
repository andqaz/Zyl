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
        BOOL accepted = NSPerformService(@"Extract with Zyl", board);
        if (!accepted) NSLog(@"AppKit could not invoke Extract with Zyl");
        [board releaseGlobally];
        return accepted ? 0 : 1;
    }
}
