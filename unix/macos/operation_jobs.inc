// Очередь независимых операций AppKit. Лимит активных кодеков защищает
// память при открытии группы архивов. В истории остаются только метаданные.
- (void)loadOperations {
    _active = [NSMutableArray array];
    _completed = [NSMutableArray array];
    _cards = [NSHashTable weakObjectsHashTable];
    for (NSDictionary *entry in [NSUserDefaults.standardUserDefaults arrayForKey:@"RecentOperations"]) {
        if (![entry isKindOfClass:NSDictionary.class] || ![entry[@"name"] isKindOfClass:NSString.class] ||
            ![entry[@"date"] isKindOfClass:NSDate.class] || ![entry[@"mode"] isKindOfClass:NSString.class]) continue;
        ZylOperation *op = [ZylOperation new];
        op.finished = YES;
        op.date = entry[@"date"];
        op.mode = entry[@"mode"];
        op.name = entry[@"name"];
        NSString *folder = entry[@"destinationFolder"];
        if ([folder isKindOfClass:NSString.class] && folder.isAbsolutePath)
            op.destinationFolder = folder;
        op.duration = [entry[@"duration"] doubleValue];
        op.cancelled = [entry[@"cancel"] boolValue];
        if ([entry[@"error"] boolValue]) op.failure = [self word:@"Error"];
        [_completed addObject:op];
        if (_completed.count == 25) break;
    }
}

- (void)saveOperations {
    NSMutableArray *entries = [NSMutableArray array];
    for (ZylOperation *op in _completed) {
        NSMutableDictionary *entry = [@{@"name":op.name, @"mode":op.mode, @"date":op.date,
            @"duration":@(op.duration), @"cancel":@(op.cancelled), @"error":@(op.failure != nil)} mutableCopy];
        if (!op.cancelled && !op.failure && op.destinationFolder)
            entry[@"destinationFolder"] = op.destinationFolder;
        [entries addObject:entry];
    }
    [NSUserDefaults.standardUserDefaults setObject:entries forKey:@"RecentOperations"];
}

- (void)forgetOperation:(ZylOperation *)op {
    if (!op.finished || [_active containsObject:op]) return;
    [_completed removeObject:op];
    [self saveOperations];
    [self refreshHistory];
}

- (void)clearOperations:(id)sender {
    // Новая задача могла завершиться между показом кнопки и нажатием.
    NSArray *shown = sender ? [[sender cell] representedObject] : _completed.copy;
    for (ZylOperation *op in shown)
        if (op.finished && ![_active containsObject:op]) [_completed removeObjectIdenticalTo:op];
    [self saveOperations];
    [self refreshHistory];
}

- (void)submitOperation:(NSString *)mode source:(NSString *)source target:(NSString *)target member:(NSString *)member {
    ZylOperation *op = [ZylOperation new];
    op.mode = mode;
    op.source = source;
    op.target = target;
    if ([mode isEqual:@"extract"]) op.destinationFolder = target.stringByDeletingLastPathComponent;
    if ([mode isEqual:@"selection"]) op.destinationFolder = target;
    op.member = member;
    op.level = @(getenv("ZYL_LEVEL"));
    if ([mode hasPrefix:@"pack"]) op.packSettings = _packSettings;
    op.name = ([mode hasPrefix:@"pack"] ? target : source).lastPathComponent;
    if ([mode isEqual:@"pack-list"]) {
        op->manifest = _packFiles;
        _packFiles = (ZylQueue){0};
    } else if ([mode isEqual:@"selection"]) {
        op->manifest = _selection;
        _selection = (ZylQueue){0};
    }
    op.queuedPassword = _operationPassword;
    _operationPassword = nil;
    [self enqueueOperation:op];
}

// Сигнал завершения будит штатный таймер. Только pollOperations забирает
// статус процесса, даже если отмена совпала с его завершением.
- (void)startQueuedOperation:(ZylOperation *)op {
    [op start:op.queuedPassword];
    if (!op->task.pid) return;
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
        op->task.pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue());
    if (!source) return;
    __weak NSTimer *timer = _operationsTimer;
    dispatch_source_set_event_handler(source, ^{
        timer.fireDate = NSDate.date;
    });
    op.exitSource = source;
    dispatch_activate(source);
}

