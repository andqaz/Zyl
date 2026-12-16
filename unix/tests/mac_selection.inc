// Проверяет обработку мыши таблицей AppKit и передачу точного состава
// смешанного выделения из окна файлов в диалог создания архива.
- (ZylSelectionIcon *)selectionIcon:(NSTableView *)table row:(NSInteger)row {
    NSTableCellView *cell = [table viewAtColumn:[table columnWithIdentifier:@"Name"] row:row makeIfNecessary:YES];
    return (ZylSelectionIcon *)cell.imageView.superview;
}

- (void)clickSelectionIcon:(ZylSelectionIcon *)icon {
    NSWindow *window = icon.window;
    NSPoint point = [icon convertPoint:NSMakePoint(NSMidX(icon.bounds), NSMidY(icon.bounds)) toView:nil];
    NSEvent *(^mouse)(NSEventType) = ^NSEvent *(NSEventType type) {
        return [NSEvent mouseEventWithType:type location:point modifierFlags:0
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber
            context:nil eventNumber:1 clickCount:1 pressure:1];
    };
    [icon mouseEntered:mouse(NSEventTypeMouseMoved)];
    [icon layoutSubtreeIfNeeded];
    NSView *hit = [window.contentView hitTest:point];
    if (hit != icon.check || icon.check.hidden || !icon.icon.hidden) exit(120);
    if (![[self valueForKey:@"list"] numberOfSelectedRows]) [self capture:window name:@"hover"];
    [NSApp postEvent:mouse(NSEventTypeLeftMouseUp) atStart:YES];
    [hit mouseDown:mouse(NSEventTypeLeftMouseDown)];
    [icon mouseExited:mouse(NSEventTypeMouseMoved)];
}

- (void)configureArchive:(NSArray<NSURL *> *)files {
    if (self.checkedSources) {
        if (![files isEqualToArray:self.checkedSources]) exit(123);
        self.checkedSources = nil;
        return;
    }
    [super configureArchive:files];
}

- (void)checkFileSelection:(NSTableView *)table {
    NSArray *rows = [self valueForKey:@"rows"];
    NSArray *names = [rows valueForKey:@"Leaf"];
    NSUInteger folder = [names indexOfObject:@"Photos"], file = [names indexOfObject:@"Budget.csv"];
    if (folder == NSNotFound || file == NSNotFound) exit(119);
    [table deselectAll:nil];
    ZylSelectionIcon *first = [self selectionIcon:table row:folder];
    ZylSelectionIcon *second = [self selectionIcon:table row:file];
    [self clickSelectionIcon:first];
    [self clickSelectionIcon:second];
    if (table.numberOfSelectedRows != 2 || first.check.hidden || second.check.hidden ||
        first.check.state != NSControlStateValueOn || second.check.state != NSControlStateValueOn) exit(121);
    self.checkedSources = @[rows[MIN(folder,file)][@"URL"], rows[MAX(folder,file)][@"URL"]];
    [self create:nil];
    if (self.checkedSources) exit(122);
    [self capture:table.window name:@"checked"];
    [self clickSelectionIcon:first];
    if (table.numberOfSelectedRows != 1 || table.selectedRow != file || !first.check.hidden) exit(124);
    [table deselectAll:nil];
    if (!second.check.hidden || second.icon.hidden) exit(126);
    NSLog(@"PASS file and folder checkboxes, archive sources and deselection");
}
