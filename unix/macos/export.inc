// Finder запрашивает обещанные файлы после выбора назначения. Каждый ответ
// завершается ровно один раз, включая ошибку извлечения и отмену пользователем.
- (id<NSPasteboardWriting>)tableView:(NSTableView *)table pasteboardWriterForRow:(NSInteger)row {
    if (_job.pid || !_archive)
        return nil;
    NSDictionary *entry = _rows[row];
    NSFilePromiseProvider *provider = [[NSFilePromiseProvider alloc]
        initWithFileType:[entry[@"Directory"] boolValue] ? UTTypeFolder.identifier : UTTypeData.identifier
                delegate:(id<NSFilePromiseProviderDelegate>)self];
    provider.userInfo = @{@"archive" : _archive, @"member" : entry[@"Name"]};
    return provider;
}

- (NSString *)filePromiseProvider:(NSFilePromiseProvider *)provider fileNameForType:(NSString *)type {
    return [provider.userInfo[@"member"] lastPathComponent];
}

- (NSOperationQueue *)operationQueueForFilePromiseProvider:(NSFilePromiseProvider *)provider {
    return NSOperationQueue.mainQueue;
}

- (void)filePromiseProvider:(NSFilePromiseProvider *)provider
          writePromiseToURL:(NSURL *)url
          completionHandler:(void (^)(NSError *))done {
    if (![_archive isEqual:provider.userInfo[@"archive"]] || ![self currentArchiveUnchanged] ||
        (_job.pid && ![_mode isEqual:@"export"])) {
        done([NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:nil]);
        return;
    }
    if (!_promises)
        _promises = [NSMutableArray new];
    [_promises addObject:@{@"url" : url, @"name" : provider.userInfo[@"member"], @"done" : [done copy]}];
    if (!_job.pid)
        [self nextPromise];
}

- (void)nextPromise {
    if (!_promises.count || _job.pid)
        return;
    NSDictionary *item = _promises.firstObject;
    if (![self currentArchiveUnchanged]) {
        [self finishPromise:[NSError errorWithDomain:NSCocoaErrorDomain
                                               code:NSFileReadUnknownError
                                           userInfo:@{NSLocalizedDescriptionKey:[self word:@"UpdateLocked"]}]];
        return;
    }
    NSURL *url = item[@"url"];
    _promiseDir = [url.URLByDeletingLastPathComponent
        URLByAppendingPathComponent:[@".zyl-drop-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtURL:_promiseDir
                                withIntermediateDirectories:NO
                                                 attributes:@{
                                                     NSFilePosixPermissions : @0700
                                                 }
                                                      error:&error]) {
        [self finishPromise:error];
        return;
    }
    zyl_clear(&_selection);
    int err = zyl_enqueue(&_selection, "extract", [item[@"name"] UTF8String], "");
    if (!err)
        err = zyl_manifest(&_selection);
    if (err) {
        [self finishPromise:[NSError errorWithDomain:NSPOSIXErrorDomain code:err userInfo:nil]];
        return;
    }
    [self run:@"export"
        source:_archive
        target:[_promiseDir.path stringByAppendingPathComponent:@"result"]
        member:@(_selection.manifest)];
    if (!_job.pid)
        [self finishPromise:[NSError errorWithDomain:NSCocoaErrorDomain
                                                code:NSFileReadUnknownError
                                            userInfo:nil]];
}

- (void)finishPromise:(NSError *)error {
    NSDictionary *item = _promises.firstObject;
    if (!item)
        return;
    NSURL *url = item[@"url"];
    if (!error) {
        NSURL *dir = [_promiseDir URLByAppendingPathComponent:@"result"];
        [NSFileManager.defaultManager
            moveItemAtURL:[dir URLByAppendingPathComponent:[item[@"name"] lastPathComponent]]
                    toURL:url
                    error:&error];
    }
    if (_promiseDir)
        [NSFileManager.defaultManager removeItemAtURL:_promiseDir error:nil];
    _promiseDir = nil;
    void (^done)(NSError *) = item[@"done"];
    [_promises removeObjectAtIndex:0];
    done(error);
    if (error) {
        for (NSDictionary *other in _promises) {
            void (^notify)(NSError *) = other[@"done"];
            notify(error);
        }
        [_promises removeAllObjects];
    } else
        [self nextPromise];
}
