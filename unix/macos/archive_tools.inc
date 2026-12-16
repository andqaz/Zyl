// Системные панели для пакетной конвертации и проверки SHA-256.
// Новые архивы всегда получают отдельные имена, исходник не заменяется.
- (NSArray<NSString *> *)archiveInputs {
    if (_archive) return @[_archive];
    NSMutableArray *paths = [NSMutableArray array];
    [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger row, BOOL *stop) {
        NSDictionary *entry = self->_rows[row];
        if ([entry[@"Directory"] boolValue] || !isArchiveFile(entry[@"Leaf"])) {
            [paths removeAllObjects];
            *stop = YES;
        } else [paths addObject:entry[@"Name"]];
    }];
    return [self uniqueArchiveInputs:paths];
}

// В папке команда применима только к однородному выбору архивов.
- (BOOL)canRunArchiveCommand {
    return !_job.pid && !_window.attachedSheet && (_archive || [self archiveInputs].count > 0);
}

// Одна задача на серию томов. Сохраняем порядок и путь выбранной части
// для проверки существования исходника ядром перед переходом к первому тому.
- (NSArray<NSString *> *)uniqueArchiveInputs:(NSArray<NSString *> *)paths {
    NSMutableSet *series = [NSMutableSet set];
    NSMutableArray *inputs = [NSMutableArray array];
    for (NSString *path in paths) {
        if (!zylFormatForPath(path.UTF8String) && isArchiveFile(path)) {
            NSString *key = path.stringByDeletingPathExtension;
            if ([series containsObject:key]) continue;
            [series addObject:key];
        }
        [inputs addObject:path];
    }
    return inputs;
}

- (void)extractArchives:(NSArray<NSString *> *)paths into:(NSURL *)folder {
    for (NSString *path in [self uniqueArchiveInputs:paths]) {
        NSString *base = path.lastPathComponent.stringByDeletingPathExtension;
        if (!zylFormatForPath(path.UTF8String) && isArchiveFile(path))
            base = base.stringByDeletingPathExtension;
        if ([base isEqual:@"."] || [base isEqual:@".."] || !base.length) {
            [self showError:[self word:@"Invalid"]];
            continue;
        }
        NSString *directory = folder.path ?: path.stringByDeletingLastPathComponent;
        [self run:@"extract" source:path target:[directory stringByAppendingPathComponent:base]];
    }
}

- (void)convertArchives:(NSArray<NSString *> *)paths {
    if (!paths.count) return;
    NSAlert *sheet = [NSAlert new];
    sheet.messageText = [[self word:@"convert"] stringByReplacingOccurrencesOfString:@"…" withString:@""];
    sheet.informativeText = [NSString stringWithFormat:@"%@: %lu", [self word:@"toolsCount"], (unsigned long)paths.count];
    [sheet addButtonWithTitle:@"ZIP"];
    [sheet addButtonWithTitle:@"7z"];
    [sheet addButtonWithTitle:[self word:@"Cancel"]];
    [sheet beginSheetModalForWindow:_window completionHandler:^(NSModalResponse choice) {
        if (choice != NSAlertFirstButtonReturn && choice != NSAlertSecondButtonReturn) return;
        NSString *ext = choice == NSAlertFirstButtonReturn ? @"zip" : @"7z";
        NSMutableSet *reserved = [NSMutableSet set];
        for (ZylOperation *task in self->_active) if (task.target) [reserved addObject:task.target.lowercaseString];
        for (NSString *input in paths) {
            const ZylFormat *type = zylFormatForPath(input.UTF8String);
            NSString *base = input.stringByDeletingPathExtension;
            if (type && [@(type->ext) containsString:@"."]) base = base.stringByDeletingPathExtension;
            NSString *dest = [base stringByAppendingPathExtension:ext];
            for (NSUInteger i = 2; [reserved containsObject:dest.lowercaseString] ||
                [NSFileManager.defaultManager fileExistsAtPath:dest]; i++)
                dest = [[base stringByAppendingFormat:@" (%lu)", (unsigned long)i] stringByAppendingPathExtension:ext];
            [reserved addObject:dest.lowercaseString];
            [self run:@"convert" source:input target:dest];
        }
    }];
}

- (NSString *)selectedDirectory {
    if (_archive || _list.numberOfSelectedRows > 1) return nil;
    if (!_list.numberOfSelectedRows) return _directory.path;
    NSDictionary *entry = _rows[_list.selectedRow];
    return [entry[@"Directory"] boolValue] ? entry[@"Name"] : nil;
}

