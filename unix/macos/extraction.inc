// Распаковка выделения использует каталог назначения из NSOpenPanel.
// Ответ на коллизию передаётся процессу без повторного запуска декодера.
- (void)extractSelection {
    if (!_list.numberOfSelectedRows || _job.pid)
        return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse answer) {
                    if (answer != NSModalResponseOK)
                        return;
                    zyl_clear(&self->_selection);
                    __block int err = 0;
                    [self->_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
                      NSString *name = self->_rows[i][@"Name"];
                      if ([name hasSuffix:@"/"])
                          name = [name substringToIndex:name.length - 1];
                      err = zyl_enqueue(&self->_selection, "extract", name.UTF8String, "");
                      if (err == EEXIST)
                          err = 0;
                      if (err)
                          *stop = YES;
                    }];
                    if (!err)
                        err = zyl_manifest(&self->_selection);
                    if (err) {
                        [self showError:@(strerror(err))];
                        return;
                    }
                    [self run:@"selection"
                        source:self->_archive
                        target:panel.URL.path
                        member:@(self->_selection.manifest)];
                  }];
}

- (void)askConflict {
    NSString *name = @(_job.conflict);
    _job.conflict[0] = 0;
    NSAlert *a = [NSAlert new];
    a.messageText = [self word:@"ConflictCaption"];
    a.informativeText = name;
    NSArray *choices = @[ @"ConflictReplace", @"ConflictSkip", @"ConflictBoth" ];
    for (NSString *key in choices)
        [a addButtonWithTitle:[self word:key]];
    a.showsSuppressionButton = YES;
    a.suppressionButton.title = [self word:@"ConflictAll"];
    [a beginSheetModalForWindow:_window
              completionHandler:^(NSModalResponse result) {
                NSInteger index = result - NSAlertFirstButtonReturn;
                if (index < 0 || index >= choices.count) {
                    [self cancel:nil];
                    return;
                }
                zyl_answer(&self->_job, [choices[index] UTF8String],
                           a.suppressionButton.state == NSControlStateValueOn);
              }];
}
