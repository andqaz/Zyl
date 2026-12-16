// Проверка реального закрытия окна, быстрой распаковки и привязки запросов
// к панели операций. Зависание каждого сценария ограничивает таймер приложения.
- (void)checkLifecycle:(NSString *)scenario {
    NSWindow *window = [self valueForKey:@"window"];
    if ([scenario isEqual:@"repair"]) {
        __block NSInteger step = 0;
        [NSTimer scheduledTimerWithTimeInterval:0.35 repeats:YES block:^(NSTimer *timer) {
            NSWindow *sheet = window.attachedSheet;
            if (!sheet || !sheet.visible) return;
            if (step == 0) {
                [self capture:sheet name:@"offer-repair"];
                [window endSheet:sheet returnCode:NSAlertSecondButtonReturn];
                step++;
                return;
            }
            if (step == 2) {
                [self capture:sheet name:@"verify-repair"];
                [window endSheet:sheet returnCode:NSAlertSecondButtonReturn];
                NSLog(@"PASS verify damaged ZIP offers recovery");
                step++;
                return;
            }
            if (step != 4) return;
            [self capture:sheet name:@"repair-result"];
            [window endSheet:sheet returnCode:NSAlertFirstButtonReturn];
            NSLog(@"PASS ZIP recovery dialogs");
            [timer invalidate];
            [window performClose:nil];
        }];
        [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) {
            if (window.attachedSheet) return;
            if (step == 1) {
                step++;
                [self run:@"test" source:@(getenv("CHECK_DOCUMENT")) target:nil];
                return;
            }
            if (step != 3) return;
            [timer invalidate];
            step++;
            [self run:@"repair" source:@(getenv("CHECK_DOCUMENT"))
                target:[@(getenv("OP")) stringByAppendingPathComponent:@"Recovered.zip"]];
        }];
        return;
    }
    if ([scenario isEqual:@"close"] || [scenario isEqual:@"view"] || [scenario isEqual:@"volume"]) {
        if (!window.visible) exit(130);
        [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) {
            if (![scenario isEqual:@"close"] && ![self valueForKey:@"archive"]) return;
            if ([scenario isEqual:@"volume"]) {
                NSString *path = @(getenv("CHECK_DOCUMENT"));
                BOOL zip = [path hasSuffix:@".zip.002"];
                NSPopUpButton *encoding = [self valueForKey:@"encoding"];
                if (!encoding || encoding.hidden == zip) exit(165);
                if (zip) [self capture:window name:@"zip-volume"];
            }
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
