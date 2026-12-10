// Интерфейс архиватора на AppKit. Панели Finder и системная панель инструментов
// используют оформление текущей macOS. Кодек работает в отдельном процессе.
#import "../editor.h"
#import "../preferences.h"
#import "../queue.h"
#import "../task.h"
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <errno.h>
#include <unistd.h>
#include "../update_session.h"

#include "../../shared/formats.h"
static NSArray<NSString *> *archiveExtensions(void) {
    NSMutableArray *result = [NSMutableArray array];
    for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) [result addObject:@(zylFormats[i].ext)];
    return result;
}

static BOOL editablePath(NSString *path) {
    const ZylFormat *type = path ? zylFormatForPath(path.UTF8String) : NULL;
    return type && !strcmp(type->role, "edit");
}

#include "password.inc"
#include "draft.inc"
#include "drop.inc"
@interface Viewer : NSObject <NSApplicationDelegate, NSWindowDelegate, NSTableViewDataSource,
                              NSTableViewDelegate, NSToolbarDelegate>
@end

@implementation Viewer {
    NSWindow *_window;
    __weak NSAlert *_draftOptions;
    NSView *_homeUtilities, *_navigation;
    NSTableHeaderView *_columnHeader;
    ZylTable *_list;
    ZylSecret *_password;
    NSTextField *_status, *_quickValue;
    NSProgressIndicator *_progress;
    NSButton *_cancel, *_batchToggle;
    BOOL _scheduledSave;
    NSDictionary *_words;
    NSArray<NSDictionary *> *_rows;
    NSString *_archive, *_pending, *_mode, *_lastTarget, *_lastMember;
    ZylTask _job;
    struct stat _stamp;
    ZylQueue _queue, _selection, _packFiles;
    NSMutableArray<NSString *> *_shellArchives;
    NSMutableArray *_promises;
    NSURL *_promiseDir;
    ZylCopy *_copies, *_editing;
    NSMenu *_editMenu;
    NSMutableArray<NSURL *> *_earlyURLs;
    NSString *_deferredService;
    NSArray *_catalog;
    NSString *_folder;
    NSSearchField *_search;
    NSTextField *_pathLabel;
    NSPopUpButton *_encoding;
    NSString *_language, *_updateFile, *_updateTag, *_updateDigest;
    BOOL _silentUpdate;
    BOOL _closeAfterSave;
    BOOL _closing, _cancelled, _quick;
    NSProgressIndicator *_quickBar;
}