- (void)enqueueOperation:(ZylOperation *)op {
    BOOL first = !_active.count;
    [_active insertObject:op atIndex:0];
    if (!_operationsTimer) {
        _operationsTimer = [NSTimer timerWithTimeInterval:0.12 target:self selector:@selector(pollOperations:)
            userInfo:nil repeats:YES];
        [NSRunLoop.mainRunLoop addTimer:_operationsTimer forMode:NSRunLoopCommonModes];
    }
    if (first) {
        if (!op.linked) [self startQueuedOperation:op];
        [self refreshOperations];
        [self presentPanel];
    } else {
        if (_active.count == 2) _operationsTimer.fireDate = NSDate.date;
        [self scheduleOperationRefresh];
    }
}

- (void)completeOperation:(ZylOperation *)op {
    if ([op.mode isEqual:@"sync"] || ([op.mode isEqual:@"compare"] && (op.failure || op.cancelled || _closing)))
        [self removeComparison:op.member];
    [op finish];
    [_active removeObject:op];
    [self pruneNested];
    [_completed insertObject:op atIndex:0];
    while (_completed.count > 25) [_completed removeLastObject];
    [self saveOperations];
    if (!_active.count) [self refreshOperations];
    else [self scheduleOperationRefresh];
    if (!_closing && !op.cancelled && !op.failure && !_archive && !_job.pid && !_scan &&
        [op.target.stringByDeletingLastPathComponent isEqual:_directory.path])
        [self browseDirectory:_directory];
    if (op.failure && !op.cancelled && !_closing && ![op.mode isEqual:@"batch"] && ![op.mode isEqual:@"export"]) {
        if (!_quick && [op.mode isEqual:@"test"] && !_nested[op.source] &&
            [op.source.pathExtension.lowercaseString isEqual:@"zip"] &&
            [NSFileManager.defaultManager isReadableFileAtPath:op.source] &&
            ([op.failure containsString:@"Unexpected end of archive"] ||
             [op.failure containsString:@"CRC Failed"] || [op.failure containsString:@"Headers Error"]))
            [self offerRepairForZip:op.source];
        else [self showError:op.failure];
    }
    if (!_active.count) {
        [_operationsTimer invalidate];
        _operationsTimer = nil;
        if ((_closing || _quick) && !_job.pid && ![op.mode isEqual:@"batch"] && ![op.mode isEqual:@"export"]) [NSApp terminate:nil];
    }
}

- (void)bringWorkspace {
    _quick = NO;
    [self prepareWorkspace];
    if (!_directory && !_archive && !_scan) [self browseDirectory:[self initialDirectory]];
    [_window makeKeyAndOrderFront:nil];
}

