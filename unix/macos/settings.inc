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
    const char *menu = getenv("ZYL_MENU");
    BOOL enabled = menu && !strcmp(menu, "Enabled");
    for (NSString *title in services) {
        const char *service = getenv([services[title] UTF8String]);
        NSSetShowsServicesMenuItem(title, enabled && service && !strcmp(service, "Enabled"));
    }
    if (NSApp.servicesProvider)
        NSUpdateDynamicServices();
    NSString *theme = @(getenv("ZYL_THEME"));
    NSApp.appearance =
        [theme isEqual:@"System"]
            ? nil
            : [NSAppearance appearanceNamed:[theme isEqual:@"Dark"] ? NSAppearanceNameDarkAqua
                                                                    : NSAppearanceNameAqua];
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
        [self startUpdate:YES];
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
        [self showAboutPanel];
        return;
    }
    if ([key isEqual:@"Properties"]) {
        if (!_archive)
            return;
        NSAlert *a = [NSAlert new];
        a.messageText = _archive.lastPathComponent;
        NSDictionary *attr = [NSFileManager.defaultManager attributesOfItemAtPath:_archive error:nil];
        a.informativeText = [NSString
            stringWithFormat:@"%@\n%@ · %lu", [self archiveLabel],
                             [NSByteCountFormatter stringFromByteCount:[attr fileSize]
                                                            countStyle:NSByteCountFormatterCountStyleFile],
                             (unsigned long)_catalog.count];
        [a beginSheetModalForWindow:_window completionHandler:nil];
        return;
    }
    if ([key isEqual:@"Settings"]) [self showPreferences];
}