- (NSString *)word:(NSString *)key {
    return _words[key] ?: key;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    NSBundle *bundle = NSBundle.mainBundle;
    NSString *locale =
        [NSBundle preferredLocalizationsFromArray:@[ @"en", @"kk", @"ru" ]].firstObject ?: @"en";
    NSURL *cache = [NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *updateDir = [cache URLByAppendingPathComponent:@"zyl-updates"];
    if ([NSFileManager.defaultManager createDirectoryAtURL:updateDir withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions:@0700} error:nil])
        begin_update_session(updateDir.path.fileSystemRepresentation);
    [self loadPreferences];
    if (strcmp(getenv("ZYL_LANGUAGE"), "System"))
        locale = @(getenv("ZYL_LANGUAGE"));
    _language = locale;
    NSURL *url = [bundle URLForResource:locale withExtension:@"json" subdirectory:@"Languages"];
    NSData *data = [NSData dataWithContentsOfURL:url];
    if (data)
        _words = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    NSMenu *menu = [NSMenu new], *appMenu = [NSMenu new];
    NSMenuItem *root = [menu addItemWithTitle:@"Zyl" action:nil keyEquivalent:@""];
    root.submenu = appMenu;
    [self installUtilities:appMenu];
    [appMenu addItemWithTitle:[self word:@"Close"] action:@selector(terminate:) keyEquivalent:@"q"];
    [self installEditMenu:menu];
    NSApp.mainMenu = menu;
    _window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1020, 520)
                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                              NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    _window.title = @"Zyl";
    _window.minSize = NSMakeSize(540, 300);
    _window.delegate = self;
    NSToolbar *tools = [[NSToolbar alloc] initWithIdentifier:@"Archive"];
    tools.delegate = self;
    tools.displayMode = NSToolbarDisplayModeIconAndLabel;
    _window.toolbar = tools;
    _window.toolbarStyle = NSWindowToolbarStyleExpanded;
    tools.visible = NO;
    _list = [ZylTable new];
    _list.leftText = [self word:@"DropExtract"];
    _list.rightText = [self word:@"DropPack"];
    _list.allowsMultipleSelection = YES;
    _list.menu = [_editMenu copy];
    [_list registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    NSApp.servicesProvider = self;
    NSRegisterServicesProvider(self, @"Zyl");
    NSUpdateDynamicServices();
    [_list setDraggingSourceOperationMask:NSDragOperationCopy forLocal:NO];
    _list.target = self;
    _list.doubleAction = @selector(saveEntry:);
    _list.dataSource = self;
    _list.delegate = self;
    _list.usesAlternatingRowBackgroundColors = NO;
    for (NSString *key in @[ @"Name", @"EntryType", @"Size" ]) {
        NSTableColumn *col = [[NSTableColumn alloc] initWithIdentifier:key];
        col.title = [self word:key];
        col.width = [key isEqual:@"Name"] ? 580 : 160;
        NSString *field = [key isEqual:@"Name"] ? @"Leaf" : key;
        col.sortDescriptorPrototype = [NSSortDescriptor
            sortDescriptorWithKey:field
                        ascending:YES
                         selector:[key isEqual:@"Size"] ? @selector(compare:)
                                                        : @selector(localizedStandardCompare:)];
        [_list addTableColumn:col];
    }
    _columnHeader = _list.headerView;
    _list.headerView = nil;
    NSScrollView *scroll = [NSScrollView new];
    scroll.hasVerticalScroller = YES;
    scroll.documentView = _list;
    _password = [ZylSecret new];
    _password.eye.toolTip=[self word:@"ShowPassword"];
    _password.placeholderString = [self word:@"OptionalPassword"];
    _status = [NSTextField labelWithString:[self word:@"Choose"]];
    _status.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _progress = [NSProgressIndicator new];
    _progress.minValue = 0;
    _progress.maxValue = 100;
    _cancel = [NSButton buttonWithTitle:[self word:@"Cancel"] target:self action:@selector(cancel:)];
    NSStackView *nav = [self navigation];
    NSStackView *footer = [NSStackView stackViewWithViews:@[ _password, _status, _progress, _encoding ]];
    [_window.contentView addSubview:_cancel];
    _cancel.translatesAutoresizingMaskIntoConstraints = NO;
    footer.spacing = 10;
    NSView *body = _window.contentView;

    _navigation = nav;
    nav.hidden = YES;
    for (NSView *view in @[ scroll, footer, nav ]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [body addSubview:view];
    }
    _homeUtilities = [self homeUtilities];
    [body addSubview:_homeUtilities];
    [_homeUtilities.bottomAnchor constraintEqualToAnchor:scroll.bottomAnchor constant:-6].active = YES;
    [_homeUtilities.leadingAnchor constraintEqualToAnchor:body.leadingAnchor constant:12].active = YES;
    NSView *welcome = [self welcomePanel];
    _list.welcomePanel = welcome;
    [body addSubview:welcome];
    [welcome.centerXAnchor constraintEqualToAnchor:scroll.centerXAnchor].active = YES;
    [welcome.centerYAnchor constraintEqualToAnchor:scroll.centerYAnchor].active = YES;
    [NSLayoutConstraint activateConstraints:@[
        [nav.topAnchor constraintEqualToAnchor:body.topAnchor constant:5],
        [nav.leadingAnchor constraintEqualToAnchor:body.leadingAnchor constant:8],
        [nav.trailingAnchor constraintEqualToAnchor:body.trailingAnchor constant:-8],
        [scroll.topAnchor constraintEqualToAnchor:nav.bottomAnchor constant:5],
        [scroll.leadingAnchor constraintEqualToAnchor:body.leadingAnchor],
        [scroll.trailingAnchor constraintEqualToAnchor:body.trailingAnchor],
        [scroll.bottomAnchor constraintEqualToAnchor:footer.topAnchor constant:-8],
        [footer.leadingAnchor constraintEqualToAnchor:body.leadingAnchor constant:12],
        [footer.trailingAnchor constraintLessThanOrEqualToAnchor:_cancel.leadingAnchor constant:-8],
        [_cancel.trailingAnchor constraintEqualToAnchor:body.trailingAnchor constant:-12],
        [_cancel.centerYAnchor constraintEqualToAnchor:footer.centerYAnchor],
        [footer.bottomAnchor constraintEqualToAnchor:body.bottomAnchor constant:-8],
        [_password.widthAnchor constraintEqualToConstant:165],
        [_progress.widthAnchor constraintEqualToConstant:110]
    ]];
    _progress.hidden = YES;
    _cancel.hidden = YES;
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [self performSelector:@selector(dailyUpdate) withObject:nil afterDelay:3];
    if (_earlyURLs.count) {
        [self handleFiles:_earlyURLs action:@"extract"];
        _earlyURLs = nil;
    }
}

