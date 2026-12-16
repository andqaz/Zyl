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
        _status.toolTip = _status.stringValue;
        return;
    }
    NSString *size = [NSByteCountFormatter stringFromByteCount:_stamp.st_size
                                                    countStyle:NSByteCountFormatterCountStyleFile];
    _status.stringValue =
        [NSString stringWithFormat:@"%@ · %@: %ld · %@", items, [self word:@"SelectionCount"],
                                   (long)_list.numberOfSelectedRows, size];
    _status.toolTip = _status.stringValue;
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    if (!_archive) {
        NSInteger column = [_list columnWithIdentifier:@"Name"];
        [_list enumerateAvailableRowViewsUsingBlock:^(NSTableRowView *view, NSInteger row) {
            NSTableCellView *cell = [view viewAtColumn:column];
            ZylSelectionIcon *icon = (ZylSelectionIcon *)cell.imageView.superview;
            [icon showSelected:[self->_list isRowSelected:row]];
        }];
    }
    [_window.toolbar validateVisibleItems];
    [self updateStatus];
    [self refreshInspector];
}

- (NSArray *)filteredRows:(NSArray *)catalog archive:(BOOL)archive prefix:(NSString *)prefix
                 query:(NSString *)query global:(BOOL)global sort:(NSArray *)sort ticket:(NSOperation *)ticket {
    ZylQuery *filter = query.length ? [[ZylQuery alloc] initWithString:query] : nil;
    NSCalendar *calendar = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
    NSMutableSet *seen = [NSMutableSet set];
    NSMutableArray *rows = [NSMutableArray array];
    for (NSDictionary *e in catalog) @autoreleasepool {
        if (ticket.cancelled) return nil;
        if (!archive) {
            NSUInteger day = 0;
            if (filter.limits.count && ![e[@"Modified"] isEqual:NSDate.distantPast]) {
                NSDateComponents *date = [calendar components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay fromDate:e[@"Modified"]];
                day = date.year * 10000 + date.month * 100 + date.day;
            }
            if (!filter || [filter matches:e[@"Leaf"] size:e[@"Size"] day:day directory:[e[@"Directory"] boolValue]])
                [rows addObject:e];
            continue;
        }
        NSString *name = e[@"Name"];
        if (prefix.length && ![name hasPrefix:prefix]) continue;
        NSString *rest = [name substringFromIndex:prefix.length];
        NSRange slash = [rest rangeOfString:@"/"];
        BOOL implicit = !global && slash.location != NSNotFound;
        NSString *leaf = global ? name.lastPathComponent : implicit ? [rest substringToIndex:slash.location] : rest;
        NSString *member = global ? ([name hasSuffix:@"/"] ? [name substringToIndex:name.length-1] : name)
                                  : [prefix stringByAppendingString:leaf];
        BOOL dir = implicit || [e[@"Directory"] boolValue];
        NSUInteger day = implicit ? 0 : [e[@"ModifiedDay"] unsignedIntegerValue];
        if (!leaf.length || [seen containsObject:member] ||
            (filter && ![filter matches:leaf size:e[@"Size"] day:day directory:dir])) continue;
        [seen addObject:member];
        NSString *ext = leaf.pathExtension;
        const ZylFormat *format = dir ? NULL : zylFormatForPath(leaf.UTF8String);
        if (format) ext = @(format->ext);
        NSString *type = dir          ? [self word:@"Folder"]
                         : ext.length ? ext.uppercaseString
                                      : [self word:@"File"];
        NSDate *date = nil;
        if (day) {
            date = [calendar dateWithEra:1 year:day / 10000 month:day / 100 % 100
                day:day % 100 hour:12 minute:0 second:0 nanosecond:0];
        }
        [rows addObject:@{
            @"Modified": date ?: NSDate.distantPast,
            @"EntryType" : type,
            @"Name" : member,
            @"Display" : global ? member : leaf,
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
    [order addObjectsFromArray:sort];
    [order addObject:byName];
    return ticket.cancelled ? nil : [rows sortedArrayUsingDescriptors:order];
}

- (void)renderFolder {
    [_filter cancel];
    _filter = nil;
    NSString *query = _search.stringValue;
    BOOL archive = _archive != nil;
    BOOL global = archive && _wholeArchive && query.length;
    NSString *prefix = !global && _folder.length ? [_folder stringByAppendingString:@"/"] : @"";
    NSArray *catalog = _catalog, *sort = _list.sortDescriptors;
    if (archive != (_search.searchMenuTemplate != nil))
        _search.searchMenuTemplate = archive ? [self searchScopeMenu] : nil;
    _search.toolTip = [self word:@"SearchHint"];
    if (catalog.count < 4000) {
        [self showRows:[self filteredRows:catalog archive:archive prefix:prefix query:query global:global sort:sort ticket:nil]];
        return;
    }
    // Старые строки нельзя выбирать во время смены архива или фильтра.
    [_list deselectAll:nil];
    _rows = @[];
    [_list reloadData];
    _status.stringValue = [self word:@"Busy"];
    NSBlockOperation *operation = [NSBlockOperation new];
    _filter = operation;
    __weak NSOperation *ticket = operation;
    [operation addExecutionBlock:^{
        NSOperation *job = ticket;
        NSArray *rows = [self filteredRows:catalog archive:archive prefix:prefix query:query global:global sort:sort ticket:job];
        if (!rows || job.cancelled) return;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (job != self->_filter || job.cancelled) return;
            self->_filter = nil;
            [self showRows:rows];
        });
    }];
    [_browserQueue addOperation:operation];
}

- (NSMenu *)searchScopeMenu {
    NSMenu *menu = [NSMenu new];
    for (NSString *key in @[@"Search", @"SearchAll"]) {
        NSMenuItem *item = [menu addItemWithTitle:[self word:key] action:@selector(changeSearchScope:) keyEquivalent:@""];
        item.target = self;
        item.tag = [key isEqual:@"SearchAll"];
        item.state = item.tag == _wholeArchive ? NSControlStateValueOn : NSControlStateValueOff;
    }
    return menu;
}

- (void)changeSearchScope:(NSMenuItem *)item {
    _wholeArchive = item.tag != 0;
    _search.searchMenuTemplate = [self searchScopeMenu];
    [self renderFolder];
}

- (void)showRows:(NSArray *)rows {
    _rows = rows;
    [_list deselectAll:nil];
    [_list reloadData];
    if (_locateMember) {
        NSUInteger index = [_rows indexOfObjectPassingTest:^BOOL(NSDictionary *row, NSUInteger idx, BOOL *stop) {
            return [row[@"Name"] isEqual:self->_locateMember];
        }];
        _locateMember = nil;
        if (index != NSNotFound) {
            [_list selectRowIndexes:[NSIndexSet indexSetWithIndex:index] byExtendingSelection:NO];
            [_list scrollRowToVisible:index];
        }
    }
    _pathLabel.stringValue = _archive ? (_folder.length ? [[self archiveLabel] stringByAppendingPathComponent:_folder] : [self archiveLabel])
                                      : (_directory.path.stringByAbbreviatingWithTildeInPath ?: @"");
    if (_archive && _wholeArchive && _search.stringValue.length) _pathLabel.stringValue = [self archiveLabel];
    _pathLabel.toolTip = _pathLabel.stringValue;
    if (_archive && _nested[_archive]) {
        // В узкой строке оставляем видимой всю цепочку имён архивов.
        NSString *root = [self outerPath:_archive];
        _pathLabel.stringValue = [_pathLabel.stringValue substringFromIndex:root.length - root.lastPathComponent.length];
    }
    _pathLabel.hidden = !_archive;
    _diskPath.hidden = _archive != nil;
    if (!_archive) {
        // В длинной цепочке NSPathControl оставляет от названия последней папки одну букву.
        _diskPath.pathStyle = _directory.pathComponents.count > 5 ? NSPathStylePopUp : NSPathStyleStandard;
        _diskPath.URL = _directory;
        _diskPath.toolTip = _directory.path;
    }
    [self recordLocation];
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
    else if (_archive && _nested[_archive]) {
        _returnFolder = _nested[_archive][@"folder"];
        [self run:@"catalog" source:_nested[_archive][@"parent"] target:nil];
    }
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
    NSString *base = _archive;
    if (base && !zylFormatForPath(base.UTF8String) && isArchiveFile(base))
        base = base.stringByDeletingPathExtension;
    _encoding.hidden = ![base.pathExtension.lowercaseString isEqual:@"zip"];
}

- (void)followPath:(NSPathControl *)sender {
    if (sender.clickedPathItem.URL) [self browseDirectory:sender.clickedPathItem.URL];
}

- (NSStackView *)navigation {
    _back = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"chevron.backward" accessibilityDescription:[self word:@"Back"]] target:self action:@selector(goHistory:)];
    _forward = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"chevron.forward" accessibilityDescription:[self word:@"Forward"]] target:self action:@selector(goHistory:)];
    _back.enabled = _forward.enabled = NO;
    _back.toolTip = [self word:@"Back"];
    _forward.toolTip = [self word:@"Forward"];
    NSButton *up = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"chevron.up" accessibilityDescription:[self word:@"Up"]] target:self action:@selector(up:)];
    NSButton *refresh = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"arrow.clockwise" accessibilityDescription:nil] target:self action:@selector(reloadLocation:)];
    for (NSButton *button in @[_back, _forward, up, refresh]) {
        button.bordered = NO;
        [button.widthAnchor constraintEqualToConstant:26].active = YES;
        [button.heightAnchor constraintEqualToConstant:28].active = YES;
    }
    refresh.toolTip = [self word:@"ReloadLocation"];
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
    _encoding.toolTip = [self word:@"HintEncoding"];
    _encoding.target = self;
    _encoding.action = @selector(chooseEncoding:);
    _encoding.hidden = YES;
    _search = [NSSearchField new];
    _search.delegate = (id<NSSearchFieldDelegate>)self;
    _search.placeholderString = [self word:@"SearchShort"];
    _search.toolTip = [self word:@"SearchHint"];
    [_search setAccessibilityLabel:_search.toolTip];
    [_search.widthAnchor constraintEqualToConstant:170].active = YES;
    _batchToggle =
        [NSButton checkboxWithTitle:[self word:@"BatchMode"] target:self action:@selector(toggleBatch:)];
    _batchToggle.toolTip = [self word:@"BatchHint"];
    _operationsButton = [self operationButton:@"checklist" title:@"Operations" action:@selector(toggleOperations:)];
    _operationsButton.title = @"";
    _operationsButton.toolTip = [self word:@"HintOperations"];
    _operationsButton.imagePosition = NSImageLeft;
    [_operationsButton setAccessibilityLabel:[self word:@"Operations"]];
    NSStackView *bar = [NSStackView stackViewWithViews:@[_back, _forward, up, refresh, _diskPath, _pathLabel, _search, _operationsButton]];
    bar.spacing = 5;
    return bar;
}
