// Проверяет реальные задания из окон AppKit в изолированной папке.
// Системный выбор пути заменён сохранением в тестовый каталог.
- (void)saveComparison:(ZylOperation *)op selection:(NSDictionary *)selection {
    if (!self.featureRoot) { [super saveComparison:op selection:selection]; return; }
    [self applyComparison:op selection:selection output:[self.featureRoot stringByAppendingPathComponent:@"Updated.zip"]];
}

- (void)checkFeatures {
    NSFileManager *fs = NSFileManager.defaultManager;
    self.featureRoot = [self.sample.path.stringByDeletingLastPathComponent stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSString *folder = [self.featureRoot stringByAppendingPathComponent:@"Travel"];
    NSString *archive = [self.sample.path stringByAppendingPathComponent:@"Expedition.zip"];
    NSString *manifest = [self.featureRoot stringByAppendingPathComponent:@"Checksums.json"];
    NSURL *exported = [NSURL fileURLWithPath:[self.featureRoot stringByAppendingPathComponent:@"Comparison.json"]];
    if (![fs createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil]) exit(60);
    for (NSString *name in @[@"Photos", @"Routes", @"Equipment.txt", @"Map.pdf"]) {
        if (![fs copyItemAtPath:[self.sample.path stringByAppendingPathComponent:name]
            toPath:[folder stringByAppendingPathComponent:name] error:nil]) exit(61);
    }
    for (NSString *name in @[@"Notes", @"Almaty", @"Charyn", @"Log", @"Guide", @"Medeu", @"Kolsai", @"Talgar", @"Turgen", @"Kaskelen", @"Astana", @"Issyk"]) {
        if (![name writeToFile:[folder stringByAppendingPathComponent:[name stringByAppendingPathExtension:@"txt"]]
            atomically:YES encoding:NSUTF8StringEncoding error:nil]) exit(62);
    }
    NSWindow *window = [self valueForKey:@"window"];
    __block int stage = 0, ticks = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.65 repeats:YES block:^(NSTimer *timer) {
        if (++ticks > 35) { NSLog(@"Timeout %d %@", stage, [self valueForKey:@"completed"]); exit(63); }
        ZylComparison *model = [self valueForKey:@"comparison"];
        if ([[self valueForKey:@"active"] count]) return;
        switch (stage) {
            case 0:
                [self compareSource:archive folder:folder];
                break;
            case 1:
                if (!model.dialog.window.visible) return;
                if (!model.editable || !model.groups[0].count || !model.groups[1].count || !model.groups[2].count) exit(64);
                [model.marks[0] addIndex:0];
                [model.marks[1] addIndex:0];
                [model changeGroup:nil];
                [model writeReportToURL:exported];
                break;
            case 2:
                if (!model.exportButton.enabled) return;
                if (![[NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfURL:exported]
                    options:0 error:nil] isEqual:model.report]) exit(69);
                NSLog(@"PASS full JSON comparison export");
                [self capture:window name:@"compare"];
                [model.dialog.buttons.firstObject performClick:nil];
                break;
            case 3:
                if (window.attachedSheet) return;
                if (![fs fileExistsAtPath:[self.featureRoot stringByAppendingPathComponent:@"Updated.zip"]]) exit(65);
                [self run:@"manifest" source:folder target:manifest];
                break;
            case 4:
                if (![fs fileExistsAtPath:manifest]) exit(66);
                if (![fs removeItemAtPath:[folder stringByAppendingPathComponent:@"Notes.txt"] error:nil]) exit(67);
                [self run:@"audit" source:folder target:manifest];
                break;
            case 5:
                if (!model.dialog.window.visible) return;
                if (model.editable || model.groups[2].count != 1) exit(68);
                [self capture:window name:@"audit"];
                [model.dialog.buttons.firstObject performClick:nil];
                break;
            case 6:
                if (window.attachedSheet) return;
                [self convertArchives:@[archive, [self.featureRoot stringByAppendingPathComponent:@"Updated.zip"]]];
                break;
            case 7:
                [self capture:window name:@"convert"];
                [window endSheet:window.attachedSheet returnCode:NSAlertThirdButtonReturn];
                break;
            default:
                NSLog(@"PASS comparison, selective ZIP, manifest audit, conversion sheet");
                exit(0);
        }
        stage++;
    }];
}

