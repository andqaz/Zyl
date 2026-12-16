// Проверяет контекстные команды и системные действия таблицы на открытом
// архиве. Для проверки буфера используем отдельную доску, не затрагивая Finder.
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