#include "welcome.inc"

- (NSArray *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar {
    return @[
        @"Open", @"Create", @"ToolAdd", @"ToolDelete", NSToolbarSpaceItemIdentifier, @"Extract",
        @"TestArchive", @"ToolView", NSToolbarSpaceItemIdentifier, @"ToolSave",
        NSToolbarSpaceItemIdentifier, @"Properties", @"Settings", NSToolbarSpaceItemIdentifier,
        @"HelpGuide", @"About"
    ];
}

- (NSArray *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar {
    return [self toolbarAllowedItemIdentifiers:toolbar];
}

- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar
        itemForItemIdentifier:(NSString *)key
    willBeInsertedIntoToolbar:(BOOL)flag {
    NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:key];
    NSDictionary *shortLabels =
        @{@"Open" : @"ToolOpen", @"Create" : @"ToolCreate", @"TestArchive" : @"ToolTest"};
    item.label = [self word:shortLabels[key] ?: key];
    item.target = self;
    NSDictionary *icons = @{
        @"ToolSave" : @"square.and.arrow.down",
        @"ToolAdd" : @"plus.square",
        @"ToolDelete" : @"trash",
        @"Open" : @"folder",
        @"ToolView" : @"eye",
        @"Properties" : @"wrench",
        @"Settings" : @"gearshape",
        @"HelpGuide" : @"questionmark.circle",
        @"About" : @"info.circle",
        @"Create" : @"plus",
        @"Extract" : @"arrow.down.to.line",
        @"TestArchive" : @"checkmark.circle"
    };
    item.image = [NSImage imageWithSystemSymbolName:icons[key] accessibilityDescription:item.label];
    item.action = [key isEqual:@"ToolAdd"] || [key isEqual:@"ToolDelete"] ? @selector(toolbarEdit:)
                  : [key isEqual:@"ToolSave"]                             ? @selector(saveQueue:)
                  : [key isEqual:@"Open"]                                 ? @selector(open:)
                  : [key isEqual:@"Create"]                               ? @selector(create:)
                  : [key isEqual:@"TestArchive"]                          ? @selector(testArchive:)
                  : [key isEqual:@"Extract"]                              ? @selector(extract:)
                  : [key isEqual:@"ToolView"]                             ? @selector(saveEntry:)
                                                                          : @selector(toolbarUtility:);
    return item;
}

- (void)toolbarUtility:(NSToolbarItem *)sender {
    NSMenuItem *command = [NSMenuItem new];
    command.representedObject = sender.itemIdentifier;
    if (!_job.pid)
        [self utility:command];
}

- (BOOL)validateToolbarItem:(NSToolbarItem *)item {
    if ([@[ @"HelpGuide", @"About" ] containsObject:item.itemIdentifier])
        return !_job.pid;
    if ([item.itemIdentifier isEqual:@"Settings"])
        return !_job.pid && !_queue.count;
    if ([item.itemIdentifier isEqual:@"ToolView"])
        return !_job.pid && _archive && _list.numberOfSelectedRows == 1;
    if (!editablePath(_archive) && [@[ @"ToolAdd", @"ToolDelete", @"ToolSave" ] containsObject:item.itemIdentifier]) return NO;
    if ([item.itemIdentifier isEqual:@"ToolDelete"])
        return !_job.pid && _archive && _list.numberOfSelectedRows > 0;
    if ([item.itemIdentifier isEqual:@"ToolSave"])
        return !_job.pid && _queue.count;
    if ([item.itemIdentifier isEqual:@"Open"] && _queue.count)
        return NO;
    return !_job.pid && (_archive != nil || [@[ @"Open", @"Create" ] containsObject:item.itemIdentifier]);
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView {
    return _rows.count;
}

- (id)tableView:(NSTableView *)table objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSDictionary *entry = _rows[row];
    if ([column.identifier isEqual:@"Name"])
        return entry[@"Leaf"];
    if ([column.identifier isEqual:@"EntryType"])
        return entry[@"EntryType"];
    return [entry[@"Directory"] boolValue]
               ? @""
               : [NSByteCountFormatter stringFromByteCount:[entry[@"Size"] longLongValue]
                                                countStyle:NSByteCountFormatterCountStyleFile];
}

- (void)tableView:(NSTableView *)table
    willDisplayCell:(NSCell *)cell
     forTableColumn:(NSTableColumn *)column
                row:(NSInteger)row {
    if (![column.identifier isEqual:@"Name"])
        return;
    NSDictionary *entry = _rows[row];
    NSString *symbol = [entry[@"Directory"] boolValue] ? @"folder" : @"doc";
    NSTextAttachment *attachment = [NSTextAttachment new];
    attachment.image = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil];
    const ZylFormat *type = [entry[@"Directory"] boolValue] ? NULL : zylFormatForPath([entry[@"Leaf"] UTF8String]);
    if (type) attachment.image = [NSImage imageNamed:@(type->asset)];
    attachment.bounds = NSMakeRect(0, -2, 16, 16);
    NSMutableAttributedString *label =
        [[NSAttributedString attributedStringWithAttachment:attachment] mutableCopy];
    [label appendAttributedString:[[NSAttributedString alloc]
                                      initWithString:[@"  " stringByAppendingString:entry[@"Leaf"]]]];
    cell.attributedStringValue = label;
}

