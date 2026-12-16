// Единый фоновый агент загружает выпуск независимо от задач архиватора.
// После выхода всех экземпляров ядро проверяет и атомарно заменяет пакет.
- (void)dailyUpdate {
    if (update_due() && [NSBundle.mainBundle.bundleIdentifier isEqual:@"io.github.andqaz.Zyl"])
        [self startUpdate:NO];
}

- (void)checkNow:(id)sender {
    [self startUpdate:YES];
}

- (void)startUpdate:(BOOL)manual {
    if (updateLease < 0 || geteuid() == 0) {
        if (manual) [self showError:[self word:@"UpdateFailed"]];
        return;
    }
    if (_updateWorker.running) {
        if (manual) _status.stringValue = [self word:@(update_status())];
        return;
    }
    NSTask *task = [NSTask new];
    task.executableURL = [NSBundle.mainBundle.executableURL.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"zyl"];
    NSMutableArray *args = [@[@"desktop-job", @"background-update", @(updateDirectory), NSBundle.mainBundle.bundlePath] mutableCopy];
    if (manual) [args addObject:@"manual"];
    task.arguments = args;
    NSError *error = nil;
    if (![task launchAndReturnError:&error]) {
        if (manual) [self showError:error.localizedDescription];
        else NSLog(@"%@", error);
        return;
    }
    _updateWorker = task;
    [_updateMonitor invalidate];
    if (manual && !_job.pid) _status.stringValue = [self word:@"UpdateState_checking"];
    _updateLabel.stringValue = [self word:@"UpdateState_checking"];
    __weak Viewer *owner = self;
    _updateMonitor = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
        Viewer *viewer = owner;
        if (!viewer) { [timer invalidate]; return; }
        NSString *key = @(update_status());
        if (!task.running && task.terminationStatus) key = @"UpdateState_failed";
        NSString *status = [viewer word:key];
        viewer->_updateLabel.stringValue = status;
        if (manual && !viewer->_job.pid) viewer->_status.stringValue = status;
        if (!task.running || [key isEqual:@"UpdateState_ready"]) [timer invalidate];
    }];
}