- (void)manifestTool:(NSString *)mode {
    NSString *folder = [self selectedDirectory];
    if (!folder) return;
    BOOL create = [mode isEqual:@"manifest"];
    NSSavePanel *panel = create ? [NSSavePanel savePanel] : [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[UTTypeJSON];
    panel.directoryURL = [NSURL fileURLWithPath:folder.stringByDeletingLastPathComponent];
    if (create) panel.nameFieldStringValue = [folder.lastPathComponent stringByAppendingString:@"-SHA256.json"];
    [panel beginSheetModalForWindow:_window completionHandler:^(NSModalResponse choice) {
        if (choice == NSModalResponseOK) [self run:mode source:folder target:panel.URL.path];
    }];
}

- (void)compareSource:(NSString *)source folder:(NSString *)folder {
    NSString *work = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:work withIntermediateDirectories:NO
        attributes:@{NSFilePosixPermissions:@0700} error:&error]) {
        [self showError:error.localizedDescription];
        return;
    }
    [self run:@"compare" source:source target:folder member:work];
}

- (void)chooseComparisonFolder {
    NSString *path = [self toolPath];
    if (!path) return;
    NSOpenPanel *folder = [NSOpenPanel openPanel];
    folder.canChooseDirectories = YES;
    folder.canChooseFiles = NO;
    folder.directoryURL = [NSURL fileURLWithPath:path.stringByDeletingLastPathComponent];
    [folder beginSheetModalForWindow:_window completionHandler:^(NSModalResponse choice) {
        if (choice == NSModalResponseOK) [self compareSource:path folder:folder.URL.path];
    }];
}

- (void)removeComparison:(NSString *)path {
    if (!path || ![path.stringByDeletingLastPathComponent.stringByStandardizingPath isEqual:NSTemporaryDirectory().stringByStandardizingPath] ||
        ![[NSUUID alloc] initWithUUIDString:path.lastPathComponent]) return;
    NSError *error = nil;
    if (![NSFileManager.defaultManager removeItemAtPath:path error:&error]) NSLog(@"%@", error);
}

- (void)saveComparison:(ZylOperation *)op selection:(NSDictionary *)selection {
    NSSavePanel *save = [NSSavePanel savePanel];
    save.allowedContentTypes = @[UTTypeZIP];
    save.directoryURL = [NSURL fileURLWithPath:op.source.stringByDeletingLastPathComponent];
    save.nameFieldStringValue = [op.source.lastPathComponent.stringByDeletingPathExtension stringByAppendingString:@"-updated.zip"];
    [save beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) [self applyComparison:op selection:selection output:save.URL.path];
        else [self removeComparison:op.member];
    }];
}

- (void)applyComparison:(ZylOperation *)op selection:(NSDictionary *)selection output:(NSString *)output {
    NSError *error = nil;
    NSData *data = [NSJSONSerialization dataWithJSONObject:selection options:0 error:&error];
    if (![data writeToFile:[op.member stringByAppendingPathComponent:@"selection"] options:NSDataWritingWithoutOverwriting error:&error] ||
        ![op.target writeToFile:[op.member stringByAppendingPathComponent:@"folder"] atomically:YES encoding:NSUTF8StringEncoding error:&error]) {
        [self removeComparison:op.member];
        [self showError:error.localizedDescription];
        return;
    }
    [self run:@"sync" source:op.source target:output member:op.member];
}

- (void)displayComparison:(NSDictionary *)report operation:(ZylOperation *)op {
    [self bringWorkspace];
    ZylComparison *model = [ZylComparison new];
    _comparison = model;
    model.editable = !_nested[op.source] && [op.mode isEqual:@"compare"] &&
        [NSFileManager.defaultManager fileExistsAtPath:[op.member stringByAppendingPathComponent:@"plan"]] &&
        ([report[@"Extra"] isKindOfClass:NSArray.class] || [report[@"Changed"] isKindOfClass:NSArray.class] || [report[@"Missing"] isKindOfClass:NSArray.class]);
    model.dialog = [NSAlert new];
    model.dialog.messageText = op.name;
    model.dialog.informativeText = model.editable ? [self word:@"PickChanges"] : op.target.lastPathComponent;
    if (model.editable) [model.dialog addButtonWithTitle:[self word:@"sync"]];
    [model.dialog addButtonWithTitle:[self word:@"Close"]];
    model.dialog.accessoryView = [model build:report word:^NSString *(NSString *key) { return [self word:key]; }];
    [model.dialog beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (model.editable && result == NSAlertFirstButtonReturn)
            [self saveComparison:op selection:model.selection];
        else if (op.member) [self removeComparison:op.member];
        model.report = nil;
        model.dialog = nil;
    }];
}