- (void)tableView:(NSTableView *)table sortDescriptorsDidChange:(NSArray *)previous {
    [self renderFolder];
}

- (void)open:(id)sender {
    if (_job.pid || _queue.count)
        return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedFileTypes = archiveExtensions();
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse answer) {
                    if (answer == NSModalResponseOK)
                        [self run:@"catalog" source:panel.URL.path target:nil];
                  }];
}

- (void)draftFormatChanged:(NSPopUpButton *)formats {
    NSGridView *grid=(NSGridView *)formats.superview;
    while (grid && ![grid isKindOfClass:NSGridView.class]) grid=(NSGridView *)grid.superview;
    ZylSecret *secret=(ZylSecret *)[grid cellAtColumnIndex:1 rowIndex:2].contentView;
    NSString *ext=formats.titleOfSelectedItem;
    secret.enabled=[@[@"zip",@"7z"] containsObject:ext];
    if (!secret.enabled) secret.stringValue=@"";
    [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:1].contentView setEnabled:![@[@"tar",@"iso",@"dmg"] containsObject:ext]];
    const ZylFormat *format=zylFormatForPath([[@"draft." stringByAppendingString:ext] UTF8String]);
    if (format) {
        NSImage *icon=[[NSImage alloc] initWithContentsOfURL:[NSBundle.mainBundle URLForResource:@(format->asset) withExtension:@"png"]];
        if (icon) _draftOptions.icon=icon;
    }
}

