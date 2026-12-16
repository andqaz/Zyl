// Управляет файловыми командами таблицы AppKit. Буфер хранит только имена
// открытого документа. Кодек читает содержимое в дочернем процессе при сохранении.
- (void)addArchiveCommands:(NSMenu *)menu {
    for (NSArray *spec in @[@[@"NewFolder", @"folder", @"N"], @[@"NewFile", @"file", @""],
                            @[@"Cut", @"cut", @""], @[@"Copy", @"copy", @""],
                            @[@"Paste", @"paste", @""], @[@"Duplicate", @"duplicate", @"d"]]) {
        NSMenuItem *item = [menu addItemWithTitle:[self word:spec[0]] action:@selector(archiveFileAction:)
                                   keyEquivalent:spec[2]];
        item.representedObject = spec[1];
        item.target = self;
    }
    [menu addItem:NSMenuItem.separatorItem];
}

- (NSArray<NSString *> *)archiveSelection {
    NSMutableArray *names = [NSMutableArray array];
    [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
        [names addObject:self->_rows[i][@"Name"]];
    }];
    return names;
}

- (void)createArchiveMember:(NSString *)kind {
    BOOL folder = [kind isEqual:@"folder"];
    NSString *title = [self word:folder ? @"NewFolder" : @"NewFile"];
    NSAlert *alert = [NSAlert new];
    alert.messageText = title;
    NSTextField *field = [NSTextField textFieldWithString:folder ? title : [title stringByAppendingString:@".txt"]];
    field.frame = NSMakeRect(0, 0, 300, 24);
    alert.accessoryView = field;
    [alert addButtonWithTitle:[self word:@"Create"]];
    [alert addButtonWithTitle:[self word:@"Cancel"]];
    alert.window.initialFirstResponder = field;
    [alert beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result != NSAlertFirstButtonReturn) return;
        NSString *name = field.stringValue;
        if (!name.length || [name isEqual:@"."] || [name isEqual:@".."] ||
            [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location != NSNotFound ||
            [name containsString:@"/"] || [name containsString:@"\\"]) {
            [self showError:[self word:@"Invalid"]];
            return;
        }
        NSString *path = [(self->_folder ?: @"") stringByAppendingPathComponent:name];
        NSString *prefix = [path stringByAppendingString:@"/"];
        for (NSDictionary *entry in self->_catalog) {
            NSString *member = entry[@"Name"];
            if ([member isEqual:path] || [member hasPrefix:prefix]) {
                [self showError:[self word:@"Exists"]];
                return;
            }
        }
        [self queueOp:kind name:path target:@""];
    }];
    [field selectText:nil];
}

// Учитывает неявные папки ZIP и имена, уже зарезервированные в очереди.
- (NSMutableSet<NSString *> *)reservedMembers {
    NSMutableSet *taken = [NSMutableSet set];
    for (NSDictionary *row in _catalog) {
        NSString *path = row[@"Name"];
        while (path.length) {
            if ([taken containsObject:path]) break;
            [taken addObject:path];
            NSString *parent = path.stringByDeletingLastPathComponent;
            if ([path isEqual:parent]) break;
            path = parent;
        }
    }
    for (size_t i = 0; i < _queue.count; i++) {
        ZylEdit edit = _queue.edits[i];
        [taken addObject:@(edit.name)];
        if (!strcmp(edit.op,"copy") || !strcmp(edit.op,"rename")) [taken addObject:@(edit.target)];
    }
    return taken;
}

// Сохраняет расширение файла при вставке и выборе «Сохранить оба» в Finder.
- (NSString *)freeMember:(NSString *)path taken:(NSSet<NSString *> *)taken {
    NSString *leaf = path.lastPathComponent;
    NSString *dest = path;
    for (NSUInteger i = 2; [taken containsObject:dest]; i++) {
        NSString *copy = [leaf.stringByDeletingPathExtension stringByAppendingFormat:@" (%lu)", (unsigned long)i];
        if (leaf.pathExtension.length) copy = [copy stringByAppendingPathExtension:leaf.pathExtension];
        dest = [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:copy];
    }
    return dest;
}

// Вся группа либо попадает в очередь, либо откатывается до исходной длины.
- (void)pasteMembers:(NSArray<NSString *> *)names move:(BOOL)move duplicate:(BOOL)duplicate {
    NSMutableSet *taken = [self reservedMembers];
    size_t start = _queue.count;
    for (NSString *name in names) {
        NSString *parent = duplicate ? name.stringByDeletingLastPathComponent : (_folder ?: @"");
        NSString *leaf = name.lastPathComponent;
        NSString *dest = [parent stringByAppendingPathComponent:leaf];
        if (move && [dest isEqual:name]) continue;
        dest = [self freeMember:dest taken:taken];
        int err = zyl_enqueue(&_queue, move ? "rename" : "copy", name.UTF8String, dest.UTF8String);
        if (err) {
            while (_queue.count > start) zyl_undo(&_queue);
            [self showError:[self word:err == EEXIST ? @"BatchOverlap" : @"Invalid"]];
            return;
        }
        [taken addObject:dest];
    }
    if (_queue.count == start) return;
    if (move) _clipboardMembers = nil;
    [self refreshQueue];
    [self commitImmediate];
}

- (NSPasteboard *)archivePasteboard { return NSPasteboard.generalPasteboard; }

- (BOOL)archiveCommand:(NSString *)action perform:(BOOL)perform {
    if (!_archive || ![self canEditArchive] || _job.pid || _window.attachedSheet || _filter) return NO;
    BOOL create = [action isEqual:@"file"] || [action isEqual:@"folder"];
    BOOL moveHere = [action isEqual:@"moveHere"];
    BOOL paste = [action isEqual:@"paste"] || moveHere;
    BOOL duplicate = [action isEqual:@"duplicate"];
    NSPasteboard *board = [self archivePasteboard];
    BOOL local = paste && _clipboardMembers.count && [_clipboardArchive isEqual:_archive] &&
                 _clipboardRevision == board.changeCount;
    if (moveHere && !local) return NO;
    if (paste && !local && ![board.types containsObject:NSPasteboardTypeFileURL]) return NO;
    if (!create && !paste && !_list.numberOfSelectedRows) return NO;
    if (!perform) return YES;
    if (create) [self createArchiveMember:action];
    else if (duplicate) [self pasteMembers:[self archiveSelection] move:NO duplicate:YES];
    else if (local) [self pasteMembers:_clipboardMembers move:moveHere || _clipboardMove duplicate:NO];
    else if (paste) [self zylFiles:board userData:@"add" error:NULL];
    else {
        _clipboardMembers = [self archiveSelection];
        _clipboardArchive = _archive;
        _clipboardMove = [action isEqual:@"cut"];
        [board clearContents];
        [board setString:@"1" forType:@"io.github.andqaz.zyl.archive-selection"];
        _clipboardRevision = board.changeCount;
    }
    return YES;
}

- (void)archiveFileAction:(NSMenuItem *)item {
    [self archiveCommand:item.representedObject perform:YES];
}
