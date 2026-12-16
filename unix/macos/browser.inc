// Читает один уровень файловой системы в фоне и передаёт записи общей таблице.
// Устаревший результат не может заменить более новый каталог или открытый архив.
- (void)browseDirectory:(NSURL *)url {
    if (!url || _job.pid || _quick || _queue.count) {
        [_places highlight:_directory];
        return;
    }
    if (_archive) {
        for (ZylCopy *copy = _copies; copy; copy = copy->next)
            if (!strcmp(copy->archive, _archive.fileSystemRepresentation) && zyl_copy_changed(copy)) {
                [self showError:[self word:@"SaveBeforeEncoding"]];
                [_places highlight:_directory];
                return;
            }
    }
    [_scan cancel];
    NSBlockOperation *scan = [NSBlockOperation new];
    _scan = scan;
    __weak NSBlockOperation *ticket = scan;
    __weak Viewer *owner = self;
    NSString *folderType = [self word:@"Folder"];
    NSString *fileType = [self word:@"File"];
    const char *language = getenv("ZYL_LANGUAGE");
    BOOL nativeTypes = ![_language isEqual:@"kk"] && (!language || !strcmp(language, "System"));
    [scan addExecutionBlock:^{
        NSError *error = nil;
        NSArray *keys = @[NSURLIsDirectoryKey, NSURLContentModificationDateKey, NSURLFileSizeKey, NSURLLocalizedTypeDescriptionKey, NSURLIsPackageKey];
        NSArray *files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:url includingPropertiesForKeys:keys
            options:NSDirectoryEnumerationSkipsHiddenFiles error:&error];
        NSMutableArray *rows = [NSMutableArray arrayWithCapacity:files.count];
        for (NSURL *file in files) {
            if (ticket.cancelled) return;
            @autoreleasepool {
                NSDictionary *info = [file resourceValuesForKeys:keys error:nil];
                BOOL folder = [info[NSURLIsDirectoryKey] boolValue] && ![info[NSURLIsPackageKey] boolValue];
                NSString *type = folder ? folderType : (nativeTypes ? info[NSURLLocalizedTypeDescriptionKey] : nil);
                if (!type.length) type = file.pathExtension.length ? file.pathExtension.uppercaseString : fileType;
                [rows addObject:@{@"URL": file, @"Leaf": file.lastPathComponent, @"Name":file.path,
                    @"Modified":info[NSURLContentModificationDateKey] ?: NSDate.distantPast, @"Directory": @(folder), @"Size":info[NSURLFileSizeKey] ?: @0,
                    @"EntryType":type}];
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            Viewer *viewer = owner;
            if (!viewer || !ticket || ticket != viewer->_scan || ticket.cancelled) return;
            viewer->_scan = nil;
            if (viewer->_job.pid || viewer->_queue.count || viewer->_quick) return;
            if (error) {
                viewer->_historyTarget = -1;
                [viewer->_places highlight:viewer->_directory];
                [viewer showError:error.localizedDescription];
                return;
            }
            [viewer displayDirectory:url rows:rows];
        });
    }];
    [_browserQueue addOperation:scan];
}

- (void)displayDirectory:(NSURL *)url rows:(NSArray *)rows {
    [self stopArchiveWatch];
    _directory = url;
    _clipboardMembers = nil;
    _archive = nil;
    _list.menu = [self diskMenu];
    _folder = @"";
    _catalog = rows;
    _search.stringValue = @"";
    _encoding.hidden = _batchToggle.hidden = YES;
    _window.title = [NSFileManager.defaultManager displayNameAtPath:url.path];
    _window.representedURL = url;
    [_places highlight:url];
    [_list deselectAll:nil];
    [self renderFolder];
}

- (NSImage *)iconForEntry:(NSDictionary *)entry {
    BOOL directory = [entry[@"Directory"] boolValue];
    const ZylFormat *type = directory ? NULL : zylFormatForPath([entry[@"Leaf"] UTF8String]);
    NSImage *image = type ? [NSImage imageNamed:@(type->asset)] : nil;
    if (image) return image;
    if (entry[@"URL"]) return [NSWorkspace.sharedWorkspace iconForFile:[entry[@"URL"] path]];
    UTType *kind = directory ? UTTypeFolder : [UTType typeWithFilenameExtension:[entry[@"Leaf"] pathExtension]];
    return [NSWorkspace.sharedWorkspace iconForContentType:kind ?: UTTypeData];
}

- (void)openDiskEntry:(NSDictionary *)entry {
    NSURL *url = entry[@"URL"];
    if ([entry[@"Directory"] boolValue]) [self browseDirectory:url];
    else if (isArchiveFile(url.lastPathComponent)) [self run:@"catalog" source:url.path target:nil];
    else if (_list.numberOfSelectedRows == 1 && _detailMode.selectedSegment != 1) [self togglePreview:nil];
}

- (void)reloadLocation:(id)sender {
    if (_job.pid || _queue.count) return;
    if (_archive) [self run:@"catalog" source:_archive target:nil];
    else [self browseDirectory:_directory];
}
