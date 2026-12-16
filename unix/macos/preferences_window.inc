// Окно настроек AppKit. NSTabViewController управляет системной панелью
// инструментов, а значения отдельных полей сразу попадают в NSUserDefaults.
- (void)preferenceChanged:(NSControl *)sender {
    if (sender.tag < 0 || sender.tag >= ZYL_PREF_COUNT) return;
    const ZylPreference *pref = &preferences[sender.tag];
    NSString *value = (pref->group == Updates || pref->group == Integration)
        ? ([(NSButton *)sender state] == NSControlStateValueOn ? @"Enabled" : @"Disabled")
        : [(NSPopUpButton *)sender selectedItem].representedObject;
    if (!value) return;
    [NSUserDefaults.standardUserDefaults setObject:value forKey:@(pref->env)];
    [self loadPreferences];
    if (pref->group == Updates) {
        update_preference([value isEqual:@"Enabled"]);
        if ([value isEqual:@"Enabled"]) [self dailyUpdate];
    }
    if (!strcmp(pref->env, "ZYL_ENCODING") && _archive && !_job.pid && !_queue.count)
        [self run:@"catalog" source:_archive target:nil];
}

- (NSView *)preferencePage:(ZylGroup)group {
    NSMutableArray *rows = [NSMutableArray array];
    for (size_t i = 0; i < ZYL_PREF_COUNT; ++i) {
        const ZylPreference *pref = &preferences[i];
        if (pref->group != group) continue;
        NSString *title = [self word:@(pref->label)];
        NSString *current = @(getenv(pref->env));
        if (group == Updates || group == Integration) {
            NSButton *check = [NSButton checkboxWithTitle:title target:self action:@selector(preferenceChanged:)];
            check.tag = i;
            check.state = [current isEqual:@"Enabled"] ? NSControlStateValueOn : NSControlStateValueOff;
            if (group == Updates) check.toolTip = [self word:@"UpdateScheduleHint"];
            [rows addObject:@[check]];
            continue;
        }
        NSPopUpButton *field = [NSPopUpButton new];
        field.tag = i;
        field.target = self;
        field.action = @selector(preferenceChanged:);
        [field setAccessibilityLabel:title];
        NSString *hint = @{@"ZYL_LEVEL":@"HintLevel", @"ZYL_FORMAT":@"HintFormat",
                           @"ZYL_PACK_THREADS":@"HintThreads", @"ZYL_EXTRACT_THREADS":@"HintThreads",
                           @"ZYL_CONFLICT":@"HintConflict", @"ZYL_LANGUAGE":@"HintLanguage"}[@(pref->env)];
        if (hint) field.toolTip = [self word:hint];
        for (int j = 0; pref->values[j]; ++j) {
            NSString *value = @(pref->values[j]);
            NSString *text = [self word:[value isEqual:@"0"] ? @"AutoEncoding" : value];
            if (!strcmp(pref->env, "ZYL_FORMAT")) text = value.uppercaseString;
            if (!strcmp(pref->env, "ZYL_LEVEL"))
                text = [self word:@{@"1":@"Fast", @"5":@"Normal", @"9":@"Maximum"}[value]];
            if (!strcmp(pref->env, "ZYL_LANGUAGE"))
                text = [value isEqual:@"System"] ? [self word:@"SystemLanguage"] : ZylLanguageNames()[value];
            [field addItemWithTitle:text];
            field.lastItem.representedObject = value;
            if ([current isEqual:value]) [field selectItem:field.lastItem];
        }
        [field.widthAnchor constraintGreaterThanOrEqualToConstant:180].active = YES;
        [rows addObject:@[[NSTextField labelWithString:[title stringByAppendingString:@":"]], field]];
    }
    if (group == Integration) {
        NSButton *open = [NSButton checkboxWithTitle:[self word:@"OpenInstead"] target:self action:@selector(changeOpenAction:)];
        open.state = [NSUserDefaults.standardUserDefaults boolForKey:@"OpenInstead"];
        [rows addObject:@[open]];
    }
    if (group == Appearance) {
        NSPathControl *folder = [NSPathControl new];
        folder.pathStyle = NSPathStylePopUp;
        folder.URL = [self initialDirectory];
        folder.target = self;
        folder.action = @selector(changeInitialDirectory:);
        folder.allowedTypes = @[UTTypeFolder.identifier];
        folder.editable = YES;
        [folder.widthAnchor constraintLessThanOrEqualToConstant:300].active = YES;
        [rows addObject:@[[NSTextField labelWithString:[[self word:@"StartFolder"] stringByAppendingString:@":"]], folder]];
    }
    if (group == Updates) {
        NSTextField *label = [NSTextField wrappingLabelWithString:[self word:@(update_status())]];
        label.preferredMaxLayoutWidth = 420;
        label.textColor = NSColor.secondaryLabelColor;
        _updateLabel = label;
        [rows addObject:@[label]];
        [rows addObject:@[[NSButton buttonWithTitle:[self word:@"CheckUpdates"] target:self action:@selector(checkNow:)]]];
    }
    NSGridView *grid = [NSGridView gridViewWithViews:rows];
    grid.rowAlignment = NSGridRowAlignmentFirstBaseline;
    if (group != Updates && group != Integration) {
        [grid columnAtIndex:0].xPlacement = NSGridCellPlacementTrailing;
        [grid columnAtIndex:1].xPlacement = NSGridCellPlacementFill;
    } else grid.xPlacement = NSGridCellPlacementLeading;
    NSStackView *stack = [NSStackView stackViewWithViews:@[grid]];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeCenterX;
    if (group == Appearance) {
        NSTextField *hint = [NSTextField labelWithString:[self word:@"LanguageRestart"]];
        hint.font = [NSFont preferredFontForTextStyle:NSFontTextStyleCaption1 options:@{}];
        hint.textColor = NSColor.secondaryLabelColor;
        [stack addArrangedSubview:hint];
    }
    NSView *page = [NSView new];
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [page addSubview:stack];
    [NSLayoutConstraint activateConstraints:@[
        [stack.centerXAnchor constraintEqualToAnchor:page.centerXAnchor],
        [stack.topAnchor constraintEqualToSystemSpacingBelowAnchor:page.topAnchor multiplier:1.5],
        [stack.leadingAnchor constraintGreaterThanOrEqualToSystemSpacingAfterAnchor:page.leadingAnchor multiplier:2],
        [page.bottomAnchor constraintGreaterThanOrEqualToSystemSpacingBelowAnchor:stack.bottomAnchor multiplier:1.5]
    ]];
    return page;
}

