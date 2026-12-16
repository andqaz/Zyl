// Виртуализированный список различий SHA-256. Индексы выделения хранятся
// отдельно по группам и применяются только к исходному проверенному плану.
@interface ZylComparison : NSObject <NSTableViewDelegate, NSTableViewDataSource>
@property(copy) NSArray<NSArray<NSString *> *> *groups;
@property(copy) NSArray<NSMutableIndexSet *> *marks;
@property(strong) NSTableView *table;
@property(strong) NSPopUpButton *group;
@property(strong) NSButton *toggle;
@property(strong) NSTextField *counter;
@property(strong) NSAlert *dialog;
@property(copy) NSDictionary *report;
@property(strong) NSButton *exportButton;
@property BOOL editable;
@property(copy) NSString *selectionTitle;
- (NSView *)build:(NSDictionary *)report word:(NSString *(^)(NSString *))word;
- (NSDictionary *)selection;
@end

@implementation ZylComparison

// Отчёт содержит все результаты, даже когда для обновления ZIP отмечена только их часть.
- (void)writeReportToURL:(NSURL *)url {
    NSDictionary *snapshot = self.report;
    self.exportButton.enabled = NO;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        NSData *data = [NSJSONSerialization dataWithJSONObject:snapshot options:NSJSONWritingPrettyPrinted error:&error];
        if (data) [data writeToURL:url options:NSDataWritingWithoutOverwriting error:&error];
        dispatch_async(dispatch_get_main_queue(), ^{
            self.exportButton.enabled = YES;
            if (error) [NSApp presentError:error];
        });
    });
}

- (void)exportReport:(id)sender {
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = @[UTTypeJSON];
    panel.nameFieldStringValue = @"Zyl.compare.json";
    [panel beginSheetModalForWindow:self.dialog.window completionHandler:^(NSModalResponse choice) {
        if (choice == NSModalResponseOK) [self writeReportToURL:panel.URL];
    }];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
    return _groups[_group.indexOfSelectedItem].count;
}

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSInteger index = _group.indexOfSelectedItem;
    NSString *name = _groups[index][row];
    if (!_editable) {
        NSTextField *text = [table makeViewWithIdentifier:@"file" owner:self] ?: [NSTextField labelWithString:@""];
        text.identifier = @"file";
        text.stringValue = name;
        text.toolTip = name;
        text.lineBreakMode = NSLineBreakByTruncatingMiddle;
        return text;
    }
    NSButton *check = [table makeViewWithIdentifier:@"choice" owner:self];
    if (!check) {
        check = [NSButton checkboxWithTitle:@"" target:self action:@selector(mark:)];
        check.identifier = @"choice";
        check.cell.lineBreakMode = NSLineBreakByTruncatingMiddle;
    }
    check.title = name;
    check.toolTip = name;
    check.tag = row;
    check.state = [_marks[index] containsIndex:row];
    return check;
}

- (void)refreshCount {
    NSUInteger total = 0;
    for (NSIndexSet *set in _marks) total += set.count;
    _counter.stringValue = [NSString stringWithFormat:@"%@: %lu", _selectionTitle, (unsigned long)total];
    NSInteger index = _group.indexOfSelectedItem;
    NSUInteger marked = _marks[index].count, count = _groups[index].count;
    _toggle.enabled = count > 0;
    _toggle.state = !marked ? NSControlStateValueOff : marked == count ? NSControlStateValueOn : NSControlStateValueMixed;
    if (_editable) _dialog.buttons.firstObject.enabled = total != 0;
}

- (void)mark:(NSButton *)button {
    NSMutableIndexSet *marked = _marks[_group.indexOfSelectedItem];
    if (button.state) [marked addIndex:button.tag];
    else [marked removeIndex:button.tag];
    [self refreshCount];
}

- (void)changeGroup:(id)sender {
    [_table reloadData];
    if (_table.numberOfRows) [_table scrollRowToVisible:0];
    [self refreshCount];
}

