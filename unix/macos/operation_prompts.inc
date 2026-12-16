// Диалоги привязаны к конкретной задаче, чтобы пароль или ответ на
// конфликт не перешли в другую параллельную операцию.
- (NSWindow *)operationPromptWindow {
    if (!_quick) return _window;
    if (!_panel.visible) [self presentPanel];
    [NSApp activateIgnoringOtherApps:YES];
    return _panel;
}

// Файлы ещё в закрытом рабочем каталоге. Отмена не меняет папку назначения.
- (void)confirmExternalLinks:(ZylOperation *)op {
    op.waiting = YES;
    NSAlert *alert = [NSAlert new];
    alert.messageText = [self word:@"SkipExternalLinks"];
    alert.informativeText = [NSString stringWithFormat:@"%@\n%@ · %d", op.name,
                             [self word:@"AbsoluteLinks"], op->task.absoluteLinks];
    op->task.absoluteLinks = 0;
    [alert addButtonWithTitle:[self word:@"ConflictSkip"]];
    [alert addButtonWithTitle:[self word:@"Cancel"]];
    op.prompt = alert.window;
    [alert beginSheetModalForWindow:[self operationPromptWindow] completionHandler:^(NSModalResponse choice) {
        if (op.finished || op.cancelled) return;
        op.waiting = NO;
        if (choice == NSAlertFirstButtonReturn) zyl_answer(&op->task, "ConflictSkip", 0);
        else [op cancel];
    }];
}

- (void)conflictForOperation:(ZylOperation *)op {
    op.waiting = YES;
    NSAlert *alert = [NSAlert new];
    alert.messageText = [self word:@"ConflictCaption"];
    alert.informativeText = @(op->task.conflict);
    op->task.conflict[0] = 0;
    NSArray *choices = @[@"ConflictReplace", @"ConflictSkip", @"ConflictBoth", @"Cancel"];
    for (NSString *key in choices) [alert addButtonWithTitle:[self word:key]];
    alert.showsSuppressionButton = YES;
    alert.suppressionButton.title = [self word:@"ConflictAll"];
    op.prompt = alert.window;
    [alert beginSheetModalForWindow:[self operationPromptWindow] completionHandler:^(NSModalResponse result) {
        if (op.finished || op.cancelled) return;
        op.waiting = NO;
        NSInteger index = result - NSAlertFirstButtonReturn;
        if (index < 0 || index >= 3) [op cancel];
        else zyl_answer(&op->task, [choices[index] UTF8String], alert.suppressionButton.state == NSControlStateValueOn);
    }];
}

// Повтор после диалога тоже подчиняется лимиту процессов и блокировке цели.
- (void)queueRetry:(ZylOperation *)op password:(NSString *)secret {
    op.failure = nil;
    op.waiting = op.started = NO;
    op.queuedPassword = secret;
    _operationsTimer.fireDate = NSDate.date;
}

- (BOOL)recoverOperation:(ZylOperation *)op {
    if ([op.failure hasPrefix:@"ZYL_DESTINATION_DENIED "]) {
        op.waiting = YES;
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.canChooseDirectories = panel.canCreateDirectories = YES;
        panel.canChooseFiles = NO;
        panel.message = [self word:@"PickFolder"];
        op.prompt = panel;
        panel.directoryURL = [NSURL fileURLWithPath:op.target.stringByDeletingLastPathComponent isDirectory:YES];
        [panel beginSheetModalForWindow:[self operationPromptWindow] completionHandler:^(NSModalResponse choice) {
            if (op.finished || op.cancelled) return;
            if (choice != NSModalResponseOK) { [op cancel]; return; }
            op.target = [op.mode isEqual:@"selection"] ? panel.URL.path :
                [panel.URL.path stringByAppendingPathComponent:op.target.lastPathComponent];
            op.destinationFolder = panel.URL.path;
            [self queueRetry:op password:op.queuedPassword];
        }];
        return YES;
    }
    NSString *reason = op.failure.lowercaseString;
    if (![reason containsString:@"password"] && ![reason containsString:@"encrypted"] &&
        ![reason containsString:@"парол"] && ![reason containsString:@"зашифрован"]) return NO;
    op.waiting = YES;
    [self askPasswordFor:op.name completion:^(NSString *secret) {
        if (op.finished || op.cancelled) return;
        if (secret.length) [self queueRetry:op password:secret];
        else [op cancel];
    }];
    op.prompt = _passwordDialog.window;
    return YES;
}
