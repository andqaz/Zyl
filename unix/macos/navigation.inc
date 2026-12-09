// Формирует содержимое текущей папки из каталога архива без распаковки.
// Фильтр меняет только представление, все команды используют полное имя.
- (void)updateStatus {
    if (!_archive || _job.pid || _quick)
        return;
    NSString *items =
        [[self word:@"EntryCount"] stringByReplacingOccurrencesOfString:@"{0}"
                                                             withString:[@(_rows.count) stringValue]];
    NSString *size = [NSByteCountFormatter stringFromByteCount:_stamp.st_size
                                                    countStyle:NSByteCountFormatterCountStyleFile];
    _status.stringValue =
        [NSString stringWithFormat:@"%@ · %@: %ld · %@", items, [self word:@"SelectionCount"],
                                   (long)_list.numberOfSelectedRows, size];
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    [_window.toolbar validateVisibleItems];
    [self updateStatus];
}

- (void)renderFolder {
    NSString *prefix = _folder.length ? [_folder stringByAppendingString:@"/"] : @"";
    NSMutableSet *seen = [NSMutableSet set];
    NSMutableArray *rows = [NSMutableArray array];
    for (NSDictionary *e in _catalog) {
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
    _pathLabel.stringValue = _folder.length ? _folder : @"/";
    [self updateStatus];
}

- (void)openFolder:(NSString *)folder {
    _folder = [folder copy];
    _search.stringValue = @"";
    [self renderFolder];
}

- (void)up:(id)sender {
    [self openFolder:_folder.stringByDeletingLastPathComponent];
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

- (NSStackView *)navigation {
    NSButton *up = [NSButton buttonWithTitle:@"↑" target:self action:@selector(up:)];
    up.toolTip = [self word:@"Up"];
    _pathLabel = [NSTextField labelWithString:@"/"];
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
    return [NSStackView stackViewWithViews:@[ up, _pathLabel, _batchToggle, _encoding, _search ]];
}
