// Компоновка главного окна с системными панелями NSSplitViewController.
// AppKit выбирает материал и контраст по версии системы и настройкам доступности.
- (NSView *)buildWorkspace {
    _split = [NSSplitViewController new];
    _places = [ZylPlaces new];
    _places.words = _words;
    __weak Viewer *owner = self;
    _places.navigate = ^(NSURL *url) { [owner browseDirectory:url]; };
    NSViewController *center = [NSViewController new];
    center.view = [NSView new];
    NSViewController *details = [NSViewController new];
    details.view = [NSView new];
    _detailMode = [NSSegmentedControl segmentedControlWithLabels:@[[self word:@"Details"],[self word:@"Preview"]]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(changeDetails:)];
    _detailMode.selectedSegment = 0;
    _detailMode.segmentStyle = NSSegmentStyleAutomatic;
    _detailMode.translatesAutoresizingMaskIntoConstraints = NO;
    [details.view addSubview:_detailMode];
    _previewHost = [NSView new];
    _previewHost.translatesAutoresizingMaskIntoConstraints = NO;
    _previewHost.hidden = YES;
    [details.view addSubview:_previewHost];
    _badge = [NSImageView new];
    _badge.imageScaling = NSImageScaleProportionallyUpOrDown;
    _detailName = [NSTextField labelWithString:@""];
    _detailName.font = [NSFont systemFontOfSize:17 weight:NSFontWeightSemibold];
    _detailInfo = [NSTextField labelWithString:@""];
    _detailInfo.textColor = NSColor.secondaryLabelColor;
    _reveal = [NSButton buttonWithTitle:[self word:@"OpenLocation"] target:self action:@selector(reveal:)];
    _reveal.image = [NSImage imageWithSystemSymbolName:@"folder" accessibilityDescription:nil];
    _reveal.imagePosition = NSImageLeft;
    _location = [NSTextField wrappingLabelWithString:@""];
    _location.textColor = NSColor.secondaryLabelColor;
    _location.selectable = YES;
    _location.alignment = NSTextAlignmentCenter;
    _location.maximumNumberOfLines = 3;
    _location.lineBreakMode = NSLineBreakByTruncatingMiddle;
    NSStackView *stack = [NSStackView stackViewWithViews:@[_badge, _detailName, _detailInfo, _location, _reveal]];
    [_location.widthAnchor constraintEqualToAnchor:stack.widthAnchor].active = YES;
    _detailStack = stack;
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeCenterX;
    stack.spacing = 14;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [details.view addSubview:stack];
    for (NSTextField *label in @[_detailName, _detailInfo]) {
        label.lineBreakMode = NSLineBreakByTruncatingMiddle;
        label.alignment = NSTextAlignmentCenter;
        label.selectable = YES;
        [label.widthAnchor constraintEqualToAnchor:stack.widthAnchor].active = YES;
    }
    [NSLayoutConstraint activateConstraints:@[
        [stack.leadingAnchor constraintEqualToAnchor:details.view.leadingAnchor constant:16],
        [stack.trailingAnchor constraintEqualToAnchor:details.view.trailingAnchor constant:-16],
        [_detailMode.centerXAnchor constraintEqualToAnchor:details.view.centerXAnchor],
        [_detailMode.topAnchor constraintEqualToAnchor:details.view.safeAreaLayoutGuide.topAnchor constant:14],
        [_detailMode.widthAnchor constraintLessThanOrEqualToAnchor:details.view.widthAnchor constant:-16],
        [stack.topAnchor constraintEqualToAnchor:_detailMode.bottomAnchor constant:24],
        [_previewHost.topAnchor constraintEqualToAnchor:_detailMode.bottomAnchor constant:12],
        [_previewHost.leadingAnchor constraintEqualToAnchor:details.view.leadingAnchor constant:10],
        [_previewHost.trailingAnchor constraintEqualToAnchor:details.view.trailingAnchor constant:-10],
        [_previewHost.bottomAnchor constraintEqualToAnchor:details.view.bottomAnchor constant:-12],
        [_badge.widthAnchor constraintEqualToConstant:112], [_badge.heightAnchor constraintEqualToConstant:112]
    ]];
    NSSplitViewItem *sidebar = [NSSplitViewItem sidebarWithViewController:_places];
    sidebar.minimumThickness = 156;
    sidebar.maximumThickness = 320;
    sidebar.preferredThicknessFraction = 0.18;
    NSSplitViewItem *browser = [NSSplitViewItem splitViewItemWithViewController:center];
    browser.minimumThickness = 450;
    _inspector = [NSSplitViewItem inspectorWithViewController:details];
    _inspector.minimumThickness = 244;
    _inspector.maximumThickness = 400;
    _inspector.preferredThicknessFraction = 0.23;
    _inspector.canCollapse = YES;
    _split.splitView.vertical = YES;
    [_split addSplitViewItem:sidebar];
    [_split addSplitViewItem:browser];
    [_split addSplitViewItem:_inspector];
    _split.splitView.autosaveName = @"ZylWorkspace";
    _window.contentViewController = _split;
    [_window setContentSize:NSMakeSize(1140, 680)];
    return center.view;
}