- (void)create:(id)sender {
    if (_job.pid)
        return;
    ZylDraftTable *table=[ZylDraftTable new];
    table.files=[NSMutableArray array];
    table.dataSource=table;
    table.delegate=table;
    NSTableColumn *col=[[NSTableColumn alloc] initWithIdentifier:@"Name"];
    col.title=[self word:@"Name"];
    col.width=440;
    [table addTableColumn:col];
    [table registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,0,460,220)];
    scroll.hasVerticalScroller=YES;
    scroll.documentView=table;
    NSAlert *draft=[NSAlert new];
    draft.messageText=[self word:@"NewArchive"];
    draft.informativeText=[self word:@"DraftHint"];
    draft.accessoryView=scroll;
    table.saveButton=[draft addButtonWithTitle:[self word:@"ToolSave"]];
    table.saveButton.enabled=NO;
    [draft addButtonWithTitle:[self word:@"AddFiles"]];
    [draft addButtonWithTitle:[self word:@"ToolDelete"]];
    [draft addButtonWithTitle:[self word:@"Cancel"]];
    for (;;) {
        NSModalResponse result=draft.runModal;
        if (result==NSAlertFirstButtonReturn && table.files.count) break;
        if (result==NSAlertSecondButtonReturn) {
            NSOpenPanel *input=[NSOpenPanel openPanel];
            input.canChooseDirectories=YES;
            input.canChooseFiles=YES;
            input.allowsMultipleSelection=YES;
            if (input.runModal==NSModalResponseOK) [table addURLs:input.URLs];
        } else if (result==NSAlertThirdButtonReturn) {
            if (table.selectedRow>=0) [table.files removeObjectAtIndex:table.selectedRow];
            [table addURLs:@[]];
        } else return;
    }
    NSArray<NSURL *> *files=[table.files copy];
    NSString *source = files.count == 1
                           ? files.firstObject.path
                           : files.firstObject.URLByDeletingLastPathComponent.path;
    BOOL directory = NO;
    [NSFileManager.defaultManager fileExistsAtPath:source isDirectory:&directory];
    NSPopUpButton *formats = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,240,28) pullsDown:NO];
    for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
        const ZylFormat *type = &zylFormats[i];
        if (!strcmp(type->role,"alias") || !strcmp(type->role,"view") ||
            (!strcmp(type->role,"single") && (files.count != 1 || directory))) continue;
        [formats addItemWithTitle:@(type->ext)];
    }
    [formats selectItemWithTitle:@(getenv("ZYL_FORMAT"))];
    NSAlert *options = [NSAlert new];
    options.messageText = [self word:@"Format"];
    NSPopUpButton *levels=[NSPopUpButton new];
    [levels addItemsWithTitles:@[@"1",@"5",@"9"]];
    [levels selectItemWithTitle:@(getenv("ZYL_LEVEL"))];
    ZylSecret *secret=[ZylSecret new];
    secret.eye.toolTip=[self word:@"ShowPassword"];
    NSGridView *grid=[NSGridView gridViewWithViews:@[
        @[[NSTextField labelWithString:[self word:@"Format"]],formats],
        @[[NSTextField labelWithString:[self word:@"Level"]],levels],
        @[[NSTextField labelWithString:[self word:@"OptionalPassword"]],secret]]];
    grid.rowSpacing=8;
    [grid setFrameSize:grid.fittingSize];
    options.accessoryView=grid;
    _draftOptions=options;
    formats.target=self;
    formats.action=@selector(draftFormatChanged:);
    [self draftFormatChanged:formats];
    [options addButtonWithTitle:[self word:@"Create"]];
    [options addButtonWithTitle:[self word:@"Cancel"]];
    if (options.runModal != NSAlertFirstButtonReturn) return;
    NSSavePanel *output = [NSSavePanel savePanel];
    output.nameFieldStringValue =
        [source.lastPathComponent stringByAppendingPathExtension:formats.titleOfSelectedItem];
    output.directoryURL = files.firstObject.URLByDeletingLastPathComponent;
    [output beginSheetModalForWindow:self->_window
                   completionHandler:^(NSModalResponse choice) {
                     if (choice == NSModalResponseOK)
                         {
                             NSString *previous=@(getenv("ZYL_LEVEL"));
                             NSString *password=self->_password.stringValue;
                             setenv("ZYL_LEVEL",levels.titleOfSelectedItem.UTF8String,1);
                             self->_password.stringValue=secret.stringValue;
                             [self packFiles:files target:output.URL.path];
                             self->_password.stringValue=password;
                             setenv("ZYL_LEVEL",previous.UTF8String,1);
                         }
                   }];
}

