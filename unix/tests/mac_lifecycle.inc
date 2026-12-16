// Проверка реального закрытия окна, быстрой распаковки и привязки запросов
// к панели операций. Зависание каждого сценария ограничивает таймер приложения.
- (void)checkLifecycle:(NSString *)scenario {
    NSWindow *window = [self valueForKey:@"window"];
    if ([scenario isEqual:@"close"] || [scenario isEqual:@"view"]) {
        if (!window.visible) exit(130);
        [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) {
            if ([scenario isEqual:@"view"] && ![self valueForKey:@"archive"]) return;
            [timer invalidate];
            [window performClose:nil];
        }];
        return;
    }
    NSPanel *panel = [self valueForKey:@"panel"];
    if (window || !panel.visible) exit(131);
    if ([scenario isEqual:@"quick"]) return;
    __block NSUInteger attempts = 0;
    __block NSWindow *previousSheet = nil;
    [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) {
        NSWindow *sheet = panel.attachedSheet;
        if (!sheet || sheet == previousSheet) return;
        if ([self valueForKey:@"window"]) exit(132);
        if ([scenario isEqual:@"retry"]) {
            NSAlert *dialog = [self valueForKey:@"passwordDialog"];
            if (!dialog || dialog.window != sheet || attempts >= 2) exit(135);
            previousSheet = sheet;
            ZylSecret *field = (ZylSecret *)dialog.accessoryView;
            field.stringValue = attempts++ ? @"sample" : @"wrong";
            NSLog(@"Password attempt %lu", (unsigned long)attempts);
            [panel endSheet:sheet returnCode:NSAlertFirstButtonReturn];
            return;
        }
        [timer invalidate];
        if ([scenario isEqual:@"denied"] && ![sheet isKindOfClass:NSOpenPanel.class]) exit(133);
        if ([scenario isEqual:@"password"] && ![self valueForKey:@"passwordDialog"]) exit(134);
        NSLog(@"PASS panel prompt %@", scenario);
        if ([sheet isKindOfClass:NSOpenPanel.class]) [(NSOpenPanel *)sheet cancel:nil];
        else [panel endSheet:sheet returnCode:NSModalResponseCancel];
    }];
}
