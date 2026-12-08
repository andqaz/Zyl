// Проверка GitHub использует архивный процесс для сетевого ввода-вывода.
// Обмен комплектов выполняется отдельно после подтверждения владельца.
- (void)dailyUpdate {
    if (_job.pid || _queue.count || _archive)
        return;
    NSUserDefaults *prefs = NSUserDefaults.standardUserDefaults;
    double now = NSDate.date.timeIntervalSince1970;
    if (now - [prefs doubleForKey:@"LastUpdate"] < 86400)
        return;
    [prefs setDouble:now forKey:@"LastUpdate"];
    _silentUpdate = YES;
    [self run:@"update-info" source:@"-" target:nil];
}

- (void)updateInfo:(NSString *)info {
    if (!info.length) {
        if (!_silentUpdate)
            _status.stringValue = [self word:@"UpdateCurrent"];
        return;
    }
    NSArray *parts = [info componentsSeparatedByString:@" "];
    if (parts.count != 2)
        return;
    NSAlert *a = [NSAlert new];
    a.messageText = parts[0];
    a.informativeText = [self word:@"DownloadInstall"];
    [a addButtonWithTitle:@"OK"];
    [a addButtonWithTitle:[self word:@"Cancel"]];
    [a beginSheetModalForWindow:_window
              completionHandler:^(NSModalResponse choice) {
                if (choice != NSAlertFirstButtonReturn)
                    return;
                self->_updateTag = parts[0];
                self->_updateDigest = parts[1];
                NSString *dir =
                    [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
                NSError *err = nil;
                if (![NSFileManager.defaultManager createDirectoryAtPath:dir
                                             withIntermediateDirectories:NO
                                                              attributes:@{
                                                                  NSFilePosixPermissions : @0700
                                                              }
                                                                   error:&err]) {
                    [self showError:err.localizedDescription];
                    return;
                }
                self->_updateFile = [dir stringByAppendingPathComponent:@"Zyl.dmg"];
                [self run:@"update-download" source:self->_updateTag target:self->_updateFile];
              }];
}

- (void)installUpdate {
    NSString *core = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent
        stringByAppendingPathComponent:@"zyl"];
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:core];
    task.arguments = @[
        @"desktop-job", @"install-mac", _updateFile, NSBundle.mainBundle.bundlePath, _updateTag,
        _updateDigest
    ];
    task.terminationHandler = ^(NSTask *done) {
      dispatch_async(dispatch_get_main_queue(), ^{
        if (done.terminationStatus) {
            [self
                showError:[[self word:@"UpdateFailed"] stringByAppendingFormat:@"\n%@", self->_updateFile]];
            return;
        }
        [NSFileManager.defaultManager removeItemAtPath:self->_updateFile.stringByDeletingLastPathComponent
                                                 error:nil];
        [NSApp terminate:nil];
      });
    };
    NSError *err = nil;
    if (![task launchAndReturnError:&err])
        [self showError:err.localizedDescription];
}