- (void)extract:(id)sender {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse choice) {
                    if (choice == NSModalResponseOK)
                        [self run:@"extract"
                            source:self->_archive
                            target:[panel.URL.path
                                       stringByAppendingPathComponent:self->_archive.lastPathComponent
                                                                          .stringByDeletingPathExtension]];
                  }];
}

- (void)showError:(NSString *)detail {
    NSAlert *alert = [NSAlert new];
    alert.messageText = [self word:@"Error"];
    alert.informativeText = detail ?: @"";
    [alert beginSheetModalForWindow:_window completionHandler:nil];
}

- (void)testArchive:(id)sender {
    if (_archive)
        [self run:@"test" source:_archive target:nil];
}

- (void)saveEntry:(id)sender {
    NSInteger row = sender == _list ? _list.clickedRow : _list.selectedRow;
    if (!_job.pid && row >= 0 && [_rows[row][@"Directory"] boolValue]) {
        [self openFolder:_rows[row][@"Name"]];
        return;
    }
    if (_job.pid || row < 0)
        return;
    NSString *member = _rows[row][@"Name"];
    _editing = zyl_working_copy(&_copies, _archive.fileSystemRepresentation, member.UTF8String);
    if (!_editing) {
        [self showError:@(strerror(errno))];
        return;
    }
    if (!access(_editing->path, F_OK)) {
        [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@(_editing->path)]];
        return;
    }
    [self run:@"save-entry" source:_archive target:@(_editing->path) member:member];
}

- (void)run:(NSString *)mode source:(NSString *)source target:(NSString *)target {
    [self run:mode source:source target:target member:nil];
}

- (void)run:(NSString *)mode source:(NSString *)source target:(NSString *)target member:(NSString *)member {
    if (_job.pid)
        return;
    NSString *core = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent
        stringByAppendingPathComponent:@"zyl"];
    int error = zyl_start(&_job, core.fileSystemRepresentation, mode.UTF8String,
                          source.fileSystemRepresentation, target ? target.fileSystemRepresentation : NULL,
                          member ? member.UTF8String : NULL, _password.stringValue.UTF8String);
    if (error) {
        [self showError:[NSString stringWithUTF8String:strerror(error)]];
        return;
    }
    _lastTarget = [target copy];
    _lastMember = [member copy];
    _pending = [source copy];
    _mode = mode;
    _cancelled = NO;
    _password.enabled = NO;
    _cancel.hidden = NO;
    _progress.hidden = NO;
    _progress.indeterminate = YES;
    [_progress startAnimation:nil];
    _status.stringValue = [self word:@"Busy"];
    [_window.toolbar validateVisibleItems];
    [NSTimer scheduledTimerWithTimeInterval:0.08
                                     target:self
                                   selector:@selector(tick:)
                                   userInfo:nil
                                    repeats:YES];
}

