// Проверяет контекстные команды и системные действия таблицы на открытом
// архиве. Для проверки буфера используем отдельную доску, не затрагивая Finder.
- (void)checkFolderCommands {
    NSTableView *table = [self valueForKey:@"list"];
    NSURL *output = [self.sample.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"Extracted"];
    __block NSInteger step = 0, ticks = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.15 repeats:YES block:^(NSTimer *timer) {
        if (++ticks > 160) exit(205);
        if (![[self valueForKey:@"directory"] isEqual:self.sample] || [[self valueForKey:@"active"] count]) return;
        if (step == 0) {
            NSArray *names = [[self valueForKey:@"rows"] valueForKey:@"Leaf"];
            NSMutableIndexSet *selected = [NSMutableIndexSet indexSet];
            for (NSString *name in @[@"Expedition.zip", @"Travel.7z"]) {
                NSUInteger index = [names indexOfObject:name];
                if (index == NSNotFound) return;
                [selected addIndex:index];
            }
            NSUInteger text = [names indexOfObject:@"Budget.csv"];
            if (text == NSNotFound) exit(210);
            [table selectRowIndexes:[NSIndexSet indexSetWithIndex:text] byExtendingSelection:NO];
            [self saveEntry:nil];
            if (![[self valueForKey:@"preview"] isKindOfClass:ZylTextPreview.class]) exit(211);
            NSLog(@"PASS disk text preview in inspector");
            [table selectRowIndexes:selected byExtendingSelection:NO];
            step++;
            return;
        } else if (step == 1) {
            NSArray *parts = @[@"A.zip.002", @"A.zip.001", @"B.7z.002", @"B.7z.003", @"C.zip"];
            NSArray *expected = @[@"A.zip.002", @"B.7z.002", @"C.zip"];
            if (![[self uniqueArchiveInputs:parts] isEqual:expected]) exit(213);
            NSLog(@"PASS one input per volume series");
            [table.menu update];
            NSInteger test = [table.menu indexOfItemWithTarget:self andAction:@selector(testArchive:)];
            NSInteger extract = [table.menu indexOfItemWithTarget:self andAction:@selector(extract:)];
            if (test < 0 || extract < 0 || ![table.menu itemAtIndex:test].enabled || ![table.menu itemAtIndex:extract].enabled) {
                NSLog(@"Disk menu unavailable: test=%ld extract=%ld key=%d ready=%d selected=%ld",
                      (long)test, (long)extract, table.window.keyWindow, [self canRunArchiveCommand], (long)table.numberOfSelectedRows);
                exit(206);
            }
            NSArray *rows = [[self valueForKey:@"rows"] objectsAtIndexes:table.selectedRowIndexes];
            long long size = [[rows valueForKeyPath:@"@sum.Size"] longLongValue];
            NSString *total = [NSByteCountFormatter stringFromByteCount:size countStyle:NSByteCountFormatterCountStyleFile];
            if (![[[self valueForKey:@"detailInfo"] stringValue] isEqual:total]) exit(212);
            [self capture:[self valueForKey:@"window"] name:@"disk-selection"];
            [table.menu performActionForItemAtIndex:test];
        } else if (step == 2) {
            [self extractArchives:[self archiveInputs] into:output];
        } else if (step == 3) {
            [self run:@"catalog" source:[self.sample.path stringByAppendingPathComponent:@"Travel.7z"] target:nil];
            step++;
            return;
        } else if (step == 4) {
            NSString *path = [self valueForKey:@"archive"];
            if (!path) return;
            NSString *fixture = [@(getenv("OP")) stringByAppendingPathComponent:@"Travel/Travel.7z"];
            if (![path isEqual:fixture] || ![path.stringByResolvingSymlinksInPath isEqual:fixture]) exit(208);
            self.expectedFailure = [NSString stringWithFormat:@"%@\n%@", [self word:@"UpdateLocked"], path];
            if (![NSFileManager.defaultManager removeItemAtPath:path error:nil]) exit(209);
            step++;
            return;
        } else {
            if ([self valueForKey:@"archive"] || self.expectedFailure) return;
            NSArray *names = [[self valueForKey:@"rows"] valueForKey:@"Leaf"];
            if (![names containsObject:@"Expedition.zip"] || [names containsObject:@"Travel.7z"]) return;
            NSLog(@"PASS removed archive returned to containing folder");
            NSLog(@"PASS selected ZIP and 7z verification and extraction");
            exit(0);
        }
        if ([[self valueForKey:@"active"] count] != 2) exit(207);
        step++;
    }];
}

