// Меню пакетных операций AppKit. Очередь принадлежит документу до успешного
// завершения транзакции; закрытие окна и Cmd-Q проходят одну проверку.
- (void)installArchiveMenu:(NSMenu *)menu {
    NSMenu *edits = [self submenu:@"Archive" in:menu];
    _editMenu = edits;
    [self addArchiveCommands:edits];
    [self command:@"ExtractAll" menu:edits action:@selector(extractAll:) shortcut:@""];
    NSArray *labels = @[
        @"AddFiles", @"RemoveEntries", @"ReplaceEntry", @"RenameEntry", @"ReviewChanges", @"UndoEdit",
        @"ToolSave", @"ExtractSelected", @"QueueEdit"
    ];
    NSArray *commands =
        @[ @"add", @"delete", @"replace", @"rename", @"review", @"undo", @"save", @"selected", @"edited" ];
    for (NSUInteger i = 0; i < labels.count; i++) {
        NSMenuItem *item = [edits addItemWithTitle:[self word:labels[i]]
                                            action:@selector(editAction:)
                                     keyEquivalent:i == 6 ? @"s" : @""];
        if ([commands[i] isEqual:@"rename"]) {
            item.keyEquivalent = [NSString stringWithFormat:@"%C", (unichar)NSF2FunctionKey];
            item.keyEquivalentModifierMask = 0;
        }
        item.target = self;
        item.representedObject = commands[i];
        if ([commands[i] isEqual:@"delete"])
            item.keyEquivalent = [NSString stringWithFormat:@"%C", (unichar)NSBackspaceCharacter];
    }
}

- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (item.action == @selector(archiveFileAction:))
        return [self archiveCommand:item.representedObject perform:NO];
    if (item.action == @selector(open:) || item.action == @selector(create:))
        return !_job.pid && !_queue.count && !_window.attachedSheet;
    // AppKit запрашивает контекстное меню таблицы до активации её окна.
    // Для команд главного меню по-прежнему нужен фокус документа.
    if (item.action == @selector(extractAll:) || item.action == @selector(extract:) || item.action == @selector(testArchive:)) {
        if (item.action == @selector(extractAll:) && !_archive) return NO;
        return (_window.keyWindow || (item.menu && item.menu == _list.menu)) && [self canRunArchiveCommand];
    }
    if (item.action == @selector(saveEntry:))
        return !_job.pid && _list.numberOfSelectedRows == 1;
    if (item.action == @selector(toggleDetails:) || item.action == @selector(toggleNavigationSidebar:)) {
        NSSplitViewItem *pane = item.action == @selector(toggleDetails:) ? _inspector : _split.splitViewItems.firstObject;
        item.state = pane.collapsed ? NSControlStateValueOff : NSControlStateValueOn;
        return _window.keyWindow;
    }
    if (item.action == @selector(navigateFromMenu:)) return [self canNavigate:item.representedObject];
    if (item.action == @selector(fileTool:)) return [self toolAvailable:item.representedObject];
    if (item.action == @selector(utility:)) {
        NSString *kind = item.representedObject;
        if ([kind isEqual:@"Settings"] || [kind isEqual:@"CheckUpdates"])
            return !_job.pid && !_queue.count;
        if ([kind isEqual:@"Properties"])
            return _archive != nil;
    }
    if (item.action != @selector(editAction:))
        return YES;
    if (!_archive || _job.pid)
        return NO;
    NSString *op = item.representedObject;
    if (![self canEditArchive] && ![op isEqual:@"selected"]) return NO;
    if ([@[ @"review", @"undo", @"save" ] containsObject:op])
        return _queue.count > 0;
    if ([op isEqual:@"add"])
        return YES;
    if ([op isEqual:@"selected"] || [op isEqual:@"delete"])
        return _list.numberOfSelectedRows > 0;
    return _list.numberOfSelectedRows == 1 &&
           (![op isEqual:@"replace"] || ![_rows[_list.selectedRow][@"Directory"] boolValue]);
}

- (void)refreshQueue {
    _window.documentEdited = _queue.count > 0;
    _batchToggle.enabled = [self canEditArchive];
    for (NSToolbarItem *item in _window.toolbar.items)
        if ([item.itemIdentifier isEqual:@"ToolSave"])
            item.label = [NSString stringWithFormat:@"%@ (%zu)", [self word:@"ToolSave"], _queue.count];
    [_window.toolbar validateVisibleItems];
}

- (void)toggleBatch:(id)sender {
    if (_queue.count && _batchToggle.state != NSControlStateValueOn) {
        _batchToggle.state = NSControlStateValueOn;
        [self showError:[self word:@"SaveBeforeEncoding"]];
    }
}