- (void)tick:(NSTimer *)timer {
    BOOL catalog = [_mode isEqual:@"catalog"];
    int done = zyl_poll(&_job, !catalog);
    if (_quick) {
        _quickBar.indeterminate = _job.percent < 0;
        if (_job.percent < 0)
            [_quickBar startAnimation:nil];
        else
            {
                _quickBar.doubleValue = _job.percent;
                _quickValue.stringValue=[NSString stringWithFormat:@"%d %%",_job.percent];
            }
    }
    if (_job.conflict[0])
        [self askConflict];
    if (_job.percent >= 0) {
        _progress.indeterminate = NO;
        _progress.doubleValue = _job.percent;
        char text[96];
        zyl_progress_text(&_job, text, sizeof(text));
        _status.stringValue = @(text);
    }
    if (!done)
        return;
    [timer invalidate];
    NSString *error = nil;
    if (_job.status != 0) {
        char *detail = zyl_text(_job.errors, 65536);
        error = detail ? [NSString stringWithUTF8String:detail] : nil;
        if (!error.length)
            error =
                [NSString stringWithFormat:@"%@ — %@ (%d)", _pending.lastPathComponent, _mode, _job.status];
        free(detail);
    } else if (catalog && !_cancelled) {
        char *raw = zyl_text(_job.output, SIZE_MAX - 1);
        NSArray *entries = raw ? [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:raw
                                                                                        length:strlen(raw)]
                                                                 options:0
                                                                   error:nil]
                               : nil;
        free(raw);
        if ([entries isKindOfClass:NSArray.class]) {
            if (![_archive isEqual:_pending])
                _folder = @"";
            _catalog = entries;
            _list.documentOpen = YES;
            _list.headerView = _columnHeader;
            _homeUtilities.hidden = YES;
            _navigation.hidden = NO;
            _window.toolbar.visible = YES;
            _archive = _pending;
            stat(_archive.fileSystemRepresentation, &_stamp);
            _window.title = _archive.lastPathComponent;
            [self renderFolder];
            [self updateEncoding];
            [_list reloadData];
        } else
            error = [self word:@"Error"];
    }
    if ([_mode isEqual:@"save-entry"] && !error && !_cancelled && _editing) {
        zyl_record_copy(_editing);
        [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@(_editing->path)]];
    }
    BOOL checked = [_mode isEqual:@"update-info"], downloaded = [_mode isEqual:@"update-download"];
    NSString *releaseInfo = nil;
    if (checked && !error) {
        char *text = zyl_text(_job.output, 512);
        if (text) {
            releaseInfo = @(text);
            free(text);
        }
    }
    zyl_dispose(&_job);
    if (!error || _cancelled)
        zyl_clear(&_selection);
    [_progress stopAnimation:nil];
    _progress.hidden = YES;
    _cancel.hidden = YES;
    _password.enabled = YES;
    _status.stringValue = (_cancelled || error) ? @"" : [self word:@"Done"];
    [_window.toolbar validateVisibleItems];
    if (catalog && !error)
        [self updateStatus];
    if ([_mode isEqual:@"batch"]) {
        if (!error) {
            for (ZylCopy *c = _copies; c; c = c->next)
                for (size_t i = 0; i < _queue.count; i++)
                    if (!strcmp(c->path, _queue.edits[i].target))
                        zyl_record_copy(c);
            zyl_clear(&_queue);
            if (_closeAfterSave)
                _closing = YES;
            else
                [self run:@"catalog" source:_archive target:nil];
        }
        _closeAfterSave = NO;
        [self refreshQueue];
    }
    if (!_closing && !_cancelled && [_mode isEqual:@"extract"] &&
        [error hasPrefix:@"ZYL_DESTINATION_DENIED "]) {
        [self chooseExtractionDestination:_pending
                                   reason:[error substringFromIndex:[@"ZYL_DESTINATION_DENIED " length]]];
        return;
    }
    if (!_closing && checked && _earlyURLs.count) {
        NSArray *files = [_earlyURLs copy];
        _earlyURLs = nil;
        NSString *action = _deferredService ?: @"extract";
        _deferredService = nil;
        [self handleFiles:files action:action];
        return;
    }
    if (_cancelled || error)
        [_shellArchives removeAllObjects];
    else if ([_mode isEqual:@"extract"] && !_closing)
        [self nextArchive];
    zyl_clear(&_packFiles);
    if ([_mode isEqual:@"export"] && _promises.count) {
        [self finishPromise:(error || _cancelled) ? [NSError errorWithDomain:NSCocoaErrorDomain
                                                                        code:NSUserCancelledError
                                                                    userInfo:nil]
                                                  : nil];
    }
    if (_closing || (_quick && !_job.pid && (!error || _cancelled))) {
        [NSApp terminate:nil];
        return;
    }
    if (!error && !_cancelled && checked)
        [self updateInfo:releaseInfo];
    if (!error && !_cancelled && downloaded)
        [self installUpdate];
    if (error && !_cancelled && !(checked && _silentUpdate)) {
        NSString *lower = error.lowercaseString;
        if ([lower containsString:@"password"] || [lower containsString:@"encrypted"] ||
            [lower containsString:@"checksum"]) {
            NSAlert *a = [NSAlert new];
            a.messageText = [self word:@"PasswordHint"];
            ZylSecret *field=[[ZylSecret alloc] initWithFrame:NSMakeRect(0,0,300,26)];
            field.eye.toolTip=[self word:@"ShowPassword"];
            a.accessoryView = field;
            [a addButtonWithTitle:@"OK"];
            [a addButtonWithTitle:[self word:@"Cancel"]];
            [a beginSheetModalForWindow:_window
                      completionHandler:^(NSModalResponse choice) {
                        if (choice == NSAlertFirstButtonReturn) {
                            self->_password.stringValue = field.stringValue;
                            [self run:self->_mode
                                source:self->_pending
                                target:self->_lastTarget
                                member:self->_lastMember];
                        }
                      }];
        } else
            [self showError:error];
    }
}

