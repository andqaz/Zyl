// Проверяет живые операции на локальных данных. Снимки делаются после
// подтверждения паузы кодеком и отрисовки NSPopover на следующем кадре.
// Проверяем реальные области нажатия и доставку событий в заголовок
// внутри тестового процесса, без управления системным указателем.
- (void)dragPanel:(ZylOperationPanel *)panel toCorner:(NSInteger)corner {
    NSStackView *body;
    if (@available(macOS 26.0, *)) body = (id)[(NSGlassEffectView *)panel.contentView contentView];
    else body = (id)panel.contentView.subviews.firstObject;
    NSStackView *header = (id)body.arrangedSubviews.firstObject;
    if (header.arrangedSubviews.count != 3) exit(192);
    NSPoint origin = NSZeroPoint;
    for (NSView *view in header.arrangedSubviews) {
        NSPoint point = [view convertPoint:NSMakePoint(NSMidX(view.bounds), NSMidY(view.bounds)) toView:nil];
        NSView *hit = [panel.contentView.superview hitTest:point];
        NSLog(@"Panel hit %@ -> %@", view.className, hit.className);
        if (hit != view && ![hit isDescendantOf:view]) exit(193);
        if (view == (corner & 1 ? panel.moveHandle : header.arrangedSubviews.firstObject)) origin = point;
    }
    NSRect area = panel.screen.visibleFrame;
    NSRect before = panel.frame;
    NSPoint start = [panel convertPointToScreen:origin];
    // Оставляем центр окна и курсор по разные стороны средней линии.
    CGFloat dx = NSMidX(area) + (corner & 1 ? 24 : -24) - NSMidX(before);
    CGFloat dy = NSMidY(area) + (corner & 2 ? -24 : 24) - NSMidY(before);
    for (NSInteger i = 0; i <= 6; i++) {
        NSEventType type = i == 0 ? NSEventTypeLeftMouseDown : i == 6 ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDragged;
        CGFloat t = MIN(1, i / 5.0);
        NSPoint point = [panel convertPointFromScreen:NSMakePoint(start.x+dx*t, start.y+dy*t)];
        [panel sendEvent:[NSEvent mouseEventWithType:type location:point modifierFlags:0
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:panel.windowNumber
            context:nil eventNumber:i clickCount:1 pressure:1]];
        if (i > 0 && i < 6 && (fabs(NSMinX(panel.frame)-NSMinX(before)-dx*t)>1 ||
                               fabs(NSMinY(panel.frame)-NSMinY(before)-dy*t)>1)) exit(194);
    }
}

