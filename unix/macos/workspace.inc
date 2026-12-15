// Компоновка главного окна с системными панелями NSSplitViewController.
// AppKit выбирает материал и контраст по версии системы и настройкам доступности.
- (NSView *)buildWorkspace {
    _split = [NSSplitViewController new];
    _places = [ZylPlaces new];
    __weak Viewer *owner = self;
    _places.navigate = ^(NSURL *url) { [owner browseDirectory:url]; };
    NSViewController *center = [NSViewController new];
    center.view = [NSView new];
    NSViewController *details = [NSViewController new];
    details.view = [NSView new];
    _badge = [NSImageView new];
    _badge.imageScaling = NSImageScaleProportionallyUpOrDown;
    _detailName = [NSTextField labelWithString:@""];
    _detailName.font = [NSFont systemFontOfSize:17 weight:NSFontWeightSemibold];
    _detailInfo = [NSTextField labelWithString:@""];
    _detailInfo.textColor = NSColor.secondaryLabelColor;
    _reveal = [NSButton buttonWithTitle:[self word:@"OpenLocation"] target:self action:@selector(reveal:)];
    _reveal.image = [NSImage imageWithSystemSymbolName:@"folder" accessibilityDescription:nil];
    _reveal.imagePosition = NSImageLeft;
    NSStackView *stack = [NSStackView stackViewWithViews:@[_badge, _detailName, _detailInfo, _reveal]];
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
        [stack.topAnchor constraintEqualToAnchor:details.view.safeAreaLayoutGuide.topAnchor constant:32],
        [_badge.widthAnchor constraintEqualToConstant:112], [_badge.heightAnchor constraintEqualToConstant:112]
    ]];
    NSSplitViewItem *sidebar = [NSSplitViewItem sidebarWithViewController:_places];
    sidebar.minimumThickness = 156;
    sidebar.maximumThickness = 320;
    sidebar.preferredThicknessFraction = 0.18;
    NSSplitViewItem *browser = [NSSplitViewItem splitViewItemWithViewController:center];
    browser.minimumThickness = 450;
    _inspector = [NSSplitViewItem inspectorWithViewController:details];
    _inspector.minimumThickness = 218;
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
    NSURL *url = [self representedLocation];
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
    _detailName.toolTip = row ? row[@"Name"] : url.path;
    _badge.image = count > 1 ? [NSImage imageWithSystemSymbolName:@"square.stack.3d.up" accessibilityDescription:nil]
        : _archive && row ? [self iconForEntry:row] : [NSWorkspace.sharedWorkspace iconForFile:url.path];
    if (row) {
        _detailInfo.stringValue = [row[@"Directory"] boolValue] ? [self word:@"Folder"] :
            [NSString stringWithFormat:@"%@ · %@", row[@"EntryType"],
             [NSByteCountFormatter stringFromByteCount:[row[@"Size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile]];
    } else {
        _detailInfo.stringValue = [[self word:@"EntryCount"] stringByReplacingOccurrencesOfString:@"{0}"
            withString:@(_rows.count).stringValue];
    }
    _reveal.toolTip = url.path;
}

- (void)toggleDetails:(id)sender {
    _inspector.animator.collapsed = !_inspector.collapsed;
}
