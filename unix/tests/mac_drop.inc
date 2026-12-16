// Проверяет импорт из файлового буфера AppKit и исполнение обещаний Finder.
// Использует реальные обработчики таблицы и архивное ядро в изолированном окне.
- (void)checkFileDrop {
    NSTableView *table = [self valueForKey:@"list"];
    NSArray *sets = @[@[@"Notes.txt"], @[@"Budget.csv", @"Map.pdf"], @[@"Photos"],
                      @[@"Routes", @"Almaty"], @[@"Travel.ini", @"Other"], @[@"Expedition.zip"]];
    __block NSUInteger index = 0;
    __block BOOL submitted = NO;
    __block NSUInteger outstanding = 0;
    __block NSUInteger completed = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.08 repeats:YES block:^(NSTimer *timer) {
        if (![self valueForKey:@"archive"] || outstanding || [[self valueForKey:@"operationsTimer"] isValid]) return;
        if (completed) {
            if (completed != [sets[index] count]) exit(160);
            NSLog(@"PASS drop %@", sets[index]);
            completed = 0;
            submitted = NO;
            if (++index == sets.count) {
                [timer invalidate];
                [[self valueForKey:@"window"] performClose:nil];
                return;
            }
        }
        NSArray *names = sets[index];
        if (!index && !submitted) {
            NSString *archive = [self valueForKey:@"archive"];
            NSString *alias = [archive stringByAppendingString:@".link"];
            if (link(archive.fileSystemRepresentation, alias.fileSystemRepresentation) ||
                ![self sourceIncludesArchive:alias] ||
                ![self sourceIncludesArchive:archive.stringByDeletingLastPathComponent] ||
                [self sourceIncludesArchive:self.sample.path]) exit(168);
            NSSet *taken = [NSSet setWithArray:@[@"Photos/Lake.jpg", @"Photos/Lake (2).jpg"]];
            if (![[self freeMember:@"Photos/Lake.jpg" taken:taken] isEqual:@"Photos/Lake (3).jpg"]) exit(169);
            NSLog(@"PASS archive source guard and keep both");
        }
        if (!submitted) {
            NSMutableArray *urls = [NSMutableArray array];
            for (NSString *name in names) [urls addObject:[self.sample URLByAppendingPathComponent:name]];
            ZylDropInput *input = [ZylDropInput new];
            input.draggingPasteboard = [NSPasteboard pasteboardWithUniqueName];
            if (![input.draggingPasteboard writeObjects:urls]) exit(161);
            if ([self tableView:table validateDrop:(id)input proposedRow:-1 proposedDropOperation:NSTableViewDropOn]
                != NSDragOperationCopy) exit(162);
            if (![self tableView:table acceptDrop:(id)input row:-1 dropOperation:NSTableViewDropOn]) exit(163);
            [input.draggingPasteboard releaseGlobally];
            submitted = YES;
            return;
        }
        NSArray *rows = [self valueForKey:@"rows"];
        NSMutableIndexSet *selection = [NSMutableIndexSet indexSet];
        for (NSUInteger i = 0; i < rows.count; i++)
            if ([names containsObject:rows[i][@"Leaf"]]) [selection addIndex:i];
        if (selection.count != names.count) return;
        [table selectRowIndexes:selection byExtendingSelection:NO];
        outstanding = selection.count;
        NSMutableArray *providers = [NSMutableArray array];
        [selection enumerateIndexesUsingBlock:^(NSUInteger row, BOOL *stop) {
            NSFilePromiseProvider *provider = (id)[self tableView:table pasteboardWriterForRow:row];
            if (!provider) exit(164);
            [providers addObject:provider];
        }];
        // Обычный буфер позволяет проверить типы обещаний. Запрос файлов
        // в Finder делает системный сеанс, здесь вызываем делегат напрямую.
        NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
        if (![board writeObjects:providers]) exit(166);
        NSArray *receivers = [board readObjectsForClasses:@[NSFilePromiseReceiver.class] options:@{}];
        if (receivers.count != providers.count) exit(167);
        [board releaseGlobally];
        for (NSFilePromiseProvider *provider in providers) {
            NSString *name = [self filePromiseProvider:provider fileNameForType:provider.fileType];
            NSURL *target = [[NSURL fileURLWithPath:@(getenv("DEST"))] URLByAppendingPathComponent:name];
            [self filePromiseProvider:provider writePromiseToURL:target completionHandler:^(NSError *error) {
                if (error) { NSLog(@"Export %@: %@", name, error); exit(165); }
                completed++;
                outstanding--;
            }];
        }
    }];
}
