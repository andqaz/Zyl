// Проверка меню AppKit на реальных словарях и сохранённых настройках панели.
// Команда завершения проверяется без остановки тестового процесса.
- (NSMenuItem *)menuItem:(NSString *)key in:(NSMenu *)menu {
    for (NSMenuItem *item in menu.itemArray)
        if ([item.keyEquivalent isEqual:key]) return item;
    return nil;
}

- (void)verifyMainMenu:(NSWindow *)window {
    NSMenu *menu = NSApp.mainMenu;
    NSMenu *app = menu.itemArray.firstObject.submenu;
    NSMenuItem *about = app.itemArray.firstObject;
    NSMenuItem *prefs = [self menuItem:@"," in:app];
    NSMenuItem *quit = [self menuItem:@"q" in:app];
    NSMenuItem *help = [self menuItem:@"?" in:NSApp.helpMenu];
    if (![about.representedObject isEqual:@"About"] || ![app itemAtIndex:1].separatorItem ||
        ![prefs.representedObject isEqual:@"Settings"] || quit.action != @selector(terminate:) ||
        ![help.representedObject isEqual:@"HelpGuide"] || menu.itemArray.lastObject.submenu != NSApp.helpMenu ||
        !NSApp.windowsMenu || !NSApp.servicesMenu) exit(101);
    NSMenu *file = [menu itemWithTitle:[self word:@"File"]].submenu;
    if ([self menuItem:@"w" in:file].action != @selector(performClose:)) exit(102);
    for (NSString *key in @[@"Settings", @"About", @"HelpGuide"]) {
        if ([[self toolbarAllowedItemIdentifiers:window.toolbar] containsObject:key] ||
            [[window.toolbar.items valueForKey:@"itemIdentifier"] containsObject:key]) exit(103);
    }
    NSLog(@"PASS menu %@ %@", [self valueForKey:@"language"], [menu.itemArray valueForKey:@"title"]);
}

- (void)performMenuShortcut:(NSString *)key keyCode:(unsigned short)code {
    NSEvent *event = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
        modifierFlags:NSEventModifierFlagCommand timestamp:NSProcessInfo.processInfo.systemUptime
        windowNumber:NSApp.keyWindow.windowNumber context:nil characters:key charactersIgnoringModifiers:key
        isARepeat:NO keyCode:code];
    if (![NSApp.mainMenu performKeyEquivalent:event]) exit(106);
}

// Снимаем только окна текущего тестового приложения. Меню, которое
// macOS выводит в отдельном процессе, не захватываем с рабочего стола.
- (void)checkMenuWindows {
    NSWindow *main = [self valueForKey:@"window"];
    NSMenu *app = NSApp.mainMenu.itemArray.firstObject.submenu;
    __block NSInteger stage = 0;
    __block NSWindow *about;
    [NSTimer scheduledTimerWithTimeInterval:0.75 repeats:YES block:^(NSTimer *timer) {
        if (stage == 0) {
            [self capture:main name:@"main-menu"];
            [app performActionForItemAtIndex:0];
        } else if (stage == 1) {
            about = [self valueForKey:@"aboutPanel"];
            if (!about.visible || ![about standardWindowButton:NSWindowCloseButton].enabled ||
                (about.styleMask & (NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable))) exit(108);
            NSStackView *stack = (NSStackView *)about.contentView.subviews.firstObject;
            NSStackView *links = (NSStackView *)stack.arrangedSubviews.lastObject;
            ZylAboutLink *site = (ZylAboutLink *)links.arrangedSubviews.firstObject;
            ZylAboutLink *repo = (ZylAboutLink *)links.arrangedSubviews.lastObject;
            if (links.arrangedSubviews.count != 3 || ![site isKindOfClass:ZylAboutLink.class] ||
                ![repo isKindOfClass:ZylAboutLink.class] || NSMaxX(site.frame) >= NSMinX(repo.frame) ||
                ![site.destination.host isEqual:@"andqaz.github.io"] ||
                ![repo.destination.absoluteString isEqual:@"https://github.com/andqaz/Zyl"]) exit(111);
            [self capture:about name:@"about"];
            [[about standardWindowButton:NSWindowCloseButton] performClick:nil];
            if (about.visible) exit(112);
        } else if (stage == 2) {
            [self performMenuShortcut:@"," keyCode:43];
        } else if (stage == 3) {
            NSWindow *settings = [self valueForKey:@"preferencesWindow"];
            if (!settings.visible) exit(109);
            [settings makeKeyAndOrderFront:nil];
            NSMenu *file = [NSApp.mainMenu itemWithTitle:[self word:@"File"]].submenu;
            [settings performClose:[self menuItem:@"w" in:file]];
            if (settings.visible || !main.visible) exit(110);
        } else if (stage == 4) {
            [self captureMenu:app name:@"application"];
        } else if (stage == 5) {
            [self captureMenu:NSApp.helpMenu name:@"help"];
        } else {
            [timer invalidate];
            NSLog(@"PASS About, Settings, window close and menu validation");
            [self performMenuShortcut:@"q" keyCode:12];
        }
        stage++;
    }];
}

- (void)captureMenu:(NSMenu *)menu name:(NSString *)name {
    NSWindow *main = [self valueForKey:@"window"];
    NSTimer *dismiss = [NSTimer timerWithTimeInterval:0.45 repeats:NO block:^(NSTimer *timer) {
        [self capture:main name:name];
        [menu cancelTrackingWithoutAnimation];
    }];
    [NSRunLoop.mainRunLoop addTimer:dismiss forMode:NSEventTrackingRunLoopMode];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(80, NSHeight(main.contentView.bounds)-60) inView:main.contentView];
    [dismiss invalidate];
}