- (void)toolbarEdit:(NSToolbarItem *)item {
    NSMenuItem *command = [NSMenuItem new];
    command.representedObject = [item.itemIdentifier isEqual:@"ToolAdd"] ? @"add" : @"delete";
    [self editAction:command];
}

- (void)commitImmediate {
    _scheduledSave = NO;
    if (_batchToggle.state != NSControlStateValueOn)
        [self saveQueue:nil];
}

// Finder может передать другое имя того же файла или папку с самим архивом.
- (BOOL)sourceIncludesArchive:(NSString *)path {
    struct stat source;
    if (stat(path.fileSystemRepresentation, &source)) return NO;
    if (source.st_dev == _stamp.st_dev && source.st_ino == _stamp.st_ino) return YES;
    if (!S_ISDIR(source.st_mode)) return NO;
    NSURLRelationship relation;
    return [NSFileManager.defaultManager getRelationship:&relation
        ofDirectoryAtURL:[NSURL fileURLWithPath:path.stringByResolvingSymlinksInPath isDirectory:YES]
        toItemAtURL:[NSURL fileURLWithPath:_archive.stringByResolvingSymlinksInPath isDirectory:NO]
        error:nil] && relation == NSURLRelationshipContains;
}

- (void)queueOp:(NSString *)op name:(NSString *)name target:(NSString *)target {
    if (![self canEditArchive]) return;
    if (([op isEqual:@"add"] || [op isEqual:@"replace"]) && [self sourceIncludesArchive:target]) {
        [self showError:[self word:@"ArchiveDestinationConflict"]];
        return;
    }
    if ([op isEqual:@"add"]) {
        NSString *prefix = [name stringByAppendingString:@"/"];
        for (NSDictionary *row in _catalog) {
            NSString *entry = row[@"Name"];
            if (![entry isEqual:name] && ![entry hasPrefix:prefix])
                continue;
            NSAlert *a = [NSAlert new];
            a.messageText = name;
            BOOL dir = NO;
            [NSFileManager.defaultManager fileExistsAtPath:target isDirectory:&dir];
            BOOL existingDir = [entry hasPrefix:prefix] || [row[@"Directory"] boolValue];
            [a addButtonWithTitle:[self word:@"ConflictBoth"]];
            [a addButtonWithTitle:[self word:@"ConflictSkip"]].keyEquivalent = @"\033";
            if (dir == existingDir)
                [a addButtonWithTitle:[self word:@"ConflictReplace"]].hasDestructiveAction = YES;
            NSModalResponse response = [a runModal];
            if (response == NSAlertFirstButtonReturn)
                name = [self freeMember:name taken:[self reservedMembers]];
            else if (response == NSAlertThirdButtonReturn && dir == existingDir)
                op = dir ? @"merge" : @"replace";
            else return;
            break;
        }
    }
    int err = zyl_enqueue(&_queue, op.UTF8String, name.UTF8String, target.UTF8String);
    if (err) {
        _batchToggle.state = NSControlStateValueOn;
        [self showError:err == EEXIST ? [self word:@"BatchOverlap"]
                                      : [NSString stringWithUTF8String:strerror(err)]];
        return;
    }
    [self refreshQueue];
    if (_batchToggle.state != NSControlStateValueOn && !_scheduledSave) {
        _scheduledSave = YES;
        [self performSelector:@selector(commitImmediate) withObject:nil afterDelay:0];
    }
}

- (void)saveQueue:(id)sender {
    if (_job.pid || !_queue.count)
        return;
    if (![self currentArchiveUnchanged]) {
        [self showError:[self word:@"UpdateLocked"]];
        return;
    }
    int err = zyl_manifest(&_queue);
    if (err) {
        [self showError:[NSString stringWithUTF8String:strerror(err)]];
        return;
    }
    [self run:@"batch" source:_archive target:[NSString stringWithUTF8String:_queue.manifest]];
}