- (void)toggleGroup:(id)sender {
    NSInteger index = _group.indexOfSelectedItem;
    NSMutableIndexSet *set = _marks[index];
    if (set.count == _groups[index].count) [set removeAllIndexes];
    else [set addIndexesInRange:NSMakeRange(0, _groups[index].count)];
    [self changeGroup:nil];
}

- (NSView *)build:(NSDictionary *)report word:(NSString *(^)(NSString *))word {
    NSMutableArray *groups = [NSMutableArray array];
    _marks = @[[NSMutableIndexSet indexSet], [NSMutableIndexSet indexSet], [NSMutableIndexSet indexSet]];
    _selectionTitle = word(@"SelectionCount");
    _group = [NSPopUpButton new];
    _group.target = self;
    _group.action = @selector(changeGroup:);
    NSArray *keys = @[@"Extra", @"Changed", @"Missing"];
    NSArray *labels = _editable ? @[@"AddGroup", @"ReplaceGroup", @"DeleteGroup"] : @[@"Extra", @"DiffChanged", @"Missing"];
    NSInteger initial = -1;
    for (NSInteger i = 0; i < keys.count; ++i) {
        NSArray *items = [report[keys[i]] isKindOfClass:NSArray.class] ? report[keys[i]] : @[];
        [groups addObject:items];
        [_group addItemWithTitle:[NSString stringWithFormat:@"%@ (%lu)", word(labels[i]), (unsigned long)items.count]];
        if (items.count && initial < 0) initial = i;
    }
    _groups = groups;
    [_group selectItemAtIndex:MAX(0, initial)];
    _toggle = [NSButton checkboxWithTitle:word(@"AllGroup") target:self action:@selector(toggleGroup:)];
    _toggle.allowsMixedState = YES;
    _toggle.hidden = !_editable;
    _counter = [NSTextField labelWithString:@""];
    _counter.hidden = !_editable;
    NSTextField *same = [NSTextField labelWithString:[NSString stringWithFormat:@"%@: %@", word(@"Matched"), report[@"Matched"]]];
    same.textColor = NSColor.secondaryLabelColor;
    self.report = report;
    _exportButton = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"square.and.arrow.up"
        accessibilityDescription:word(@"SaveReport")] target:self action:@selector(exportReport:)];
    _exportButton.toolTip = word(@"SaveReport");
    NSStackView *top = [NSStackView stackViewWithViews:@[_group, same, _exportButton]];
    [_group setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    _table = [NSTableView new];
    _table.headerView = nil;
    _table.rowHeight = 26;
    _table.selectionHighlightStyle = NSTableViewSelectionHighlightStyleNone;
    _table.columnAutoresizingStyle = NSTableViewUniformColumnAutoresizingStyle;
    [_table addTableColumn:[[NSTableColumn alloc] initWithIdentifier:@"name"]];
    _table.delegate = self;
    _table.dataSource = self;
    NSScrollView *scroll = [NSScrollView new];
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = YES;
    scroll.borderType = NSBezelBorder;
    scroll.documentView = _table;
    NSStackView *bottom = [NSStackView stackViewWithViews:@[_toggle, _counter]];
    [_counter setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    _counter.alignment = NSTextAlignmentRight;
    NSStackView *layout = [NSStackView stackViewWithViews:@[top, scroll, bottom]];
    layout.orientation = NSUserInterfaceLayoutOrientationVertical;
    layout.alignment = NSLayoutAttributeLeading;
    bottom.hidden = !_editable;
    for (NSView *view in @[top, scroll, bottom]) [view.widthAnchor constraintEqualToConstant:490].active = YES;
    [scroll.heightAnchor constraintEqualToConstant:MIN(236, MAX(112, NSScreen.mainScreen.visibleFrame.size.height - 380))].active = YES;
    [self changeGroup:nil];
    [layout setFrameSize:layout.fittingSize];
    [layout layoutSubtreeIfNeeded];
    [_table sizeLastColumnToFit];
    return layout;
}

- (NSDictionary *)selection {
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    NSArray *keys = @[@"Add", @"Replace", @"Delete"];
    for (NSInteger i = 0; i < keys.count; ++i)
        result[keys[i]] = [_groups[i] objectsAtIndexes:_marks[i]];
    return result;
}
@end