- (void)showPreferences {
    if (!_preferencesWindow) {
        NSTabViewController *tabs = [NSTabViewController new];
        tabs.tabStyle = NSTabViewControllerTabStyleToolbar;
        tabs.canPropagateSelectedChildViewControllerTitle = YES;
        NSArray *symbols = @[@"archivebox", @"arrow.down.to.line", @"paintpalette", @"folder", @"arrow.triangle.2.circlepath"];
        CGFloat width = 560;
        for (int group = 0; group < PreferenceGroupCount; ++group) {
            NSViewController *page = [NSViewController new];
            page.title = group == Integration ? @"Finder" : [self word:@(groupLabels[group])];
            page.view = [self preferencePage:group];
            NSSize size = page.view.fittingSize;
            width = MAX(width, size.width);
            page.preferredContentSize = NSMakeSize(width, size.height);
            NSTabViewItem *tab = [NSTabViewItem tabViewItemWithViewController:page];
            tab.image = [NSImage imageWithSystemSymbolName:symbols[group] accessibilityDescription:page.title];
            [tabs addTabViewItem:tab];
        }
        for (NSViewController *page in tabs.childViewControllers)
            page.preferredContentSize = NSMakeSize(width, page.preferredContentSize.height);
        _preferencesWindow = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, 180)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
        _preferencesWindow.releasedWhenClosed = NO;
        _preferencesWindow.tabbingMode = NSWindowTabbingModeDisallowed;
        _preferencesWindow.title = [self word:@"Settings"];
        _preferencesWindow.toolbarStyle = NSWindowToolbarStylePreference;
        _preferencesWindow.contentViewController = tabs;
        _preferencesWindow.toolbar.displayMode = NSToolbarDisplayModeIconAndLabel;
        [_preferencesWindow setContentSize:tabs.childViewControllers.firstObject.preferredContentSize];
        [_preferencesWindow center];
    }
    _updateLabel.stringValue = [self word:@(update_status())];
    [_preferencesWindow makeKeyAndOrderFront:nil];
}

- (void)changeOpenAction:(NSButton *)button {
    [NSUserDefaults.standardUserDefaults setBool:button.state == NSControlStateValueOn forKey:@"OpenInstead"];
}

- (NSURL *)initialDirectory {
    NSURL *url = [NSUserDefaults.standardUserDefaults URLForKey:@"StartFolder"];
    NSNumber *directory = nil;
    if ([url getResourceValue:&directory forKey:NSURLIsDirectoryKey error:nil] && directory.boolValue) return url;
    // Не запрашиваем доступ к защищённым «Документам» при первом запуске.
    return NSFileManager.defaultManager.homeDirectoryForCurrentUser;
}

- (void)changeInitialDirectory:(NSPathControl *)sender {
    NSURL *url = sender.clickedPathItem.URL ?: sender.URL;
    NSNumber *directory = nil;
    if (url.isFileURL && [url getResourceValue:&directory forKey:NSURLIsDirectoryKey error:nil] && directory.boolValue)
        [NSUserDefaults.standardUserDefaults setURL:url forKey:@"StartFolder"];
    sender.URL = [self initialDirectory];
}