- (void)editAction:(NSMenuItem *)sender {
    NSString *op = sender.representedObject;
    if ([op isEqual:@"edited"]) {
        if (_editing && !strcmp(_editing->archive, _archive.fileSystemRepresentation))
            [self queueOp:@"replace" name:@(_editing->member) target:@(_editing->path)];
        return;
    }
    if ([op isEqual:@"selected"]) {
        [self extractSelection];
        return;
    }
    if ([op isEqual:@"save"]) {
        [self saveQueue:nil];
        return;
    }
    if ([op isEqual:@"undo"]) {
        zyl_undo(&_queue);
        [self refreshQueue];
        return;
    }
    if ([op isEqual:@"review"]) {
        NSMutableArray *lines = [NSMutableArray array];
        NSDictionary *labels = @{
            @"merge" : @"ToolAdd",
            @"add" : @"ToolAdd",
            @"delete" : @"ToolDelete",
            @"rename" : @"RenameEntry",
            @"copy" : @"Copy",
            @"file" : @"NewFile",
            @"folder" : @"NewFolder",
            @"replace" : @"ConflictReplace"
        };
        for (size_t i = 0; i < _queue.count; i++) {
            ZylEdit e = _queue.edits[i];
            NSString *kind = @(e.op);
            [lines addObject:[NSString stringWithFormat:@"%@  %@%@", [self word:labels[kind]], @(e.name),
                                                        ([kind isEqual:@"rename"] || [kind isEqual:@"copy"])
                                                            ? [@" → " stringByAppendingString:@(e.target)]
                                                            : @""]];
        }
        NSAlert *a = [NSAlert new];
        a.messageText = [self word:@"ReviewChanges"];
        a.informativeText = [lines componentsJoinedByString:@"\n"];
        [a beginSheetModalForWindow:_window completionHandler:nil];
        return;
    }
    NSInteger row = _list.selectedRow;
    NSString *name = row >= 0 ? _rows[row][@"Name"] : nil;
    if ([name hasSuffix:@"/"])
        name = [name substringToIndex:name.length - 1];
    if ([op isEqual:@"delete"]) {
        if (_batchToggle.state != NSControlStateValueOn) {
            NSAlert *a = [NSAlert new];
            a.messageText = [self word:@"ConfirmRemove"];
            [a addButtonWithTitle:[self word:@"ToolDelete"]];
            [a addButtonWithTitle:[self word:@"Cancel"]];
            if ([a runModal] != NSAlertFirstButtonReturn)
                return;
        }
        [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
          NSString *n = self->_rows[i][@"Name"];
          [self queueOp:op name:[n hasSuffix:@"/"] ? [n substringToIndex:n.length - 1] : n target:@""];
        }];
        return;
    }
    if ([op isEqual:@"rename"] && name) {
        NSAlert *a = [NSAlert new];
        a.messageText = [self word:@"RenameEntry"];
        NSTextField *field = [NSTextField textFieldWithString:name.lastPathComponent];
        field.bezelStyle=NSTextFieldRoundedBezel;
          field.frame = NSMakeRect(0, 0, 300, 24);
        a.accessoryView = field;
        [a addButtonWithTitle:[self word:@"RenameEntry"]];
        [a addButtonWithTitle:[self word:@"Cancel"]];
        [a beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse answer) {
                    if (answer != NSAlertFirstButtonReturn)
                        return;
                    NSString *v = field.stringValue;
                    if (!v.length || [v containsString:@"/"] || [v isEqual:@"."] || [v isEqual:@".."]) {
                        [self showError:[self word:@"Invalid"]];
                        return;
                    }
                    [self
                        queueOp:op
                           name:name
                         target:[name.stringByDeletingLastPathComponent stringByAppendingPathComponent:v]];
                  }];
        return;
    }
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    BOOL add = [op isEqual:@"add"];
    panel.allowsMultipleSelection = add;
    panel.canChooseDirectories = add;
    NSString *folder = row >= 0 && [_rows[row][@"Directory"] boolValue]
                           ? name
                           : (name ? name.stringByDeletingLastPathComponent : _folder);
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse answer) {
                    if (answer != NSModalResponseOK)
                        return;
                    for (NSURL *url in panel.URLs) {
                        NSString *member =
                            add ? [(folder ?: @"") stringByAppendingPathComponent:url.lastPathComponent]
                                : name;
                        [self queueOp:op name:member target:url.path];
                    }
                  }];
}

- (BOOL)confirmQueueClose {
    if (!_job.pid && _archive) {
        for (ZylCopy *c = _copies; c; c = c->next)
            if (!strcmp(c->archive, _archive.fileSystemRepresentation) && zyl_copy_changed(c)) {
                int err = zyl_enqueue(&_queue, "replace", c->member, c->path);
                if (err && err != EEXIST) {
                    [self showError:@(strerror(err))];
                    return NO;
                }
            }
    }
    if (!_queue.count)
        return YES;
    if (_job.pid) {
        [self cancel:nil];
        return NO;
    }
    NSAlert *a = [NSAlert new];
    a.messageText = [self word:@"SaveOnClose"];
    [a addButtonWithTitle:[self word:@"ToolSave"]];
    [a addButtonWithTitle:[self word:@"Cancel"]];
    [a addButtonWithTitle:[self word:@"DiscardEdits"]];
    NSModalResponse choice = [a runModal];
    if (choice == NSAlertThirdButtonReturn) {
        zyl_clear(&_queue);
        return YES;
    }
    if (choice == NSAlertFirstButtonReturn) {
        _closeAfterSave = YES;
        [self saveQueue:nil];
    }
    return NO;
}