- (void)pollOperations:(NSTimer *)timer {
    NSUInteger running = 0;
    for (ZylOperation *op in _active) if (op->task.pid) running++;
    for (ZylOperation *op in [_active.copy reverseObjectEnumerator]) {
        if (op.linked) {
            op->task.percent = op.linked->percent;
            op->task.paused = op.linked->paused;
            if (op.linked->pauseError) { op.changing = NO; op.linked->pauseError = 0; }
            if (op->task.paused && !op.pausedAt) { op.pausedAt = NSProcessInfo.processInfo.systemUptime; op.changing = NO; }
            if (!op->task.paused && op.pausedAt) {
                op.suspended += NSProcessInfo.processInfo.systemUptime - op.pausedAt;
                op.pausedAt = 0;
                op.changing = NO;
            }
            continue;
        }
        if (op.waiting && !op.cancelled) continue;
        if (!op.started && !op.cancelled) {
            if (running >= 2) continue;
            BOOL occupied = NO;
            for (ZylOperation *other in _active)
                if (other != op && other.started && ![op.mode isEqual:@"hash"] && [other.target isEqual:op.target]) occupied = YES;
            if (occupied) continue;
            [self startQueuedOperation:op];
            if (op->task.pid) running++;
        }
        ZylTask *task = &op->task;
        if (task->pid) {
            BOOL paused = task->paused;
            BOOL done = zyl_poll(task, ![op.mode isEqual:@"compare"] && ![op.mode isEqual:@"audit"]);
            if (task->pauseError || task->finalizing) op.changing = NO;
            if (task->pauseError) {
                task->pauseError = 0;
                if (!done) [self showError:[self word:@"PauseError"]];
            }
            if (paused != task->paused) {
                op.changing = NO;
                NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
                if (task->paused) op.pausedAt = now;
                else { op.suspended += now - op.pausedAt; op.pausedAt = 0; }
            }
            if (!done) {
                if (task->absoluteLinks && !op.cancelled) [self confirmExternalLinks:op];
                else if (*task->conflict && !op.cancelled) [self conflictForOperation:op];
                continue;
            }
            running--;
            [op stopObservingExit];
            if (task->status && !op.cancelled) {
                char *error = zyl_text(task->errors, 65536);
                op.failure = error && *error ? [NSString stringWithUTF8String:error] : nil;
                free(error);
                if (!op.failure.length) op.failure = [self word:@"Error"];
            }
            if (!task->status) op.cancelled = NO;
            if (!task->status && !_closing && ([op.mode isEqual:@"compare"] || [op.mode isEqual:@"audit"])) {
                char *raw = zyl_text(task->output, SIZE_MAX - 1);
                NSData *json = raw ? [NSData dataWithBytesNoCopy:raw length:strlen(raw) freeWhenDone:YES] : nil;
                NSError *error = nil;
                NSDictionary *report = json ? [NSJSONSerialization JSONObjectWithData:json options:0 error:&error] : nil;
                if ([report isKindOfClass:NSDictionary.class]) [self displayComparison:report operation:op];
                else op.failure = error.localizedDescription ?: [self word:@"Error"];
            }
            if (!task->status && !_closing && !_quick && [op.mode isEqual:@"repair"]) {
                char *report = zyl_text(task->output, 65536);
                const char *counts = report ? strstr(report, "RECOVERED ") : NULL;
                unsigned long long recovered, skipped;
                NSAlert *summary = [NSAlert new];
                summary.messageText = [self word:@"RepairZip"];
                summary.informativeText = op.target;
                if (counts && sscanf(counts, "RECOVERED %llu SKIPPED %llu", &recovered, &skipped) == 2)
                    summary.informativeText = [NSString stringWithFormat:@"%@%llu\n%@%llu\n\n%@",
                        [self word:@"RepairCount"], recovered, [self word:@"RepairSkipped"], skipped, op.target];
                free(report);
                [summary beginSheetModalForWindow:_window completionHandler:nil];
            }
            if (!task->status && [op.mode isEqual:@"hash"] && !_closing) {
                char *raw = zyl_text(task->output, 512);
                NSString *digest = raw ? [@(raw) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] : nil;
                free(raw);
                if (digest.length) [self displayHash:digest operation:op];
                else op.failure = [self word:@"Error"];
            }
            zyl_dispose(task);
        }
        if (op.failure && !op.cancelled && !_closing && [self recoverOperation:op]) continue;
        [self completeOperation:op];
    }
    for (ZylOperationCard *card in _cards.allObjects) [card refresh];
}

// Сохранение документа и обещания Finder опрашиваются окном, которому
// принадлежат их обратные вызовы. Карточка не забирает владение каналом.
- (void)trackDocumentOperation {
    _documentOperation = [ZylOperation new];
    _documentOperation.mode = _mode;
    _documentOperation.name = _pending.lastPathComponent;
    _documentOperation.linked = &_job;
    _documentOperation->task.pid = _job.pid;
    _documentOperation.started = YES;
    _documentOperation.began = NSProcessInfo.processInfo.systemUptime;
    [self enqueueOperation:_documentOperation];
}

- (void)retryOperation:(ZylOperation *)op {
    if (!op.finished || !op.source || op.member || [op.mode isEqual:@"pack-list"]) return;
    ZylOperation *retry = [ZylOperation new];
    retry.source = op.source;
    retry.mode = op.mode;
    retry.name = op.name;
    retry.target = op.target;
    retry.destinationFolder = op.destinationFolder;
    retry.level = op.level;
    retry.packSettings = op.packSettings;
    [self enqueueOperation:retry];
}