- (void)cancel:(id)sender {
    _cancelled = YES;
    zyl_cancel(&_job);
}

- (BOOL)windowShouldClose:(NSWindow *)sender {
    if (![self confirmQueueClose])
        return NO;
    if (!_job.pid)
        return YES;
    _closing = YES;
    [self cancel:nil];
    return NO;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    if (![self confirmQueueClose])
        return NSTerminateCancel;
    if (!_job.pid)
        return NSTerminateNow;
    _closing = YES;
    [self cancel:nil];
    return NSTerminateCancel;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
    return YES;
}

- (void)application:(NSApplication *)app openFiles:(NSArray<NSString *> *)paths {
    NSMutableArray *urls = [NSMutableArray array];
    for (NSString *path in paths)
        [urls addObject:[NSURL fileURLWithPath:path]];
    if (!_window || (_job.pid && _silentUpdate && !_deferredService && [_mode isEqual:@"update-info"])) {
        if (_job.pid)
            [self cancel:nil];
        if (!_earlyURLs)
            _earlyURLs = [NSMutableArray array];
        [_earlyURLs addObjectsFromArray:urls];
    } else if (_job.pid || _queue.count) {
        [app replyToOpenOrPrint:NSApplicationDelegateReplyFailure];
        return;
    } else
        [self handleFiles:urls action:@"extract"];
    [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path {
    if ((_job.pid && !(_silentUpdate && [_mode isEqual:@"update-info"])) || _queue.count)
        return NO;
    [self application:app openFiles:@[ path ]];
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)note {
    [self dailyUpdate];
    zyl_free_copies(&_copies);
    zyl_clear(&_queue);
    zyl_clear(&_selection);
}

#include "batch.inc"
#include "export.inc"
#include "extraction.inc"
#include "navigation.inc"
#include "quick.inc"
#include "settings.inc"
#include "shell.inc"
#include "update.inc"
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) Viewer *viewer = [Viewer new];
        app.delegate = viewer;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        (void)viewer;
    }
    return 0;
}
