// Проверка GitHub использует архивный процесс для сетевого ввода-вывода.
// Обмен комплектов выполняется отдельно после подтверждения владельца.
- (void)dailyUpdate {
    if (_job.pid || !update_due()) return;
    NSTask *task = [NSTask new];
    task.executableURL = [NSBundle.mainBundle.executableURL.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"zyl"];
    task.arguments = @[@"desktop-job",@"background-update",@(updateDirectory),NSBundle.mainBundle.bundlePath];
    NSError *error = nil;
    if (![task launchAndReturnError:&error]) NSLog(@"%@",error);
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
