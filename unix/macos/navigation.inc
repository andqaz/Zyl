// Формирует содержимое текущей папки из каталога архива без распаковки.
// Фильтр меняет только представление, все команды используют полное имя.
- (void)updateStatus {
    if (_job.pid || _quick)
        return;
    NSString *items =
        [[self word:@"EntryCount"] stringByReplacingOccurrencesOfString:@"{0}"
                                                             withString:[@(_rows.count) stringValue]];
    if (!_archive) {
        _status.stringValue = _list.numberOfSelectedRows ? [NSString stringWithFormat:@"%@ · %@: %ld", items,
            [self word:@"SelectionCount"], (long)_list.numberOfSelectedRows] : items;
        return;
    }
    NSString *size = [NSByteCountFormatter stringFromByteCount:_stamp.st_size
                                                    countStyle:NSByteCountFormatterCountStyleFile];
    _status.stringValue =
        [NSString stringWithFormat:@"%@ · %@: %ld · %@", items, [self word:@"SelectionCount"],
                                   (long)_list.numberOfSelectedRows, size];
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    [_window.toolbar validateVisibleItems];
    [self updateStatus];
    [self refreshInspector];
}

- (void)renderFolder {
    NSString *prefix = _folder.length ? [_folder stringByAppendingString:@"/"] : @"";
    NSMutableSet *seen = [NSMutableSet set];
    NSMutableArray *rows = [NSMutableArray array];
    for (NSDictionary *e in _catalog) {
        if (!_archive) {
            if (!_search.stringValue.length || [e[@"Leaf"] localizedCaseInsensitiveContainsString:_search.stringValue])
                [rows addObject:e];
            continue;
        }
        NSString *name = e[@"Name"];
        if (prefix.length && ![name hasPrefix:prefix])
            continue;
        NSString *rest = [name substringFromIndex:prefix.length];
        NSString *leaf = [rest componentsSeparatedByString:@"/"].firstObject;
        if (!leaf.length || [seen containsObject:leaf] ||
            (_search.stringValue.length &&
             ![leaf localizedCaseInsensitiveContainsString:_search.stringValue]))
            continue;
        [seen addObject:leaf];
        BOOL dir = [e[@"Directory"] boolValue] || [rest containsString:@"/"];
        NSString *ext = leaf.pathExtension;
        const ZylFormat *format = dir ? NULL : zylFormatForPath(leaf.UTF8String);
        if (format) ext = @(format->ext);
        NSString *type = dir          ? [self word:@"Folder"]
                         : ext.length ? ext.uppercaseString
                                      : [self word:@"File"];
        [rows addObject:@{
            @"EntryType" : type,
            @"Name" : [prefix stringByAppendingString:leaf],
            @"Directory" : @(dir),
            @"Size" : e[@"Size"],
            @"Leaf" : leaf
        }];
    }
    NSSortDescriptor *foldersFirst = [NSSortDescriptor sortDescriptorWithKey:@"Directory" ascending:NO];
    NSSortDescriptor *byName =
        [NSSortDescriptor sortDescriptorWithKey:@"Leaf"
                                      ascending:YES
                                       selector:@selector(localizedStandardCompare:)];
    NSMutableArray *order = [NSMutableArray arrayWithObject:foldersFirst];
    [order addObjectsFromArray:_list.sortDescriptors];
    [order addObject:byName];
    _rows = [rows sortedArrayUsingDescriptors:order];
    [_list reloadData];
    _pathLabel.stringValue = _archive ? (_folder.length ? [_archive stringByAppendingPathComponent:_folder] : _archive)
                                      : (_directory.path.stringByAbbreviatingWithTildeInPath ?: @"");
    _pathLabel.hidden = !_archive;
    _diskPath.hidden = _archive != nil;
    if (!_archive) _diskPath.URL = _directory;
    _pathLabel.toolTip = _pathLabel.stringValue;
    [_window.toolbar validateVisibleItems];
    [self updateStatus];
    [self refreshInspector];
}