- (void)checkOperations {
    // Ограничиваем параллелизм теста, чтобы даже на быстром SSD оставалось
    // время нажать паузу и дождаться ответа реального процесса.
    setenv("ZYL_PACK_THREADS", "1", 1);
    setenv("ZYL_EXTRACT_THREADS", "1", 1);
    NSString *root = @(getenv("OP"));
    NSString *tag = NSUUID.UUID.UUIDString;
    NSString *work = [root stringByAppendingPathComponent:tag];
    if (![NSFileManager.defaultManager createDirectoryAtPath:work withIntermediateDirectories:NO attributes:nil error:nil]) exit(24);
    __block int stage = 0;
    __block ZylOperation *pack, *extract;
    __block NSTimeInterval since;
    [NSTimer scheduledTimerWithTimeInterval:0.06 repeats:YES block:^(NSTimer *timer) {
        NSArray<ZylOperation *> *active = [self valueForKey:@"active"];
        NSArray<ZylOperation *> *finished = [self valueForKey:@"completed"];
        ZylOperationPanel *panel = [self valueForKey:@"panel"];
        NSPopover *popover = [self valueForKey:@"operationsPopover"];
        NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
        if (stage != 3 && now - since < 0.35) return;
        switch (stage) {
            case 0: {
                if (![[self valueForKey:@"directory"] isEqual:self.sample]) return;
                ZylPlaces *places = [self valueForKey:@"places"];
                if (places.locations.count < 9) return;
                void (^navigate)(NSURL *) = places.navigate;
                __block NSURL *chosen = nil;
                places.navigate = ^(NSURL *url) { chosen = url; };
                NSInteger row = 0;
                for (ZylPlace *place in places.locations) {
                    if (place.url) {
                        [places.table selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
                        [places choose:places.table];
                        if (![chosen isEqual:place.url]) exit(40);
                        [places highlight:chosen];
                        if (places.table.selectedRow != row) exit(41);
                        if (row > 7) {
                            NSNumber *folder = nil;
                            if (![chosen getResourceValue:&folder forKey:NSURLIsDirectoryKey error:nil] || !folder.boolValue) exit(42);
                            NSLog(@"PASS destination %@", place.title);
                        }
                    }
                    row++;
                }
                places.navigate = navigate;
                [places highlight:self.sample];
                if (getenv("EXPECT_HISTORY") && (finished.count != 2 || ![[finished.firstObject mode] isEqual:@"repair"])) exit(45);
                [self clearOperations:nil];
                [self run:@"pack" source:[root stringByAppendingPathComponent:@"Film"]
                    target:[work stringByAppendingPathComponent:@"Almaty.zip"]];
                pack = active.firstObject;
                stage++;
                break;
            }
            case 1:
                if (pack.finished) exit(25);
                if (pack->task.percent < 5 && pack.elapsed < 0.5) return;
                [pack pauseOrResume];
                stage++;
                break;
            case 2: {
                if (pack.finished) exit(47);
                if (!pack->task.paused) return;
                [self run:@"extract" source:[root stringByAppendingPathComponent:@"Expedition.zip"]
                    target:[work stringByAppendingPathComponent:@"Expedition"]];
                extract = active.firstObject;
                NSWindow *main = [self valueForKey:@"window"];
                [panel setFrameTopLeftPoint:NSMakePoint(NSMaxX(main.frame)-440, NSMaxY(main.frame)-180)];
                [main addChildWindow:panel ordered:NSWindowAbove];
                since = now;
                stage++;
                break;
            }
            case 3:
                if (!extract.finished && extract->task.percent < 5) return;
                if (now - since < 0.24) return;
                if (!extract.finished) [extract pauseOrResume];
                stage++;
                break;
            case 4:
                if (!extract.finished && !extract->task.paused) return;
                [self capture:[self valueForKey:@"window"] name:@"workspace-panel"];
                [panel.parentWindow removeChildWindow:panel];
                [self dragPanel:panel toCorner:0];
                stage = 30;
                since = NSProcessInfo.processInfo.systemUptime;
                break;
            case 30: case 31: case 32: case 33: {
                NSInteger corner = stage - 30;
                NSRect area = panel.screen.visibleFrame, frame = panel.frame;
                CGFloat x = corner & 1 ? NSMaxX(area) - NSMaxX(frame) : NSMinX(frame) - NSMinX(area);
                CGFloat y = corner & 2 ? NSMinY(frame) - NSMinY(area) : NSMaxY(area) - NSMaxY(frame);
                NSLog(@"Corner %ld margins %.1f %.1f shadow %d", (long)corner, x, y, panel.hasShadow);
                if (fabs(x-12)>1 || fabs(y-12)>1 || !panel.hasShadow || panel.movable ||
                    [NSUserDefaults.standardUserDefaults integerForKey:@"OperationCorner"] != corner) exit(191);
                if (corner < 3) {
                    [self dragPanel:panel toCorner:corner+1];
                    stage++;
                } else {
                    [self dragPanel:panel toCorner:1];
                    stage = 11;
                }
                since = now;
                break;
            }
            case 11: {
                [self capture:panel name:@"floating"];
                NSStackView *header = (id)panel.dragHeader;
                NSButton *hide = (id)header.arrangedSubviews.lastObject;
                if (![hide.toolTip isEqual:[self word:@"HintHidePanel"]] ||
                    ![panel.moveHandle.toolTip isEqual:[self word:@"HintMovePanel"]]) exit(195);
                NSArray *before = active.copy;
                [hide performClick:nil];
                if (panel.visible || ![before isEqual:active] || pack.cancelled || extract.cancelled) exit(196);
                [self presentPanel];
                if (!panel.visible) exit(197);
                NSLog(@"PASS hide and reopen with active tasks");
                ZylOperation *prior = [ZylOperation new];
                prior.name = @"Previous.zip";
                prior.mode = @"pack";
                prior.finished = YES;
                [[self valueForKey:@"completed"] addObject:prior];
                [self toggleOperations:[self valueForKey:@"operationsButton"]];
                since = now;
                stage = 5;
                break;
            }
            case 5: {
                if (!popover.shown) exit(27);
                NSView *before = panel.contentView;
                NSArray *running = active.copy;
                NSStackView *body = (id)popover.contentViewController.view.subviews.firstObject;
                NSStackView *header = (id)body.arrangedSubviews.firstObject;
                NSButton *clear = (id)header.arrangedSubviews[1];
                if (!clear.enabled || clear.action != @selector(clearOperations:)) exit(173);
                [clear performClick:nil];
                if (finished.count || ![running isEqual:active] || !pack->task.paused ||
                    panel.contentView != before || !panel.visible || !popover.shown) exit(174);
                NSLog(@"PASS clear history, active %lu", (unsigned long)active.count);
                stage = 18;
                since = now;
                break;
            }
            case 18: {
                if (!popover.shown || !panel.visible || !active.count || finished.count) exit(175);
                NSView *host = popover.contentViewController.view;
                NSStackView *body = (id)host.subviews.firstObject;
                if (!NSContainsRect(host.bounds, body.frame) || body.arrangedSubviews.firstObject.hidden) exit(176);
                [self capture:[self valueForKey:@"window"] name:@"operations"];
                [popover close];
                [pack pauseOrResume];
                if (extract->task.paused) [extract pauseOrResume];
                stage = 6;
                break;
            }
            case 6:
                if (active.count) return;
                if (finished.count != 2 || extract.failure || pack.failure || panel.visible) exit(28);
                [self run:@"pack" source:[root stringByAppendingPathComponent:@"Film"]
                    target:[work stringByAppendingPathComponent:@"Cancelled.zip"]];
                [active.firstObject pauseOrResume];
                stage = 8;
                break;
            case 8: {
                if (!active.count) exit(32);
                if (!((ZylOperation *)active.firstObject)->task.paused) return;
                BOOL clicked = NO;
                for (ZylOperationCard *card in [[self valueForKey:@"cards"] allObjects]) {
                    if (card.operation == active.firstObject && card.window == panel) {
                        [card.cancelButton performClick:nil];
                        clicked = YES;
                        break;
                    }
                }
                if (!clicked) exit(46);
                stage++;
                break;
            }
            case 9:
                if (active.count) return;
                if (finished.count != 3 || panel.visible || ![finished.firstObject cancelled] ||
                    [NSFileManager.defaultManager fileExistsAtPath:[work stringByAppendingPathComponent:@"Cancelled.zip"]]) exit(29);
                [self toggleOperations:[self valueForKey:@"operationsButton"]];
                since = now;
                stage++;
                break;
            case 10:
                [self capture:[self valueForKey:@"window"] name:@"recent"];
                for (ZylOperationCard *card in [[self valueForKey:@"cards"] allObjects]) {
                    if (card.operation == finished.firstObject && card.window == popover.contentViewController.view.window) {
                        [card.cancelButton performClick:nil];
                        break;
                    }
                }
                if (finished.count != 2) exit(30);
                [self clearOperations:nil];
                if (finished.count) exit(31);
                [popover close];
                [self run:@"hash" source:[self.sample.path stringByAppendingPathComponent:@"Expedition.zip"] target:@"sha256"];
                stage = 13;
                break;
            case 13: {
                NSWindow *main = [self valueForKey:@"window"];
                if (active.count || !main.attachedSheet) return;
                [self capture:main.attachedSheet name:@"hash"];
                [main endSheet:main.attachedSheet returnCode:NSAlertSecondButtonReturn];
                [self run:@"repair" source:[self.sample.path stringByAppendingPathComponent:@"Expedition.zip"]
                    target:[work stringByAppendingPathComponent:@"Restored.zip"]];
                stage = 14;
                break;
            }
            case 14:
                if (active.count) return;
                if (finished.count != 2 || ![NSFileManager.defaultManager fileExistsAtPath:[work stringByAppendingPathComponent:@"Restored.zip"]]) exit(43);
                [NSUserDefaults.standardUserDefaults synchronize];
                if (!getenv("CHECK_HISTORY_LIMIT")) {
                    NSLog(@"PASS operations %@", work);
                    exit(0);
                }
                for (NSUInteger i = 0; i < 26; i++)
                    [self run:@"test" source:[self.sample.path stringByAppendingPathComponent:@"Expedition.zip"] target:nil];
                stage = 15;
                break;
            case 15: {
                NSUInteger running = 0;
                for (ZylOperation *entry in active) if (entry->task.pid) running++;
                if (running > 2) exit(48);
                if (active.count) return;
                if (finished.count != 25 || panel.visible) exit(49);
                for (ZylOperation *entry in finished) if (entry.failure || entry.cancelled) exit(50);
                [self toggleOperations:[self valueForKey:@"operationsButton"]];
                since = now;
                stage++;
                break;
            }
            case 16:
                [self capture:[self valueForKey:@"window"] name:@"history-limit"];
                [self clearOperations:nil];
                NSLog(@"PASS history limit, concurrency and operations %@", work);
                exit(0);
            default: exit(44);
        }
        NSLog(@"stage %d active %lu finished %lu", stage, (unsigned long)active.count, (unsigned long)finished.count);
    }];
}
