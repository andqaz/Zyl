// Источники Finder для боковой панели AppKit. Отображаемые имена берутся
// из системы, переход выполняется по исходному URL, в том числе для томов.
@interface ZylPlaces : NSViewController <NSTableViewDataSource, NSTableViewDelegate>
@property(copy) void (^navigate)(NSURL *);
@property(copy) NSArray<NSURL *> *locations;
@property(strong) NSTableView *table;
- (void)highlight:(NSURL *)directory;
@end

@implementation ZylPlaces
- (void)loadView {
    NSScrollView *scroll = [NSScrollView new];
    scroll.drawsBackground = NO;
    scroll.hasVerticalScroller = YES;
    self.view = scroll;
    _table = [NSTableView new];
    _table.style = NSTableViewStyleSourceList;
    _table.backgroundColor = NSColor.clearColor;
    _table.headerView = nil;
    _table.rowSizeStyle = NSTableViewRowSizeStyleDefault;
    [_table addTableColumn:[[NSTableColumn alloc] initWithIdentifier:@"Place"]];
    _table.columnAutoresizingStyle = NSTableViewUniformColumnAutoresizingStyle;
    _table.autoresizingMask = NSViewWidthSizable;
    _table.dataSource = self;
    _table.delegate = self;
    _table.target = self;
    _table.action = @selector(choose:);
    scroll.documentView = _table;
    [self reloadPlaces:nil];
    for (NSString *event in @[NSWorkspaceDidMountNotification, NSWorkspaceDidUnmountNotification,
                              NSWorkspaceDidRenameVolumeNotification])
        [NSWorkspace.sharedWorkspace.notificationCenter addObserver:self selector:@selector(reloadPlaces:)
                                                              name:event object:nil];
}

- (void)reloadPlaces:(NSNotification *)note {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableOrderedSet *places = [NSMutableOrderedSet orderedSetWithObject:fm.homeDirectoryForCurrentUser];
    for (NSNumber *item in @[@(NSDesktopDirectory), @(NSDocumentDirectory), @(NSDownloadsDirectory),
                             @(NSPicturesDirectory), @(NSMusicDirectory), @(NSMoviesDirectory)]) {
        NSURL *url = [fm URLsForDirectory:item.unsignedIntegerValue inDomains:NSUserDomainMask].firstObject;
        if (url) [places addObject:url];
    }
    [places addObjectsFromArray:[fm mountedVolumeURLsIncludingResourceValuesForKeys:nil
                                   options:NSVolumeEnumerationSkipHiddenVolumes] ?: @[]];
    self.locations = places.array;
    [_table reloadData];
    [_table sizeLastColumnToFit];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return _locations.count; }

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSURL *url = _locations[row];
    NSTableCellView *cell = [table makeViewWithIdentifier:@"Place" owner:self];
    if (!cell) {
        cell = [NSTableCellView new];
        cell.identifier = @"Place";
        NSImageView *icon = [NSImageView new];
        NSTextField *title = [NSTextField labelWithString:@""];
        title.lineBreakMode = NSLineBreakByTruncatingTail;
        icon.translatesAutoresizingMaskIntoConstraints = title.translatesAutoresizingMaskIntoConstraints = NO;
        [cell addSubview:icon];
        [cell addSubview:title];
        cell.imageView = icon;
        cell.textField = title;
        [NSLayoutConstraint activateConstraints:@[
            [icon.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor constant:4],
            [icon.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor],
            [icon.widthAnchor constraintEqualToConstant:18], [icon.heightAnchor constraintEqualToConstant:18],
            [title.leadingAnchor constraintEqualToAnchor:icon.trailingAnchor constant:8],
            [title.trailingAnchor constraintEqualToAnchor:cell.trailingAnchor constant:-4],
            [title.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor]
        ]];
    }
    NSString *label = [NSFileManager.defaultManager displayNameAtPath:url.path];
    cell.textField.stringValue = label;
    NSArray *symbols = @[@"house", @"desktopcomputer", @"doc", @"arrow.down.circle", @"photo", @"music.note", @"film"];
    cell.imageView.image = [NSImage imageWithSystemSymbolName:row < symbols.count ? symbols[row] : @"externaldrive"
                                    accessibilityDescription:label];
    return cell;
}

- (void)choose:(NSTableView *)sender {
    NSInteger index = sender.selectedRow;
    if (index >= 0 && index < _locations.count && _navigate) _navigate(_locations[index]);
}

- (void)highlight:(NSURL *)directory {
    NSInteger best = -1;
    NSUInteger length = 0;
    for (NSUInteger i = 0; i < _locations.count; i++) {
        NSString *path = _locations[i].path;
        if (path.length > length && ([path isEqual:directory.path] ||
            [directory.path hasPrefix:[path isEqual:@"/"] ? path : [path stringByAppendingString:@"/"]])) {
            best = i;
            length = path.length;
        }
    }
    if (best < 0) [_table deselectAll:nil];
    else [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:best] byExtendingSelection:NO];
}
@end
