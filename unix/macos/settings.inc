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
    NSDictionary *services = @{
        @"View in Zyl" : @"ZYL_MENU_VIEW",
        @"Compress with Zyl" : @"ZYL_MENU_PACK",
        @"Extract with Zyl" : @"ZYL_MENU_EXTRACT"
    };
    for (NSString *title in services)
        NSSetShowsServicesMenuItem(title, !strcmp(getenv("ZYL_MENU"), "Enabled") &&
                                              !strcmp(getenv([services[title] UTF8String]), "Enabled"));
    if (NSApp.servicesProvider)
        NSUpdateDynamicServices();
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
        for (NSString *ext in archiveExtensions()) {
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
            NSAboutPanelOptionApplicationVersion : [NSString stringWithFormat:@"%@ (%@)", [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"],[self word:@(update_status())]],
            @"Copyright" : @"Copyright © 2026 Andrey Komarov · Zyl Source Available License 1.0"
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
    NSMutableArray *pages = [NSMutableArray array], *fields = [NSMutableArray array];
    for (int g = 0; g < PreferenceGroupCount; ++g)
        [pages addObject:[NSMutableArray array]];
    for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
        const ZylPreference *p = &preferences[i];
        if (p->group==Updates) {
            NSButton *check=[NSButton checkboxWithTitle:[self word:@(p->label)] target:nil action:NULL];
            check.state=!strcmp(getenv(p->env),"Enabled")?NSControlStateValueOn:NSControlStateValueOff;
            check.toolTip=[self word:@"UpdateScheduleHint"];
            [fields addObject:check];
            [pages[Updates] addObject:@[check]];
            continue;
        }
        NSPopUpButton *field = [NSPopUpButton new];
        for (int j = 0; p->values[j]; j++) {
            NSString *v = @(p->values[j]);
            [field addItemWithTitle:[self word:[v isEqual:@"0"] ? @"AutoEncoding" : v]];
            field.lastItem.representedObject = v;
            if ([v isEqual:@(getenv(p->env))])
                [field selectItem:field.lastItem];
        }
        [fields addObject:field];
        [pages[p->group] addObject:@[ [NSTextField labelWithString:[self word:@(p->label)]], field ]];
    }
    NSString *state=@(update_status());
    NSString *symbol=[state isEqual:@"UpdateState_current"] || [state isEqual:@"UpdateState_activated"] ? @"checkmark.circle" : @"arrow.clockwise";
    NSImageView *indicator=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil]];
    NSStackView *updateRow=[NSStackView stackViewWithViews:@[indicator,[NSTextField labelWithString:[self word:state]]]];
    [pages[Updates] addObject:@[updateRow]];
    NSTabView *tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(0, 0, 510, 210)];
    for (int g = 0; g < PreferenceGroupCount; ++g) {
        NSTabViewItem *tab = [[NSTabViewItem alloc] initWithIdentifier:@(g)];
        tab.label = [self word:@(groupLabels[g])];
        NSGridView *grid = [NSGridView gridViewWithViews:pages[g]];
        grid.rowSpacing = 8;
        grid.translatesAutoresizingMaskIntoConstraints = NO;
        NSView *page = [NSView new];
        [page addSubview:grid];
        [NSLayoutConstraint activateConstraints:@[
            [grid.leadingAnchor constraintEqualToAnchor:page.leadingAnchor constant:12],
            [grid.topAnchor constraintEqualToAnchor:page.topAnchor constant:12]
        ]];
        tab.view = page;
        [tabs addTabViewItem:tab];
    }
    a.accessoryView = tabs;
    [a addButtonWithTitle:@"OK"];
    [a addButtonWithTitle:[self word:@"Cancel"]];
    [a beginSheetModalForWindow:_window
              completionHandler:^(NSModalResponse choice) {
                if (choice != NSAlertFirstButtonReturn)
                    return;
                for (size_t i = 0; i < ZYL_PREF_COUNT; i++) {
                    NSPopUpButton *field = fields[i];
                    NSString *value=preferences[i].group==Updates ? ([(NSButton *)fields[i] state]==NSControlStateValueOn?@"Enabled":@"Disabled") : field.selectedItem.representedObject;
                    [NSUserDefaults.standardUserDefaults setObject:value
                                                            forKey:@(preferences[i].env)];
                }
                [self loadPreferences];
                update_preference(!strcmp(getenv("ZYL_AUTO_UPDATE"),"Enabled"));
                if (self->_archive)
                    [self run:@"catalog" source:self->_archive target:nil];
              }];
}
