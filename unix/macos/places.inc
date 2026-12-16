// Источники Finder для боковой панели AppKit. Отображаемые имена берутся
// из системы, переход выполняется по исходному URL, в том числе для томов.
#include "place_sources.inc"
@interface ZylPlaces : NSViewController <NSTableViewDataSource, NSTableViewDelegate>
@property(copy) void (^navigate)(NSURL *);
@property(copy) NSArray<ZylPlace *> *locations;
@property(copy) NSDictionary<NSString *, NSString *> *words;
@property(strong) NSURL *current;
@property NSUInteger generation;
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
    NSUInteger generation = ++_generation;
    NSDictionary *words = self.words;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSFileManager *fm = NSFileManager.defaultManager;
        NSMutableArray *items = [NSMutableArray array];
        [items addObject:[ZylPlace named:words[@"Library"] url:nil symbol:nil]];
        NSURL *home = fm.homeDirectoryForCurrentUser;
        [items addObject:[ZylPlace named:home.lastPathComponent url:home symbol:@"house"]];
        NSArray *folders = @[
            @[@(NSDesktopDirectory), @"desktopcomputer", @"Desktop"],
            @[@(NSDownloadsDirectory), @"arrow.down.circle", @"Downloads"],
            @[@(NSDocumentDirectory), @"doc", @"Documents"],
            @[@(NSPicturesDirectory), @"photo", @"Pictures"],
            @[@(NSMusicDirectory), @"music.note", @"Music"],
            @[@(NSMoviesDirectory), @"film", @"Movies"]
        ];
        for (NSArray *folder in folders) {
            NSURL *url = [fm URLsForDirectory:[folder[0] unsignedIntegerValue] inDomains:NSUserDomainMask].firstObject;
            if (url) [items addObject:[ZylPlace named:words[folder[2]] url:url symbol:folder[1]]];
        }
        [items addObject:[ZylPlace named:words[@"Drives"] url:nil symbol:nil]];
        [items addObjectsFromArray:ZylPlace.volumes];
        NSArray *clouds = ZylPlace.cloudRoots;
        if (clouds.count) {
            [items addObject:[ZylPlace named:words[@"CloudStorage"] url:nil symbol:nil]];
            [items addObjectsFromArray:clouds];
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self.generation != generation) return;
            self.locations = items;
            [self.table reloadData];
            [self.table sizeLastColumnToFit];
            [self highlight:self.current];
        });
    });
}

- (BOOL)tableView:(NSTableView *)table isGroupRow:(NSInteger)row { return !_locations[row].url; }
- (BOOL)tableView:(NSTableView *)table shouldSelectRow:(NSInteger)row { return _locations[row].url != nil; }

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return _locations.count; }

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    ZylPlace *place = _locations[row];
    if (!place.url) {
        NSTextField *header = [NSTextField labelWithString:place.title];
        header.font = [NSFont preferredFontForTextStyle:NSFontTextStyleSubheadline options:@{}];
        header.textColor = NSColor.secondaryLabelColor;
        return header;
    }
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
    cell.textField.stringValue = place.title;
    NSURL *app = place.application ? [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:place.application] : nil;
    cell.imageView.image = app ? [NSWorkspace.sharedWorkspace iconForFile:app.path]
        : [NSImage imageWithSystemSymbolName:place.symbol accessibilityDescription:place.title];
    cell.imageView.imageScaling = NSImageScaleProportionallyDown;
    return cell;
}

- (void)choose:(NSTableView *)sender {
    NSInteger index = sender.selectedRow;
    if (index >= 0 && index < _locations.count && _navigate && _locations[index].url) _navigate(_locations[index].url);
}

- (void)highlight:(NSURL *)directory {
    _current = directory;
    NSInteger best = -1;
    NSUInteger length = 0;
    for (NSUInteger i = 0; i < _locations.count; i++) {
        NSString *path = _locations[i].url.path;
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