// Уровни открываются тем же действием таблицы, что и при двойном щелчке.
- (void)enterMember:(NSString *)member {
    NSArray *rows = [self valueForKey:@"rows"];
    NSUInteger row = [[rows valueForKey:@"Leaf"] indexOfObject:member];
    if (row == NSNotFound) { NSLog(@"Missing %@ in %@", member, rows); exit(70); }
    NSTableView *list = [self valueForKey:@"list"];
    [list selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
    NSWindow *window = [self valueForKey:@"window"];
    [window makeFirstResponder:list];
    if (window.keyWindow) {
        if (![self canNavigate:@"OpenSelection"]) exit(81);
        NSMenuItem *item = [[NSApp.mainMenu itemWithTitle:[self word:@"GoMenu"]].submenu itemWithTitle:[self word:@"OpenSelection"]];
        if (!item || item.action != @selector(navigateFromMenu:)) exit(82);
        [self navigateFromMenu:item];
    } else [self saveEntry:nil];
}

- (void)checkNested {
    NSString *root = [self.sample.path.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"Journey.zip"];
    NSString *output = [self.sample.path.stringByDeletingLastPathComponent stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    __block int stage = 0, ticks = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.45 repeats:YES block:^(NSTimer *timer) {
        if (++ticks > 50) { NSLog(@"Nested timeout %d", stage); exit(71); }
        NSString *path = [self valueForKey:@"archive"];
        NSString *folder = [self valueForKey:@"folder"];
        NSDictionary *chain = [self valueForKey:@"nested"];
        if (![[self valueForKey:@"progress"] isHidden]) return;
        switch (stage) {
            case 0:
                [self run:@"catalog" source:root target:nil];
                break;
            case 1:
                [self enterMember:@"Travel"];
                [self enterMember:@"Алматы.zip"];
                break;
            case 2:
                if (![path.lastPathComponent isEqual:@"Алматы.zip"] || [self canEditArchive] ||
                    ![[self archiveLabel] isEqual:[root stringByAppendingPathComponent:@"Travel/Алматы.zip"]]) exit(72);
                [self capture:[self valueForKey:@"window"] name:@"nested"];
                [self enterMember:@"Itinerary.txt"];
                stage = 10;
                return;
            case 10:
                if (![self valueForKey:@"preview"]) exit(79);
                break;
            case 11:
                [self capture:[self valueForKey:@"window"] name:@"nested-preview"];
                [self run:@"extract" source:path target:output];
                break;
            case 12: {
                if ([[self valueForKey:@"active"] count]) return;
                NSString *file = [output stringByAppendingPathComponent:@"Itinerary.txt"];
                NSString *text = [NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil];
                if (![text isEqual:@"Almaty • Kolsai • Charyn"]) exit(80);
                [self enterMember:@"Second.zip"];
                stage = 3;
                return;
            }
            case 3:
                [self enterMember:@"Third.zip"];
                break;
            case 4:
                self.expectedFailure = [self word:@"NestedDepth"];
                [self enterMember:@"Fourth.zip"];
                if (self.expectedFailure || chain.count != 3) exit(73);
                [self goHistory:[self valueForKey:@"back"]];
                break;
            case 5:
                if (![path.lastPathComponent isEqual:@"Second.zip"]) exit(74);
                [self goHistory:[self valueForKey:@"forward"]];
                break;
            case 6:
                if (![path.lastPathComponent isEqual:@"Third.zip"]) exit(75);
                [self up:nil];
                break;
            case 7: case 8:
                [self up:nil];
                break;
            default: {
                if (![path isEqual:root] || ![folder isEqual:@"Travel"] || ![self canEditArchive]) exit(76);
                self.expectedFailure = [self word:@"PreviewLimit"];
                [self openNested:@{@"Size":@268435457}];
                if (self.expectedFailure) exit(77);
                NSArray *paths = chain.allKeys;
                [self applicationWillTerminate:[NSNotification notificationWithName:NSApplicationWillTerminateNotification object:NSApp]];
                for (NSString *file in paths)
                    if ([NSFileManager.defaultManager fileExistsAtPath:file.stringByDeletingLastPathComponent]) exit(78);
                NSLog(@"PASS nested ZIP, Quick Look, extraction, Unicode, limits, history, parent folder and cleanup");
                exit(0);
            }
        }
        stage++;
    }];
}

// Полный цикл фоновой фильтрации. Быстрые изменения запроса не должны
// возвращать в таблицу результаты отменённого поиска.
- (void)checkLargeSearch {
    NSWindow *window = [self valueForKey:@"window"];
    NSTableView *table = [self valueForKey:@"list"];
    NSSearchField *field = [self valueForKey:@"search"];
    NSString *source = [self.sample.path.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"Reports.zip"];
    __block NSInteger stage = 0;
    __block NSTimeInterval began = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.05 repeats:YES block:^(NSTimer *timer) {
        if ([self valueForKey:@"filter"] || ![[self valueForKey:@"cancel"] isHidden]) return;
        NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
        switch (stage) {
            case 0:
                began = now;
                [self run:@"catalog" source:source target:nil];
                break;
            case 1:
                if (table.numberOfRows != 100) exit(118);
                NSLog(@"100k open %.3f s", now - began);
                began = now;
                field.stringValue = @"*.csv";
                [self changeSearchScope:[field.searchMenuTemplate itemAtIndex:1]];
                field.stringValue = @"report-9*";
                [self renderFolder];
                field.stringValue = @"report-9999?.csv";
                [self renderFolder];
                break;
            case 2:
                if (table.numberOfRows != 10) exit(119);
                NSLog(@"100k filtered %.3f s", now - began);
                [table selectRowIndexes:[NSIndexSet indexSetWithIndex:3] byExtendingSelection:NO];
                break;
            case 3:
                [self capture:window name:@"large-search"];
                [self locateSearchResult];
                break;
            default:
                if (table.numberOfRows != 1000 || table.selectedRow < 0 ||
                    ![[self valueForKey:@"folder"] isEqual:@"Region-99"]) exit(120);
                NSLog(@"PASS search, cancellation, mask and location");
                exit(0);
        }
        stage++;
    }];
}
