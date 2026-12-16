// Открытие вложенных архивов в общей таблице AppKit. Для истории и фоновых
// задач храним только нужные рабочие файлы и их родительскую цепочку.
- (BOOL)canEditArchive {
    return editablePath(_archive) && !_nested[_archive];
}

- (NSString *)outerPath:(NSString *)path {
    while (path && _nested[path]) path = _nested[path][@"parent"];
    return path;
}

- (NSString *)archiveLabel {
    return _archive ? (_nested[_archive][@"label"] ?: _archive) : nil;
}

- (BOOL)validNestedFile:(NSString *)path {
    struct stat st;
    return _nested[path] && !lstat(path.fileSystemRepresentation, &st) && S_ISREG(st.st_mode) &&
        st.st_size == [_nested[path][@"size"] longLongValue];
}

- (BOOL)currentArchiveUnchanged {
    struct stat st;
    return _archive && !stat(_archive.fileSystemRepresentation, &st) &&
        st.st_dev == _stamp.st_dev && st.st_ino == _stamp.st_ino && st.st_size == _stamp.st_size &&
        st.st_mtimespec.tv_sec == _stamp.st_mtimespec.tv_sec &&
        st.st_mtimespec.tv_nsec == _stamp.st_mtimespec.tv_nsec;
}

- (void)openNested:(NSDictionary *)entry {
    if (!_archive || _job.pid) return;
    if (_queue.count) {
        [self showError:[self word:@"SaveBeforeEncoding"]];
        return;
    }
    NSUInteger depth = [_nested[_archive][@"depth"] unsignedIntegerValue] + 1;
    if (depth > 3 || [entry[@"Size"] unsignedLongLongValue] > (256ULL << 20)) {
        [self showError:[self word:depth > 3 ? @"NestedDepth" : @"PreviewLimit"]];
        return;
    }
    if (![self currentArchiveUnchanged]) {
        [self showError:[self word:@"UpdateLocked"]];
        return;
    }
    NSString *leaf = entry[@"Leaf"];
    if (!leaf.length || ![leaf isEqual:leaf.lastPathComponent] || [leaf isEqual:@".."] || [leaf isEqual:@"."]) {
        [self showError:[self word:@"Invalid"]];
        return;
    }
    NSString *dir = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:NO
        attributes:@{NSFilePosixPermissions:@0700} error:&error]) {
        [self showError:error.localizedDescription];
        return;
    }
    NSString *path = [dir stringByAppendingPathComponent:leaf];
    _nested[path] = @{@"parent":_archive, @"folder":_folder ?: @"", @"depth":@(depth),
        @"label":[[self archiveLabel] stringByAppendingPathComponent:entry[@"Name"]], @"size":entry[@"Size"]};
    [self run:@"nested" source:_archive target:path member:entry[@"Name"]];
}

- (void)discardNested:(NSString *)path {
    // Не обходим содержимое каталога и не переходим по ссылкам.
    if (!_nested[path]) return;
    if (unlink(path.fileSystemRepresentation) && errno != ENOENT) NSLog(@"unlink: %s", strerror(errno));
    if (rmdir(path.stringByDeletingLastPathComponent.fileSystemRepresentation) && errno != ENOENT)
        NSLog(@"rmdir: %s", strerror(errno));
    [_nested removeObjectForKey:path];
}

- (void)pruneNested {
    if (!_nested.count || _job.pid) return;
    NSMutableSet *keep = [NSMutableSet set];
    for (NSArray *place in _history) [keep addObject:place[1]];
    if (_archive) [keep addObject:_archive];
    for (ZylOperation *op in _active) if (op.source) [keep addObject:op.source];
    for (NSString *path in keep.allObjects) {
        NSString *parent = _nested[path][@"parent"];
        while (parent && ![keep containsObject:parent]) {
            [keep addObject:parent];
            parent = _nested[parent][@"parent"];
        }
    }
    for (NSString *path in _nested.allKeys)
        if (![keep containsObject:path]) [self discardNested:path];
}

- (void)clearNested {
    for (NSString *path in _nested.allKeys) [self discardNested:path];
}