- (NSPasteboard *)archivePasteboard {
    static NSPasteboard *board;
    if (!board) board = [NSPasteboard pasteboardWithUniqueName];
    return board;
}

- (void)checkArchiveFiles {
    ZylTable *table = [self valueForKey:@"list"];
    NSWindow *window = [self valueForKey:@"window"];
    __block NSInteger step = 0;
    __block NSArray *last;
    [NSTimer scheduledTimerWithTimeInterval:0.16 repeats:YES block:^(NSTimer *timer) {
        NSArray *rows = [self valueForKey:@"rows"];
        if (![self valueForKey:@"archive"] || !rows || rows == last ||
            [[self valueForKey:@"operationsTimer"] isValid]) return;
        [table.menu update];
        void (^command)(NSString *) = ^(NSString *key) {
            for (NSMenuItem *item in table.menu.itemArray) {
                if (![item.representedObject isEqual:key]) continue;
                if (!item.enabled) exit(180);
                [table.menu performActionForItemAtIndex:[table.menu indexOfItem:item]];
                return;
            }
            exit(181);
        };
        void (^selectPair)(void) = ^{
            NSIndexSet *indexes = [rows indexesOfObjectsPassingTest:^BOOL(NSDictionary *row, NSUInteger i, BOOL *stop) {
                return [@[@"Folder",@"Alpha.txt"] containsObject:row[@"Name"]];
            }];
            if (indexes.count != 2) exit(182);
            [table selectRowIndexes:indexes byExtendingSelection:NO];
            [window makeFirstResponder:table];
        };
        NSLog(@"Archive edit %ld %@", (long)step, [rows valueForKey:@"Name"]);
        switch (step) {
            case 0: command(@"folder"); break;
            case 1: case 7: case 10: {
                NSWindow *sheet = window.attachedSheet;
                if (!sheet) return;
                NSTextView *editor = (id)sheet.firstResponder;
                if (![editor isKindOfClass:NSTextView.class]) exit(183);
                editor.string = step == 1 ? @"New" : step == 7 ? @"Note.txt" : @"Renamed.txt";
                [sheet makeFirstResponder:nil];
                last = rows;
                [window endSheet:sheet returnCode:NSAlertFirstButtonReturn];
                break;
            }
            case 2:
                selectPair();
                [table copy:nil];
                [self openFolder:@"Dest"];
                break;
            case 3:
                last = rows;
                command(@"paste");
                break;
            case 4:
                last = rows;
                [table paste:nil];
                step = 20;
                return;
            case 20:
                [self openFolder:@""];
                step = 5;
                return;
            case 5:
                selectPair();
                [table cut:nil];
                [self openFolder:@"New"];
                [table paste:nil];
                last = [self valueForKey:@"rows"];
                break;
            case 6: command(@"file"); break;
            case 8: case 9: case 11: {
                NSString *leaf = step == 8 ? @"New/Note.txt" : step == 9 ? @"New/Note (2).txt" : @"New/Renamed.txt";
                NSUInteger i = [[rows valueForKey:@"Name"] indexOfObject:leaf];
                if (i == NSNotFound) exit(184);
                [table selectRowIndexes:[NSIndexSet indexSetWithIndex:i] byExtendingSelection:NO];
                [table.menu update];
                if (step == 8) {
                    last = rows;
                    command(@"duplicate");
                } else if (step == 9) {
                    command(@"rename");
                } else {
                    NSButton *batch = [self valueForKey:@"batchToggle"];
                    batch.state = NSControlStateValueOn;
                    command(@"delete");
                    last = rows;
                    [self saveQueue:nil];
                }
                break;
            }
            case 12:
                [timer invalidate];
                [self capture:window name:@"file-edits"];
                [[self archivePasteboard] releaseGlobally];
                [window performClose:nil];
                break;
        }
        step++;
    }];
}