- (void)openFolder:(NSString *)folder {
    _folder = [folder copy];
    _search.stringValue = @"";
    [self renderFolder];
}

- (void)up:(id)sender {
    if (_job.pid) return;
    if (_archive && _folder.length) [self openFolder:_folder.stringByDeletingLastPathComponent];
    else if (_directory) [self browseDirectory:_archive ? _directory : _directory.URLByDeletingLastPathComponent];
}

- (void)controlTextDidChange:(NSNotification *)note {
    if (note.object == _search)
        [self renderFolder];
}

- (void)chooseEncoding:(id)sender {
    if (_queue.count || _job.pid) {
        [self updateEncoding];
        return;
    }
    setenv("ZYL_ENCODING", [_encoding.selectedItem.representedObject UTF8String], 1);
    [self run:@"catalog" source:_archive target:nil];
}

- (void)updateEncoding {
    [_encoding removeAllItems];
    NSString *detected = _catalog.firstObject[@"AutoEncoding"];
    NSString *automatic = [self word:@"AutoEncoding"];
    [_encoding addItemWithTitle:detected.length
                                    ? [NSString stringWithFormat:@"%@ (%@)", automatic, detected]
                                    : automatic];
    _encoding.lastItem.representedObject = @"0";
    for (NSString *v in @[
             @"866", @"1251", @"437", @"850", @"1250", @"1252", @"1253", @"1254", @"1255", @"1256", @"932",
             @"936", @"949", @"950"
         ]) {
        [_encoding addItemWithTitle:[@"CP" stringByAppendingString:v]];
        _encoding.lastItem.representedObject = v;
    }
    for (NSMenuItem *item in _encoding.itemArray)
        if ([item.representedObject isEqual:@(getenv("ZYL_ENCODING"))])
            [_encoding selectItem:item];
    _encoding.hidden = ![_archive.pathExtension.lowercaseString isEqual:@"zip"];
}

- (void)followPath:(NSPathControl *)sender {
    if (sender.clickedPathItem.URL) [self browseDirectory:sender.clickedPathItem.URL];
}

- (NSStackView *)navigation {
    NSButton *up = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"chevron.up" accessibilityDescription:[self word:@"Up"]] target:self action:@selector(up:)];
    NSButton *refresh = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"arrow.clockwise" accessibilityDescription:nil] target:self action:@selector(reloadLocation:)];
    up.bordered = refresh.bordered = NO;
    refresh.toolTip = [@{@"ru":@"Обновить", @"kk":@"Жаңарту"} objectForKey:_language] ?: @"Refresh";
    [refresh setAccessibilityLabel:refresh.toolTip];
    up.toolTip = [self word:@"Up"];
    _diskPath = [NSPathControl new];
    _diskPath.target = self;
    _diskPath.action = @selector(followPath:);
    _diskPath.editable = NO;
    [_diskPath setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_diskPath setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    _pathLabel = [NSTextField labelWithString:@"/"];
    _pathLabel.hidden = YES;
    [_pathLabel setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_pathLabel setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    _pathLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _encoding = [NSPopUpButton new];
    _encoding.target = self;
    _encoding.action = @selector(chooseEncoding:);
    _encoding.hidden = YES;
    _search = [NSSearchField new];
    _search.delegate = (id<NSSearchFieldDelegate>)self;
    _search.placeholderString = [self word:@"Search"];
    [_search.widthAnchor constraintEqualToConstant:170].active = YES;
    _batchToggle =
        [NSButton checkboxWithTitle:[self word:@"BatchMode"] target:self action:@selector(toggleBatch:)];
    _batchToggle.toolTip = [self word:@"BatchHint"];
    return [NSStackView stackViewWithViews:@[ up, refresh, _diskPath, _pathLabel, _batchToggle, _search ]];
}
