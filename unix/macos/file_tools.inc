// Меню файловых инструментов AppKit. Чтение, вычисление сумм и ремонт
// выполняет ядро через общую очередь с поддержкой отмены.
- (void)installFileTools:(NSMenu *)menu {
    NSMenu *tools = [self submenu:@"Tools" in:menu];
    for (NSString *key in @[@"convert", @"compare", @"manifest", @"audit", @"sha256", @"sha512", @"md5", @"crc32", @"RepairZip"]) {
        if ([key isEqual:@"manifest"] || [key isEqual:@"sha256"] || [key isEqual:@"RepairZip"])
            [tools addItem:NSMenuItem.separatorItem];
        [self fileCommand:key menu:tools shortcut:@""];
    }
}

- (void)copyPath:(id)sender {
    NSMutableArray *paths = [NSMutableArray array];
    [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger index, BOOL *stop) {
        NSString *name = self->_rows[index][@"Name"];
        [paths addObject:self->_archive ? [[self archiveLabel] stringByAppendingPathComponent:name] : name];
    }];
    NSString *path = paths.count ? [paths componentsJoinedByString:@"\n"] : ([self archiveLabel] ?: _directory.path);
    if (!path.length) return;
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:path forType:NSPasteboardTypeString];
}

- (NSString *)toolPath {
    if (_archive) return _archive;
    if (_list.numberOfSelectedRows != 1 || [_rows[_list.selectedRow][@"Directory"] boolValue]) return nil;
    return [_rows[_list.selectedRow][@"URL"] path];
}

- (BOOL)toolAvailable:(NSString *)key {
    if ([key isEqual:@"Operations"]) return YES;
    if ([key isEqual:@"CopyPath"]) return _directory != nil;
    if ([key isEqual:@"QuickView"]) return !_job.pid && _list.numberOfSelectedRows == 1 &&
        ![_rows[_list.selectedRow][@"Directory"] boolValue];
    if (_archive && _nested[_archive] && ([key isEqual:@"convert"] || [key isEqual:@"RepairZip"])) return NO;
    if ([key isEqual:@"convert"]) return !_job.pid && [self archiveInputs].count > 0;
    if ([key isEqual:@"compare"]) return !_job.pid && [self toolPath] != nil;
    if ([key isEqual:@"manifest"] || [key isEqual:@"audit"]) return [self selectedDirectory] != nil;
    if (_archive && _list.numberOfSelectedRows) return NO;
    NSString *path = [self toolPath];
    return path.length && (![key isEqual:@"RepairZip"] || [path.pathExtension.lowercaseString isEqual:@"zip"]);
}

- (void)fileTool:(NSMenuItem *)sender {
    NSString *key = sender.representedObject;
    if (![self toolAvailable:key]) return;
    if ([key isEqual:@"convert"]) [self convertArchives:[self archiveInputs]];
    else if ([key isEqual:@"compare"]) [self chooseComparisonFolder];
    else if ([key isEqual:@"manifest"] || [key isEqual:@"audit"]) [self manifestTool:key];
    else if ([key isEqual:@"Operations"]) {
        [self bringWorkspace];
        [self toggleOperations:_operationsButton];
    } else if ([key isEqual:@"CopyPath"]) [self copyPath:nil];
    else if ([key isEqual:@"QuickView"]) [self togglePreview:nil];
    else if ([key isEqual:@"RepairZip"]) {
        [self repairZipAtPath:[self toolPath]];
    } else [self run:@"hash" source:[self toolPath] target:key];
}

// Повреждённый архив может не открыться в таблице. Для ремонта нужен путь
// исходного документа независимо от текущего выделения.
- (void)repairZipAtPath:(NSString *)path {
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = @[UTTypeZIP];
    panel.message = [self word:@"OfferRepair"];
    panel.directoryURL = [NSURL fileURLWithPath:path.stringByDeletingLastPathComponent];
    panel.nameFieldStringValue = [path.lastPathComponent.stringByDeletingPathExtension stringByAppendingString:@"-recovered.zip"];
    [panel beginSheetModalForWindow:_window completionHandler:^(NSModalResponse answer) {
        if (answer != NSModalResponseOK) return;
        if ([NSFileManager.defaultManager fileExistsAtPath:panel.URL.path]) {
            [self showError:[self word:@"VolumeExists"]];
            return;
        }
        [self run:@"repair" source:path target:panel.URL.path];
    }];
}

- (void)offerRepairForZip:(NSString *)path {
    NSAlert *alert = [NSAlert new];
    alert.messageText = [self word:@"RepairZip"];
    alert.informativeText = [NSString stringWithFormat:@"%@\n%@", path.lastPathComponent, [self word:@"OfferRepair"]];
    [alert addButtonWithTitle:[self word:@"RepairZip"]];
    [alert addButtonWithTitle:[self word:@"Cancel"]];
    [alert beginSheetModalForWindow:_window completionHandler:^(NSModalResponse choice) {
        if (choice == NSAlertFirstButtonReturn) [self repairZipAtPath:path];
    }];
}

- (void)displayHash:(NSString *)digest operation:(ZylOperation *)op {
    NSAlert *alert = [NSAlert new];
    alert.messageText = op.name;
    alert.informativeText = op.target.uppercaseString;
    NSTextField *value = [NSTextField wrappingLabelWithString:digest];
    value.font = [NSFont monospacedSystemFontOfSize:NSFont.systemFontSize weight:NSFontWeightRegular];
    value.selectable = YES;
    value.lineBreakMode = NSLineBreakByCharWrapping;
    value.preferredMaxLayoutWidth = 400;
    NSTextField *compare = [NSTextField new];
    compare.placeholderString = [self word:@"CompareHash"];
    NSTextField *result = [NSTextField labelWithString:@""];
    NSStackView *stack = [NSStackView stackViewWithViews:@[value, compare, result]];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    for (NSView *field in stack.arrangedSubviews) [field.widthAnchor constraintEqualToConstant:400].active = YES;
    [stack setFrameSize:stack.fittingSize];
    alert.accessoryView = stack;
    [alert addButtonWithTitle:[self word:@"Copy"]];
    [alert addButtonWithTitle:[self word:@"Close"]];
    id observer = [NSNotificationCenter.defaultCenter addObserverForName:NSControlTextDidChangeNotification
        object:compare queue:nil usingBlock:^(NSNotification *note) {
            NSString *input = [compare.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
            result.stringValue = !input.length ? @"" : [self word:[digest isEqual:input.lowercaseString] ? @"Match" : @"Mismatch"];
        }];
    [self bringWorkspace];
    [alert beginSheetModalForWindow:_window completionHandler:^(NSModalResponse response) {
        [NSNotificationCenter.defaultCenter removeObserver:observer];
        if (response == NSAlertFirstButtonReturn) {
            [NSPasteboard.generalPasteboard clearContents];
            [NSPasteboard.generalPasteboard setString:digest forType:NSPasteboardTypeString];
        }
    }];
}