- (NSURL *)representedLocation {
    if (_archive) return [NSURL fileURLWithPath:_archive];
    if (_list.numberOfSelectedRows == 1 && _list.selectedRow < _rows.count)
        return _rows[_list.selectedRow][@"URL"];
    return _directory;
}

- (void)reveal:(id)sender {
    if (!_archive && _list.numberOfSelectedRows > 1) {
        NSArray *selected = [_rows objectsAtIndexes:_list.selectedRowIndexes];
        [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:[selected valueForKey:@"URL"]];
        return;
    }
    NSURL *url = [self representedLocation];
    if (_archive) url = [NSURL fileURLWithPath:[self outerPath:_archive]];
    if (url) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[url]];
}

- (void)refreshInspector {
    NSURL *url = [self representedLocation];
    if (!url || _quick) return;
    NSInteger count = _list.numberOfSelectedRows;
    NSDictionary *row = count == 1 && _list.selectedRow < _rows.count ? _rows[_list.selectedRow] : nil;
    NSString *name = row ? row[@"Leaf"] : [NSFileManager.defaultManager displayNameAtPath:url.path];
    _detailName.stringValue = count > 1 ? [NSString stringWithFormat:@"%@: %ld",
        [self word:@"SelectionCount"], (long)count] : name;
    NSString *location = _archive ? [self archiveLabel] : url.path;
    _detailName.toolTip = row ? row[@"Name"] : location;
    _badge.image = count > 1 ? [NSImage imageWithSystemSymbolName:@"square.stack.3d.up" accessibilityDescription:nil]
        : row ? [self iconForEntry:row] : [NSWorkspace.sharedWorkspace iconForFile:url.path];
    if (!count && _archive) {
        const ZylFormat *format = zylFormatForPath(_archive.lastPathComponent.UTF8String);
        NSImage *image = format ? [NSImage imageNamed:@(format->asset)] : nil;
        if (image) _badge.image = image;
    }
    if (row) {
        _detailInfo.stringValue = [row[@"Directory"] boolValue] ? [self word:@"Folder"] :
            [NSString stringWithFormat:@"%@ · %@", row[@"EntryType"],
             [NSByteCountFormatter stringFromByteCount:[row[@"Size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile]];
    } else if (count > 1) {
        __block unsigned long long total = 0;
        __block NSUInteger files = 0;
        [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger index, BOOL *stop) {
            NSDictionary *entry = self->_rows[index];
            if (![entry[@"Directory"] boolValue]) {
                total += [entry[@"Size"] unsignedLongLongValue];
                files++;
            }
        }];
        _detailInfo.stringValue = files == count ? [NSByteCountFormatter stringFromByteCount:total countStyle:NSByteCountFormatterCountStyleFile] : @"";
    } else {
        _detailInfo.stringValue = [[self word:@"EntryCount"] stringByReplacingOccurrencesOfString:@"{0}"
            withString:@(_rows.count).stringValue];
    }
    _location.stringValue = [location stringByAbbreviatingWithTildeInPath];
    _location.toolTip = location;
    _reveal.toolTip = _archive ? [self outerPath:_archive] : url.path;
    [self resetPreview:row];
}

- (void)toggleDetails:(id)sender {
    _inspector.animator.collapsed = !_inspector.collapsed;
}
