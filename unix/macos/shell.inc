// Finder Services и перетаскивание передают URL файлов, а ядро получает
// локальные пути без интерпретации оболочкой. Отмена очищает очередь архивов.
- (void)handleFiles:(NSArray<NSURL *> *)files action:(NSString *)action {
    if (_job.pid || !files.count)
        return;
    if ([action isEqual:@"view"]) {
        [self bringWorkspace];
        if (!_queue.count)
            [self run:@"catalog" source:files.firstObject.path target:nil];
        return;
    }
    if ([action isEqual:@"add"]) {
        for (NSURL *f in files)
            [self queueOp:@"add"
                     name:[(_folder ?: @"") stringByAppendingPathComponent:f.lastPathComponent]
                   target:f.path];
        return;
    }
    if ([action isEqual:@"extract"]) {
        for (NSURL *file in files) {
            if (![archiveExtensions() containsObject:file.pathExtension.lowercaseString]) {
                [self showError:[self word:@"Invalid"]];
                if (_quick && !_active.count) [NSApp terminate:nil];
                return;
            }
        }
        for (NSURL *file in files)
            [self run:@"extract" source:file.path target:file.path.stringByDeletingPathExtension];
        return;
    }
    NSURL *first = files.firstObject, *parent = first.URLByDeletingLastPathComponent;
    NSString *name = files.count == 1 ? first.lastPathComponent : parent.lastPathComponent;
    if (files.count > 1) {
        NSNumber *volumeRoot = nil;
        [parent getResourceValue:&volumeRoot forKey:NSURLIsVolumeKey error:nil];
        if (volumeRoot.boolValue || [parent.path isEqualToString:@"/"]) name = [self word:@"ArchiveBaseName"];
    }
    NSString *target = nil;
    for (int i = 1;; i++) {
        NSString *leaf = i == 1 ? name : [NSString stringWithFormat:@"%@ (%d)", name, i];
        target = [[parent.path stringByAppendingPathComponent:leaf]
            stringByAppendingPathExtension:@(getenv("ZYL_FORMAT"))];
        if (![NSFileManager.defaultManager fileExistsAtPath:target])
            break;
    }
    [self packFiles:files target:target];
}

- (void)zylView:(NSPasteboard *)p userData:(NSString *)data error:(NSString **)error {
    [self zylFiles:p userData:@"view" error:error];
}

- (void)zylPack:(NSPasteboard *)p userData:(NSString *)data error:(NSString **)error {
    [self zylFiles:p userData:@"pack" error:error];
}

- (void)zylExtract:(NSPasteboard *)p userData:(NSString *)data error:(NSString **)error {
    [self zylFiles:p userData:@"extract" error:error];
}

- (void)zylFiles:(NSPasteboard *)pasteboard userData:(NSString *)action error:(NSString **)error {
    NSArray *urls = [pasteboard readObjectsForClasses:@[ NSURL.class ]
                                              options:@{
                                                  NSPasteboardURLReadingFileURLsOnlyKey : @YES
                                              }];
    if (!urls.count) {
        id legacy = [pasteboard propertyListForType:NSFilenamesPboardType];
        NSMutableArray *files = [NSMutableArray array];
        if ([legacy isKindOfClass:NSArray.class]) {
            for (id path in legacy)
                if ([path isKindOfClass:NSString.class] && [path isAbsolutePath])
                    [files addObject:[NSURL fileURLWithPath:path]];
        }
        urls = files;
    }
    if (_job.pid || !urls.count) {
        if (error)
            *error = [self word:@"Busy"];
        return;
    }
    [self handleFiles:urls action:action];
}

- (NSArray<NSURL *> *)dropURLs:(id<NSDraggingInfo>)info forTable:(NSTableView *)table {
    if (_job.pid || _window.attachedSheet || info.draggingSource == table ||
        (_archive && ![self canEditArchive]))
        return @[];
    NSArray<NSURL *> *urls = [info.draggingPasteboard readObjectsForClasses:@[NSURL.class]
        options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    if (_archive) {
        for (NSURL *url in urls)
            if ([url.path.stringByStandardizingPath isEqual:_archive.stringByStandardizingPath])
                return @[];
    }
    return urls;
}

- (NSDragOperation)tableView:(NSTableView *)table
                validateDrop:(id<NSDraggingInfo>)info
                 proposedRow:(NSInteger)row
       proposedDropOperation:(NSTableViewDropOperation)operation {
    NSArray<NSURL *> *urls = [self dropURLs:info forTable:table];
    if (!urls.count) {
        _list.dropActive = NO;
        [_list setNeedsDisplay:YES];
        return NSDragOperationNone;
    }
    [table setDropRow:-1 dropOperation:NSTableViewDropOn];
    BOOL archives = urls.count > 0;
    for (NSURL *url in urls)
        archives &= [archiveExtensions() containsObject:url.pathExtension.lowercaseString];
    _list.dropActive = YES;
    _list.rightText = [self word:_archive ? @"AddFiles" : @"DropPack"];
    _list.splitDrop = archives && !_archive;
    _list.dropX = [table convertPoint:info.draggingLocation fromView:nil].x;
    [_list setNeedsDisplay:YES];
    return NSDragOperationCopy;
}

- (BOOL)tableView:(NSTableView *)table
       acceptDrop:(id<NSDraggingInfo>)info
              row:(NSInteger)row
    dropOperation:(NSTableViewDropOperation)operation {
    _list.dropActive = NO;
    [_list setNeedsDisplay:YES];
    NSArray<NSURL *> *urls = [self dropURLs:info forTable:table];
    if (!urls.count) return NO;
    BOOL archives = urls.count > 0;
    for (NSURL *f in urls)
        archives &= [archiveExtensions() containsObject:f.pathExtension.lowercaseString];
    NSPoint pos = [table convertPoint:info.draggingLocation fromView:nil];
    [self handleFiles:urls
               action:_archive ? @"add"
                               : (archives && pos.x < NSWidth(table.bounds) / 2 ? @"extract" : @"pack")];
    return urls.count > 0;
}

- (void)packFiles:(NSArray<NSURL *> *)files target:(NSString *)target {
    if (files.count == 1) {
        [self run:@"pack" source:files.firstObject.path target:target];
        return;
    }
    zyl_clear(&_packFiles);
    int err = 0;
    for (NSURL *f in files) {
        err = zyl_enqueue(&_packFiles, "add", f.lastPathComponent.UTF8String,
                          f.path.fileSystemRepresentation);
        if (err)
            break;
    }
    if (!err)
        err = zyl_manifest(&_packFiles);
    if (err) {
        [self showError:@(strerror(err))];
        return;
    }
    [self run:@"pack-list" source:@(_packFiles.manifest) target:target];
}
