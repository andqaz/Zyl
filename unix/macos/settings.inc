// Системные настройки документа и приложения хранятся в NSUserDefaults.
// Параметры дочернего ядра обновляются до перечитывания каталога.
- (void)loadPreferences {
    for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
        const ZylPreference *p = &preferences[i];
        NSString *value = [NSUserDefaults.standardUserDefaults stringForKey:@(p->env)];
        const char *v = p->values[0];
        for (int j = 0; p->values[j]; j++)
            if ([value isEqual:@(p->values[j])])
                v = p->values[j];
        setenv(p->env, v, 1);
    }
    for (NSString *title in @[ @"View in Zyl", @"Compress with Zyl", @"Extract with Zyl" ])
        NSSetShowsServicesMenuItem(title, !strcmp(getenv("ZYL_MENU"), "Enabled"));
    NSString *theme = @(getenv("ZYL_THEME"));
    NSApp.appearance =
        [theme isEqual:@"System"]
            ? nil
            : [NSAppearance appearanceNamed:[theme isEqual:@"Dark"] ? NSAppearanceNameDarkAqua
                                                                    : NSAppearanceNameAqua];
}

- (void)installUtilities:(NSMenu *)m {
    NSArray *keys =
        @[ @"About", @"Settings", @"Properties", @"HelpGuide", @"CheckUpdates", @"AssociateArchives" ];
    for (NSString *key in keys) {
        NSMenuItem *i = [m addItemWithTitle:[self word:key]
                                     action:@selector(utility:)
                              keyEquivalent:[key isEqual:@"Settings"] ? @"," : @""];
        i.representedObject = key;
        i.target = self;
    }
}

- (void)utility:(NSMenuItem *)item {
    NSString *key = item.representedObject;
    if ([key isEqual:@"AssociateArchives"]) {
        for (NSString *ext in @[ @"zip", @"7z" ]) {
            UTType *type = [UTType typeWithFilenameExtension:ext];
            if (type)
                [NSWorkspace.sharedWorkspace setDefaultApplicationAtURL:NSBundle.mainBundle.bundleURL
                                                      toOpenContentType:type
                                                      completionHandler:^(NSError *err) {
                                                        if (err)
                                                            dispatch_async(dispatch_get_main_queue(), ^{
                                                              [self showError:err.localizedDescription];
                                                            });
                                                      }];
        }
        return;
    }
    if ([key isEqual:@"CheckUpdates"]) {
        if (!_job.pid && !_queue.count) {
            _silentUpdate = NO;
            [self run:@"update-info" source:@"-" target:nil];
        }
        return;
    }
    if ([key isEqual:@"HelpGuide"]) {
        NSURL *url =
            [NSBundle.mainBundle URLForResource:_language withExtension:@"html" subdirectory:@"Help"];
        if (url)
            [NSWorkspace.sharedWorkspace openURL:url];
        return;
    }
    if ([key isEqual:@"About"]) {
        [NSApp orderFrontStandardAboutPanelWithOptions:@{
            NSAboutPanelOptionApplicationName : @"Zyl",
            @"Copyright" : @"Copyright © 2026 Andrey Komarov · MIT"
        }];
        return;
    }
    if ([key isEqual:@"Properties"]) {
        if (!_archive)
            return;
        NSAlert *a = [NSAlert new];
        a.messageText = _archive.lastPathComponent;
        NSDictionary *attr = [NSFileManager.defaultManager attributesOfItemAtPath:_archive error:nil];
        a.informativeText = [NSString
            stringWithFormat:@"%@\n%@ · %lu", _archive,
                             [NSByteCountFormatter stringFromByteCount:[attr fileSize]
                                                            countStyle:NSByteCountFormatterCountStyleFile],
                             (unsigned long)_catalog.count];
        [a beginSheetModalForWindow:_window completionHandler:nil];
        return;
    }
    if (_job.pid || _queue.count)
        return;
    NSAlert *a = [NSAlert new];
    a.messageText = [self word:@"Settings"];
    a.informativeText = [self word:@"LanguageRestart"];
    NSMutableArray *rows = [NSMutableArray array], *fields = [NSMutableArray array];
    for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
        const ZylPreference *p = &preferences[i];
        NSPopUpButton *field = [NSPopUpButton new];
        for (int j = 0; p->values[j]; j++) {
            NSString *v = @(p->values[j]);
            [field addItemWithTitle:[self word:[v isEqual:@"0"] ? @"AutoEncoding" : v]];
            field.lastItem.representedObject = v;
            if ([v isEqual:@(getenv(p->env))])
                [field selectItem:field.lastItem];
        }
        [fields addObject:field];
        [rows addObject:@[ [NSTextField labelWithString:[self word:@(p->label)]], field ]];
    }
    NSGridView *grid = [NSGridView gridViewWithViews:rows];
    grid.frame = NSMakeRect(0, 0, 340, 260);
    a.accessoryView = grid;
    [a addButtonWithTitle:@"OK"];
    [a addButtonWithTitle:[self word:@"Cancel"]];
    [a beginSheetModalForWindow:_window
              completionHandler:^(NSModalResponse choice) {
                if (choice != NSAlertFirstButtonReturn)
                    return;
                for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
                    NSPopUpButton *field = fields[i];
                    [NSUserDefaults.standardUserDefaults setObject:field.selectedItem.representedObject
                                                            forKey:@(preferences[i].env)];
                }
                [self loadPreferences];
                if (self->_archive)
                    [self run:@"catalog" source:self->_archive target:nil];
              }];
}
