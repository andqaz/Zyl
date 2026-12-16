// История хранит только подтверждённые переходы между каталогами и архивами.
// Асинхронный переход меняет индекс после успешной загрузки.
- (void)recordLocation {
    if (!_directory || _quick) return;
    NSArray *location = @[_directory, _archive ?: @"", _folder ?: @""];
    if (_historyTarget >= 0 && [_history[_historyTarget] isEqual:location]) {
        _position = _historyTarget;
        _historyTarget = -1;
    } else if (_historyTarget < 0 && (_position < 0 || ![_history[_position] isEqual:location])) {
        NSUInteger next = _position + 1;
        [_history removeObjectsInRange:NSMakeRange(next, _history.count - next)];
        [_history addObject:location];
        if (_history.count > 128) [_history removeObjectAtIndex:0];
        _position = _history.count - 1;
    }
    [self pruneNested];
    _back.enabled = _position > 0;
    _forward.enabled = _position + 1 < (NSInteger)_history.count;
}

- (void)goHistory:(NSButton *)sender {
    NSInteger index = _position + (sender == _back ? -1 : 1);
    if (_job.pid || _queue.count || _scan || index < 0 || index >= (NSInteger)_history.count) return;
    NSArray *place = _history[index];
    _historyTarget = index;
    if (![place[1] length]) {
        [self browseDirectory:place[0]];
        if (!_scan) _historyTarget = -1;
    } else if ([_archive isEqual:place[1]]) [self openFolder:place[2]];
    else {
        [self run:@"catalog" source:place[1] target:nil];
        if (!_job.pid) _historyTarget = -1;
    }
}

// Меню переходов транслирует сочетания Finder в действия текущего окна.
- (void)installNavigationMenu:(NSMenu *)menu {
    NSMenu *go = [self submenu:@"GoMenu" in:menu];
    NSArray *commands = @[@"Back", @"Forward", @"Up", @"OpenSelection", @"ReloadLocation", @"Search", @"LocateResult"];
    NSArray *keys = @[@"[", @"]", [NSString stringWithFormat:@"%C", (unichar)NSUpArrowFunctionKey],
                      [NSString stringWithFormat:@"%C", (unichar)NSDownArrowFunctionKey], @"r", @"f", @""];
    for (NSUInteger i = 0; i < commands.count; i++) {
        if (i == 4) [go addItem:NSMenuItem.separatorItem];
        NSMenuItem *item = [go addItemWithTitle:[self word:commands[i]]
            action:@selector(navigateFromMenu:) keyEquivalent:keys[i]];
        item.target = self;
        item.representedObject = commands[i];
    }
    [go addItem:NSMenuItem.separatorItem];
    NSMenuItem *jump = [self command:@"GoToFolder" menu:go action:@selector(navigateFromMenu:) shortcut:@"g"];
    jump.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
}

- (BOOL)canNavigate:(NSString *)command {
    if (!_window.keyWindow || _window.attachedSheet || _job.pid || _scan) return NO;
    if ([command isEqual:@"Search"]) return YES;
    if ([command isEqual:@"LocateResult"]) return _archive && _wholeArchive && _search.stringValue.length &&
        _list.numberOfSelectedRows == 1;
    if ([command isEqual:@"OpenSelection"])
        return _window.firstResponder == _list && _list.numberOfSelectedRows == 1 && !_queue.count;
    if ([command isEqual:@"Up"] && _window.firstResponder != _list) return NO;
    if (_queue.count) return NO;
    if ([command isEqual:@"Back"]) return _back.enabled;
    if ([command isEqual:@"Forward"]) return _forward.enabled;
    return _directory != nil;
}

- (void)navigateFromMenu:(NSMenuItem *)item {
    NSString *command = item.representedObject;
    if (![self canNavigate:command]) return;
    if ([command isEqual:@"Back"]) [self goHistory:_back];
    else if ([command isEqual:@"Forward"]) [self goHistory:_forward];
    else if ([command isEqual:@"Up"]) [self up:nil];
    else if ([command isEqual:@"OpenSelection"]) [self saveEntry:nil];
    else if ([command isEqual:@"Search"]) [_search selectText:nil];
    else if ([command isEqual:@"LocateResult"]) [self locateSearchResult];
    else if ([command isEqual:@"ReloadLocation"]) [self reloadLocation:nil];
    else if ([command isEqual:@"GoToFolder"]) [self goToFolder];
}

- (void)goToFolder {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.directoryURL = _directory;
    panel.prompt = [self word:@"ToolOpen"];
    [panel beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) [self browseDirectory:panel.URL];
    }];
}

- (void)locateSearchResult {
    if (!_archive || _list.numberOfSelectedRows != 1 || _job.pid) return;
    _locateMember = _rows[_list.selectedRow][@"Name"];
    [self openFolder:_locateMember.stringByDeletingLastPathComponent];
    [_window makeFirstResponder:_list];
}
