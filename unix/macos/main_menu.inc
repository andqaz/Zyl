// Главное меню AppKit. Оконные и текстовые команды идут по цепочке
// ответчиков, команды архива используют обработчики и проверки Viewer.
- (NSMenu *)submenu:(NSString *)key in:(NSMenu *)parent {
    NSString *title = [self word:key];
    NSMenuItem *item = [parent addItemWithTitle:title action:nil keyEquivalent:@""];
    item.submenu = [[NSMenu alloc] initWithTitle:title];
    return item.submenu;
}

- (NSMenuItem *)command:(NSString *)key menu:(NSMenu *)menu action:(SEL)action shortcut:(NSString *)shortcut {
    NSString *title = [self word:key];
    if ([key isEqual:@"Settings"] || [key isEqual:@"Open"] || [key isEqual:@"Create"])
        title = [[title stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"… ."]] stringByAppendingString:@"…"];
    NSMenuItem *item = [menu addItemWithTitle:title action:action keyEquivalent:shortcut];
    item.target = self;
    item.representedObject = key;
    return item;
}

- (NSMenuItem *)fileCommand:(NSString *)key menu:(NSMenu *)menu shortcut:(NSString *)shortcut {
    NSMenuItem *item = [self command:key menu:menu action:@selector(fileTool:) shortcut:shortcut];
    if ([item.title isEqual:key]) item.title = key.uppercaseString;
    return item;
}

// Меню папки отделено от команд редактирования записей открытого архива.
- (NSMenu *)diskMenu {
    NSMenu *menu = [NSMenu new];
    [self command:@"OpenItem" menu:menu action:@selector(saveEntry:) shortcut:@""];
    [self fileCommand:@"QuickView" menu:menu shortcut:@""];
    [self command:@"Create" menu:menu action:@selector(create:) shortcut:@""];
    [self command:@"Extract" menu:menu action:@selector(extract:) shortcut:@""];
    [self command:@"TestArchive" menu:menu action:@selector(testArchive:) shortcut:@""];
    [self fileCommand:@"convert" menu:menu shortcut:@""];
    [menu addItem:NSMenuItem.separatorItem];
    [self fileCommand:@"CopyPath" menu:menu shortcut:@""];
    return menu;
}

- (void)installApplicationMenu:(NSMenu *)menu {
    NSMenu *app = [self submenu:@"Zyl" in:menu];
    [self command:@"About" menu:app action:@selector(utility:) shortcut:@""];
    [app addItem:NSMenuItem.separatorItem];
    [self command:@"Settings" menu:app action:@selector(utility:) shortcut:@","];
    [self command:@"CheckUpdates" menu:app action:@selector(utility:) shortcut:@""];
    [self command:@"AssociateArchives" menu:app action:@selector(utility:) shortcut:@""];
    [app addItem:NSMenuItem.separatorItem];
    NSApp.servicesMenu = [self submenu:@"Services" in:app];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:[self word:@"HideApp"] action:@selector(hide:) keyEquivalent:@"h"];
    NSMenuItem *others = [app addItemWithTitle:[self word:@"HideOthers"] action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
    others.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [app addItemWithTitle:[self word:@"ShowAll"] action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:[self word:@"QuitApp"] action:@selector(terminate:) keyEquivalent:@"q"];
}

- (void)installDocumentMenus:(NSMenu *)menu {
    NSMenu *file = [self submenu:@"File" in:menu];
    [self command:@"Create" menu:file action:@selector(create:) shortcut:@"n"];
    [self command:@"Open" menu:file action:@selector(open:) shortcut:@"o"];
    [file addItem:NSMenuItem.separatorItem];
    [file addItemWithTitle:[self word:@"Close"] action:@selector(performClose:) keyEquivalent:@"w"];
    [file addItem:NSMenuItem.separatorItem];
    [self command:@"Extract" menu:file action:@selector(extract:) shortcut:@""];
    [self command:@"TestArchive" menu:file action:@selector(testArchive:) shortcut:@""];
    [self command:@"Properties" menu:file action:@selector(utility:) shortcut:@"i"];

    NSMenu *edit = [self submenu:@"EditMenu" in:menu];
    [edit addItemWithTitle:[self word:@"Undo"] action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:[self word:@"Redo"] action:@selector(redo:) keyEquivalent:@"Z"];
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:[self word:@"Cut"] action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:[self word:@"Copy"] action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:[self word:@"Paste"] action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:[self word:@"SelectAll"] action:@selector(selectAll:) keyEquivalent:@"a"];
    [edit addItem:NSMenuItem.separatorItem];
    NSMenuItem *copy = [self fileCommand:@"CopyPath" menu:edit shortcut:@"c"];
    copy.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
}

- (void)toggleNavigationSidebar:(id)sender {
    [_split toggleSidebar:sender];
}

- (void)installViewMenu:(NSMenu *)menu {
    NSMenu *view = [self submenu:@"ViewMenu" in:menu];
    NSMenuItem *sidebar = [self command:@"Sidebar" menu:view action:@selector(toggleNavigationSidebar:) shortcut:@"s"];
    sidebar.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
    NSMenuItem *inspector = [self command:@"InspectorMenu" menu:view action:@selector(toggleDetails:) shortcut:@"i"];
    inspector.keyEquivalentModifierMask = NSEventModifierFlagOption | NSEventModifierFlagCommand;
    [self fileCommand:@"QuickView" menu:view shortcut:@""];
    [view addItem:NSMenuItem.separatorItem];
    [view addItemWithTitle:[self word:@"CustomizeToolbar"] action:@selector(runToolbarCustomizationPalette:) keyEquivalent:@""];
    [view addItem:NSMenuItem.separatorItem];
    NSMenuItem *full = [view addItemWithTitle:[self word:@"FullScreen"] action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    full.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
}

- (void)installMainMenu {
    NSMenu *menu = [NSMenu new];
    [self installApplicationMenu:menu];
    [self installDocumentMenus:menu];
    [self installViewMenu:menu];
    [self installNavigationMenu:menu];
    [self installArchiveMenu:menu];
    [self installFileTools:menu];

    NSMenu *windows = [self submenu:@"WindowMenu" in:menu];
    [windows addItemWithTitle:[self word:@"Minimize"] action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windows addItemWithTitle:[self word:@"ZoomWindow"] action:@selector(performZoom:) keyEquivalent:@""];
    [windows addItem:NSMenuItem.separatorItem];
    [self fileCommand:@"Operations" menu:windows shortcut:@""];
    [windows addItem:NSMenuItem.separatorItem];
    [windows addItemWithTitle:[self word:@"BringAll"] action:@selector(arrangeInFront:) keyEquivalent:@""];
    NSMenu *help = [self submenu:@"HelpGuide" in:menu];
    NSMenuItem *guide = [self command:@"ZylHelp" menu:help action:@selector(utility:) shortcut:@"?"];
    guide.representedObject = @"HelpGuide";
    NSApp.mainMenu = menu;
    NSApp.windowsMenu = windows;
    NSApp.helpMenu = help;
}
