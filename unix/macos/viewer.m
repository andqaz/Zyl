// Интерфейс архиватора на AppKit. Панели Finder и системная панель инструментов
// используют оформление текущей macOS. Кодек работает в отдельном процессе.
#import "../editor.h"
#import "../preferences.h"
#import "../queue.h"
#import "../task.h"
#import <Cocoa/Cocoa.h>
#import <Quartz/Quartz.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "../update_session.h"
#include "localization.inc"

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

// Нумерованные части ZIP и 7z открываются через общий каталог томов ядра.
static BOOL isArchiveFile(NSString *name) {
    if (zylFormatForPath(name.UTF8String)) return YES;
    NSString *ext = name.pathExtension;
    if (ext.length < 3 || ext.length > 9 || ext.integerValue < 1) return NO;
    NSString *number = [NSString stringWithFormat:@"%03ld", (long)ext.integerValue];
    return [number isEqual:ext] &&
        [@[@"zip", @"7z"] containsObject:name.stringByDeletingPathExtension.pathExtension.lowercaseString];
}

#include "search.inc"
#include "text_preview.inc"
#include "comparison.inc"
#include "operation.inc"
#include "operation_card.inc"
#include "operation_panel.inc"
#include "password.inc"
#include "draft.inc"
#include "selection_icon.inc"
#include "drop.inc"
#include "places.inc"
#include "about_link.inc"
@interface Viewer : NSObject <NSApplicationDelegate, NSWindowDelegate, NSTableViewDataSource,
                              NSTableViewDelegate, NSToolbarDelegate>
@end

@implementation Viewer {
    NSWindow *_window;
    __weak ZylComparison *_comparison;
    __weak NSAlert *_draftOptions, *_passwordDialog;
    NSWindow *_preferencesWindow;
    NSPanel *_aboutPanel;
    NSSplitViewController *_split;
    NSSplitViewItem *_inspector;
    NSSegmentedControl *_detailMode;
    NSStackView *_detailStack;
    NSView *_previewHost;
    NSView *_preview;
    NSString *_previewTarget;
    NSMutableArray<NSArray *> *_history;
    NSInteger _position, _historyTarget;
    NSButton *_back, *_forward;
    NSDateFormatter *_dateFormat;
    BOOL _layoutReady;
    ZylPlaces *_places;
    NSURL *_directory;
    NSImageView *_badge;
    NSTextField *_detailName, *_detailInfo, *_location;
    NSButton *_reveal;
    NSOperationQueue *_browserQueue;
    NSBlockOperation *_scan;
    ZylTable *_list;
    NSString *_operationPassword;
    NSDictionary<NSString *, NSString *> *_packSettings;
    NSTextField *_status;
    NSProgressIndicator *_progress;
    NSButton *_cancel, *_batchToggle;
    BOOL _scheduledSave;
    NSDictionary *_words;
    NSArray<NSDictionary *> *_rows;
    NSString *_archive, *_pending, *_mode, *_lastTarget, *_lastMember;
    ZylTask _job;
    struct stat _stamp;
    struct stat _watchedStamp;
    NSString *_watchedPath;
    dispatch_source_t _archiveWatch;
    ZylQueue _queue, _selection, _packFiles;
    NSMutableArray<ZylOperation *> *_active, *_completed;
    NSHashTable<ZylOperationCard *> *_cards;
    ZylOperation *_documentOperation;
    ZylOperationPanel *_panel;
    NSPopover *_operationsPopover;
    NSButton *_operationsButton;
    NSTimer *_operationsTimer;
    BOOL _operationsRefreshPending;
    NSMutableArray *_promises;
    NSURL *_promiseDir;
    ZylCopy *_copies, *_editing;
    NSMenu *_editMenu;
    NSArray<NSString *> *_clipboardMembers;
    NSString *_clipboardArchive;
    NSInteger _clipboardRevision;
    BOOL _clipboardMove;
    NSMutableArray<NSURL *> *_earlyURLs;
    NSArray *_catalog;
    NSString *_folder, *_returnFolder;
    NSMutableDictionary<NSString *, NSDictionary *> *_nested;
    NSSearchField *_search;
    BOOL _wholeArchive;
    NSString *_locateMember;
    NSBlockOperation *_filter;
    NSTextField *_pathLabel;
    NSPathControl *_diskPath;
    NSPopUpButton *_encoding;
    NSString *_language;
    NSTask *_updateWorker;
    NSTimer *_updateMonitor;
    __weak NSTextField *_updateLabel;
    BOOL _closeAfterSave;
    BOOL _closing, _cancelled, _quick, _launchReady;
}

- (NSString *)word:(NSString *)key {
    return _words[key] ?: key;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    NSBundle *bundle = NSBundle.mainBundle;
    NSURL *cache = [NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *updateDir = [cache URLByAppendingPathComponent:@"zyl-updates"];
    if ([NSFileManager.defaultManager createDirectoryAtURL:updateDir withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions:@0700} error:nil])
        begin_update_session(updateDir.path.fileSystemRepresentation);
    [self loadPreferences];
    _language = ZylLanguage(getenv("ZYL_LANGUAGE"), NSLocale.preferredLanguages);
    _words = ZylDictionary(bundle, _language);
    [self loadOperations];
    // Для службы Finder событие с файлами приходит после запуска. Окно
    // браузера и обход стартовой папки ей не требуются.
    NSNumber *normalLaunch = note.userInfo[NSApplicationLaunchIsDefaultLaunchKey];
    _quick = _earlyURLs.count ? ![NSUserDefaults.standardUserDefaults boolForKey:@"OpenInstead"]
                              : (normalLaunch && !normalLaunch.boolValue);
    _launchReady = YES;
    NSApp.servicesProvider = self;
    NSRegisterServicesProvider(self, @"Zyl");
    if (_quick) {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    } else {
        [self prepareWorkspace];
        if (!_earlyURLs.count) [self browseDirectory:[self initialDirectory]];
        [_window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }
    if (_earlyURLs.count) {
        [self handleFiles:_earlyURLs action:_quick ? @"extract" : @"view"];
        _earlyURLs = nil;
    }
}

// При открытии архива из Finder достаточно очереди задач и её панели.
// Загружаем файловый менеджер только по запросу на просмотр.
- (void)prepareWorkspace {
    if (_window) return;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [self installMainMenu];
    _window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1020, 520)
                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                              NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskFullSizeContentView
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    // Делегат сохраняет размеры при завершении, в том числе после закрытия окна.
    _window.releasedWhenClosed = NO;
    _window.title = @"Zyl";
    _window.minSize = NSMakeSize(720, 420);
    _window.delegate = self;
    NSToolbar *tools = [[NSToolbar alloc] initWithIdentifier:@"Archive"];
    tools.delegate = self;
    tools.displayMode = NSToolbarDisplayModeIconOnly;
    _window.toolbar = tools;
    _window.toolbarStyle = NSWindowToolbarStyleUnified;
    tools.allowsUserCustomization = YES;
    tools.autosavesConfiguration = YES;
    _nested = [NSMutableDictionary dictionary];
    _history = [NSMutableArray array];
    _position = _historyTarget = -1;
    NSView *body = [self buildWorkspace];
    _dateFormat = [NSDateFormatter new];
    _dateFormat.locale = [NSLocale localeWithLocaleIdentifier:_language];
    _dateFormat.dateFormat = @"dd.MM.yyyy";
    _browserQueue = [NSOperationQueue new];
    _browserQueue.maxConcurrentOperationCount = 2;
    _list = [ZylTable new];
    __weak Viewer *owner = self;
    _list.previewSelection = ^{ [owner togglePreview:nil]; };
    _list.fileCommand = ^BOOL(NSString *action, BOOL perform) {
        return [owner archiveCommand:action perform:perform];
    };
    _list.leftText = [self word:@"DropExtract"];
    _list.rightText = [self word:@"DropPack"];
    _list.allowsMultipleSelection = YES;
    _list.menu = [self diskMenu];
    [_list registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    [_list setDraggingSourceOperationMask:NSDragOperationCopy forLocal:NO];
    _list.target = self;
    _list.doubleAction = @selector(saveEntry:);
    _list.dataSource = self;
    _list.delegate = self;
    _list.usesAlternatingRowBackgroundColors = NO;
    for (NSString *key in @[ @"Name", @"Modified", @"EntryType", @"Size" ]) {
        NSTableColumn *col = [[NSTableColumn alloc] initWithIdentifier:key];
        col.title = [self word:key];
        col.headerToolTip = [self word:@"HintSort"];
        col.width = [key isEqual:@"Name"] ? 320 : [key isEqual:@"Size"] ? 90 : 123;
        col.minWidth = [key isEqual:@"Name"] ? 140 : 72;
        col.resizingMask = NSTableColumnUserResizingMask | ([key isEqual:@"Name"] ? NSTableColumnAutoresizingMask : 0);
        NSString *field = [key isEqual:@"Name"] ? @"Leaf" : key;
        col.sortDescriptorPrototype = [NSSortDescriptor
            sortDescriptorWithKey:field
                        ascending:YES
                         selector:([key isEqual:@"Size"] || [key isEqual:@"Modified"]) ? @selector(compare:)
                                                        : @selector(localizedStandardCompare:)];
        [_list addTableColumn:col];
    }
    _list.rowHeight = 28;
    _list.style = NSTableViewStyleInset;
    _list.columnAutoresizingStyle = NSTableViewFirstColumnOnlyAutoresizingStyle;
    _list.autoresizingMask = NSViewWidthSizable;
    NSScrollView *scroll = [NSScrollView new];
    scroll.hasVerticalScroller = YES;
    scroll.hasHorizontalScroller = NO;
    scroll.documentView = _list;
    _status = [NSTextField labelWithString:[self word:@"Choose"]];
    _status.font = [NSFont preferredFontForTextStyle:NSFontTextStyleCaption1 options:@{}];
    _status.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _progress = [NSProgressIndicator new];
    _progress.minValue = 0;
    _progress.maxValue = 100;
    _cancel = [NSButton buttonWithTitle:[self word:@"Cancel"] target:self action:@selector(cancel:)];
    NSStackView *nav = [self navigation];
    NSStackView *footer = [NSStackView stackViewWithViews:@[ _status, _progress, _batchToggle, _encoding, _cancel ]];
    footer.spacing = 10;
    _batchToggle.hidden = YES;
    [_status setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    for (NSView *view in @[ scroll, footer, nav ]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [body addSubview:view];
    }
    [NSLayoutConstraint activateConstraints:@[
        [nav.topAnchor constraintEqualToAnchor:body.safeAreaLayoutGuide.topAnchor constant:8],
        [nav.leadingAnchor constraintEqualToAnchor:body.leadingAnchor constant:8],
        [nav.trailingAnchor constraintEqualToAnchor:body.trailingAnchor constant:-8],
        [scroll.topAnchor constraintEqualToAnchor:nav.bottomAnchor constant:5],
        [scroll.leadingAnchor constraintEqualToAnchor:body.leadingAnchor],
        [scroll.trailingAnchor constraintEqualToAnchor:body.trailingAnchor],
        [scroll.bottomAnchor constraintEqualToAnchor:footer.topAnchor constant:-8],
        [footer.leadingAnchor constraintEqualToAnchor:body.leadingAnchor constant:12],
        [footer.trailingAnchor constraintLessThanOrEqualToAnchor:body.trailingAnchor constant:-12],
        [footer.bottomAnchor constraintEqualToAnchor:body.bottomAnchor constant:-8],
        [_progress.widthAnchor constraintEqualToConstant:110]
    ]];
    _progress.hidden = YES;
    _cancel.hidden = YES;
    [_window center];
    [self restorePanelWidths];
    [_list sizeToFit];
    [self performSelector:@selector(dailyUpdate) withObject:nil afterDelay:3];
}

#include "nested.inc"
#include "archive_watch.inc"
#include "archive_tools.inc"
#include "file_tools.inc"
#include "operation_views.inc"
#include "operation_prompts.inc"
#include "operation_jobs.inc"
#include "panel_layout.inc"
#include "main_menu.inc"
#include "history.inc"
#include "preview.inc"
#include "workspace.inc"
#include "browser.inc"

- (NSArray *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar {
    return @[
        NSToolbarToggleSidebarItemIdentifier, NSToolbarSidebarTrackingSeparatorItemIdentifier,
        NSToolbarFlexibleSpaceItemIdentifier, @"Inspector", @"Open", @"Create", @"ToolAdd", @"ToolDelete", NSToolbarSpaceItemIdentifier, @"Extract",
        @"TestArchive", @"ToolView", @"CopyPath", NSToolbarSpaceItemIdentifier, @"ToolSave",
        NSToolbarSpaceItemIdentifier, @"Properties"
    ];
}

- (NSArray *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar {
    return @[NSToolbarToggleSidebarItemIdentifier, NSToolbarSidebarTrackingSeparatorItemIdentifier,
             @"Open", @"Create", NSToolbarSpaceItemIdentifier, @"ToolAdd", @"ToolDelete", @"ToolSave",
             NSToolbarFlexibleSpaceItemIdentifier, @"Extract", @"ToolView", @"CopyPath", @"TestArchive", @"Inspector"];

}

- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar
        itemForItemIdentifier:(NSString *)key
    willBeInsertedIntoToolbar:(BOOL)flag {
    NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:key];
    if ([key isEqual:@"Inspector"]) {
        item.label = [self word:@"Properties"];
        item.toolTip = [self word:@"HintInspector"];
        item.target = self;
        item.action = @selector(toggleDetails:);
        item.image = [NSImage imageWithSystemSymbolName:@"sidebar.right" accessibilityDescription:item.label];
        return item;
    }
    NSDictionary *shortLabels =
        @{@"Open" : @"ToolOpen", @"Create" : @"ToolCreate", @"TestArchive" : @"ToolTest"};
    item.label = [self word:shortLabels[key] ?: key];
    item.toolTip = [key isEqual:@"ToolDelete"] || [key isEqual:@"CopyPath"] || [key isEqual:@"Properties"]
        ? item.label : [self word:[@"Hint" stringByAppendingString:key]];
    item.target = self;
    NSDictionary *icons = @{
        @"ToolSave" : @"square.and.arrow.down",
        @"ToolAdd" : @"plus.square",
        @"ToolDelete" : @"trash",
        @"Open" : @"folder",
        @"ToolView" : @"eye",
        @"CopyPath" : @"doc.on.doc",
        @"Properties" : @"wrench",
        @"Create" : @"plus",
        @"Extract" : @"arrow.down.to.line",
        @"TestArchive" : @"checkmark.circle"
    };
    if (!icons[key]) return nil;
    item.image = [NSImage imageWithSystemSymbolName:icons[key] accessibilityDescription:item.label];
    item.action = [key isEqual:@"ToolAdd"] || [key isEqual:@"ToolDelete"] ? @selector(toolbarEdit:)
                  : [key isEqual:@"ToolSave"]                             ? @selector(saveQueue:)
                  : [key isEqual:@"Open"]                                 ? @selector(open:)
                  : [key isEqual:@"Create"]                               ? @selector(create:)
                  : [key isEqual:@"TestArchive"]                          ? @selector(testArchive:)
                  : [key isEqual:@"Extract"]                              ? @selector(extract:)
                  : [key isEqual:@"ToolView"]                             ? @selector(togglePreview:)
                  : [key isEqual:@"CopyPath"]                             ? @selector(copyPath:)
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
    if ([item.itemIdentifier isEqual:@"Extract"] || [item.itemIdentifier isEqual:@"TestArchive"])
        return [self canRunArchiveCommand];
    if ([item.itemIdentifier isEqual:@"Inspector"]) return YES;
    if ([item.itemIdentifier isEqual:@"CopyPath"]) return _directory != nil;
    if ([item.itemIdentifier isEqual:@"ToolView"])
        return !_job.pid && _list.numberOfSelectedRows == 1 && ![_rows[_list.selectedRow][@"Directory"] boolValue];
    if (![self canEditArchive] && [@[ @"ToolAdd", @"ToolDelete", @"ToolSave" ] containsObject:item.itemIdentifier]) return NO;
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
        return entry[@"Display"] ?: entry[@"Leaf"];
    if ([column.identifier isEqual:@"Modified"]) {
        NSDate *date = entry[@"Modified"];
        return date && ![date isEqual:NSDate.distantPast] ? [_dateFormat stringFromDate:date] : @"—";
    }
    if ([column.identifier isEqual:@"EntryType"])
        return entry[@"EntryType"];
    return [entry[@"Directory"] boolValue]
               ? @""
               : [NSByteCountFormatter stringFromByteCount:[entry[@"Size"] longLongValue]
                                                countStyle:NSByteCountFormatterCountStyleFile];
}

// Центрируем значок и текст независимо от базовой линии шрифта.
- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    BOOL nameColumn = [column.identifier isEqual:@"Name"];
    NSTableCellView *cell = [table makeViewWithIdentifier:column.identifier owner:self];
    if (!cell) {
        cell = [NSTableCellView new];
        cell.identifier = column.identifier;
        NSTextField *label = [NSTextField labelWithString:@""];
        label.translatesAutoresizingMaskIntoConstraints = NO;
        label.lineBreakMode = NSLineBreakByTruncatingTail;
        [label setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow
                                       forOrientation:NSLayoutConstraintOrientationHorizontal];
        [cell addSubview:label];
        cell.textField = label;
        if (nameColumn) {
            ZylSelectionIcon *icon = [[ZylSelectionIcon alloc] initWithFrame:NSZeroRect];
            icon.translatesAutoresizingMaskIntoConstraints = NO;
            [cell addSubview:icon];
            cell.imageView = icon.icon;
            [NSLayoutConstraint activateConstraints:@[
                [icon.widthAnchor constraintEqualToConstant:20],
                [icon.heightAnchor constraintEqualToConstant:20],
                [icon.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor],
                [icon.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor],
                [label.leadingAnchor constraintEqualToAnchor:icon.trailingAnchor constant:5]
            ]];
        } else {
            [label.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor constant:2].active = YES;
        }
        [label.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor].active = YES;
        [label.trailingAnchor constraintEqualToAnchor:cell.trailingAnchor].active = YES;
    }
    cell.textField.stringValue = [self tableView:table objectValueForTableColumn:column row:row];
    if (nameColumn) {
        cell.imageView.image = [self iconForEntry:_rows[row]];
        ZylSelectionIcon *icon = (ZylSelectionIcon *)cell.imageView.superview;
        [icon configureForTable:_archive ? nil : table row:row name:_rows[row][@"Leaf"]];
        cell.textField.lineBreakMode = NSLineBreakByTruncatingMiddle;
        cell.toolTip = _rows[row][@"Name"];
    }
    return cell;
}

- (void)tableView:(NSTableView *)table sortDescriptorsDidChange:(NSArray *)previous {
    [self renderFolder];
}

- (void)open:(id)sender {
    if (_job.pid || _queue.count)
        return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    // Реальный тип архива определяет ядро, включая файлы без расширения.
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse answer) {
                    if (answer == NSModalResponseOK)
                        [self run:@"catalog" source:panel.URL.path target:nil];
                  }];
}

#include "create.inc"

- (void)extract:(id)sender {
    if (![self canRunArchiveCommand]) return;
    if (_archive && _list.numberOfSelectedRows) { [self extractSelection]; return; }
    [self extractAll:sender];
}

// Явное извлечение всего архива не сбрасывает выделение в таблице.
- (void)extractAll:(id)sender {
    if (![self canRunArchiveCommand]) return;
    NSArray<NSString *> *sources = [self archiveInputs];
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.directoryURL = _directory;
    [panel beginSheetModalForWindow:_window
                  completionHandler:^(NSModalResponse choice) {
                    if (choice == NSModalResponseOK) [self extractArchives:sources into:panel.URL];
                  }];
}

- (void)showError:(NSString *)detail {
    NSAlert *alert = [NSAlert new];
    alert.messageText = [self word:@"Error"];
    alert.informativeText = detail ?: @"";
    if (_quick) {
        [NSApp activateIgnoringOtherApps:YES];
        [alert runModal];
    } else [alert beginSheetModalForWindow:_window completionHandler:nil];
}

- (void)testArchive:(id)sender {
    if (![self canRunArchiveCommand]) return;
    for (NSString *path in [self archiveInputs])
        [self run:@"test" source:path target:nil];
}

- (void)saveEntry:(id)sender {
    NSInteger row = sender == _list ? _list.clickedRow : _list.selectedRow;
    if (!_archive && !_job.pid && row >= 0 && row < _rows.count) {
        [self openDiskEntry:_rows[row]];
        return;
    }
    if (!_job.pid && row >= 0 && row < _rows.count && [_rows[row][@"Directory"] boolValue]) {
        [self openFolder:_rows[row][@"Name"]];
        return;
    }
    if (!_archive || _job.pid || row < 0 || row >= _rows.count) return;
    if (zylFormatForPath([_rows[row][@"Leaf"] UTF8String])) {
        [self openNested:_rows[row]];
        return;
    }
    if (_archive && _nested[_archive]) {
        [self togglePreview:nil];
        return;
    }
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
    if ([@[@"pack", @"pack-list", @"extract", @"selection", @"test", @"hash", @"repair", @"manifest", @"audit", @"compare", @"sync", @"convert"] containsObject:mode]) {
        [self submitOperation:mode source:source target:target member:member];
        return;
    }
    if (_job.pid)
        return;
    if (![mode isEqual:@"save-entry"] || ![_previewTarget isEqual:target]) _previewTarget = nil;
    NSString *core = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent
        stringByAppendingPathComponent:@"zyl"];
    int error = zyl_start(&_job, core.fileSystemRepresentation, mode.UTF8String,
                          source.fileSystemRepresentation, target ? target.fileSystemRepresentation : NULL,
                          member ? member.UTF8String : NULL, (_operationPassword ?: @"").UTF8String);
    _operationPassword = nil;
    if (error) {
        _returnFolder = nil;
        [self pruneNested];
        [self showError:[NSString stringWithUTF8String:strerror(error)]];
        return;
    }
    [_scan cancel];
    _scan = nil;
    _lastTarget = [target copy];
    _lastMember = [member copy];
    _pending = [source copy];
    _mode = mode;
    _cancelled = NO;
    if ([mode isEqual:@"batch"] || [mode isEqual:@"export"]) [self trackDocumentOperation];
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
            if (![_archive isEqual:_pending]) {
                _clipboardMembers = nil;
                _folder = @"";
                _search.stringValue = @"";
            }
            _catalog = entries;
            NSString *root = [self outerPath:_pending];
            _batchToggle.hidden = _nested[_pending] || !editablePath(_pending);
            _directory = [NSURL fileURLWithPath:root.stringByDeletingLastPathComponent isDirectory:YES];
            [_places highlight:_directory];
            _window.representedURL = [NSURL fileURLWithPath:root];
            [_list deselectAll:nil];
            _archive = _pending;
            _list.menu = [_editMenu copy];
            if (_historyTarget >= 0) _folder = _history[_historyTarget][2];
            else if (_returnFolder) _folder = _returnFolder;
            _returnFolder = nil;
            stat(_archive.fileSystemRepresentation, &_stamp);
            [self watchArchive];
            _window.title = _archive.lastPathComponent;
            [self renderFolder];
            [self updateEncoding];
            [_list reloadData];
        } else
            error = [self word:@"Error"];
    }
    if (error || _cancelled) _historyTarget = -1;
    NSString *nextArchive = nil;
    if ([_mode isEqual:@"nested"] && !error && !_cancelled && !_closing) {
        if ([self validNestedFile:_lastTarget]) nextArchive = _lastTarget;
        else error = [self word:@"SelectionReadError"];
    }
    if ([_mode isEqual:@"save-entry"] && !error && !_cancelled && _editing) {
        zyl_record_copy(_editing);
        NSURL *result = [NSURL fileURLWithPath:@(_editing->path)];
        if ([_previewTarget isEqual:result.path]) {
            if (_detailMode.selectedSegment == 1 && _list.selectedRow >= 0 &&
                [_rows[_list.selectedRow][@"Name"] isEqual:_lastMember]) [self showPreview:result];
        } else [NSWorkspace.sharedWorkspace openURL:result];
    }
    if (!error || _cancelled) _previewTarget = nil;
    if (_documentOperation) {
        _cancelled |= _documentOperation.cancelled && _job.status != 0;
        _documentOperation.failure = error;
        _documentOperation.cancelled = _cancelled;
        [self completeOperation:_documentOperation];
        _documentOperation = nil;
    }
    zyl_dispose(&_job);
    if (!error || _cancelled)
        zyl_clear(&_selection);
    [_progress stopAnimation:nil];
    _progress.hidden = YES;
    _cancel.hidden = YES;
    _status.stringValue = (_cancelled || error) ? @"" : [self word:@"Done"];
    [_window.toolbar validateVisibleItems];
    if (nextArchive) {
        [self run:@"catalog" source:nextArchive target:nil];
        return;
    }
    if (catalog || [_mode isEqual:@"save-entry"] || [_mode isEqual:@"nested"])
        [self updateStatus];
    if ([_mode isEqual:@"batch"]) {
        if (!error) {
            for (size_t i = 0; i < _queue.count; i++) {
                const char *op = _queue.edits[i].op;
                if (!strcmp(op, "delete") || !strcmp(op, "rename") || !strcmp(op, "replace") || !strcmp(op,"merge"))
                    _clipboardMembers = nil;
            }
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
    if (error && !_cancelled && !_closing) {
        NSString *lower = error.lowercaseString;
        if ([lower containsString:@"password"] || [lower containsString:@"encrypted"] ||
            [lower containsString:@"парол"] || [lower containsString:@"зашифрован"]) {
            [self requestPassword];
            return;
        }
    }
    if (error || _cancelled) {
        _returnFolder = nil;
        [self pruneNested];
    }
    if ([_mode isEqual:@"export"] && _promises.count) {
        [self finishPromise:(error || _cancelled) ? [NSError errorWithDomain:NSCocoaErrorDomain
                                                                        code:NSUserCancelledError
                                                                    userInfo:nil]
                                                  : nil];
    }
    if (_closing && !_active.count) {
        [NSApp terminate:nil];
        return;
    }
    if (error && !_cancelled && !_closing) {
        _previewTarget = nil;
        [self refreshInspector];
        if (catalog && !_nested[_pending] && [_pending.pathExtension.lowercaseString isEqual:@"zip"] &&
            [NSFileManager.defaultManager isReadableFileAtPath:_pending] &&
            [error containsString:@"zip: not a valid zip file"])
            [self offerRepairForZip:_pending];
        else [self showError:error];
    }
}

- (void)askPasswordFor:(NSString *)name completion:(void (^)(NSString *))completion {
    NSAlert *dialog = [NSAlert new];
    _passwordDialog = dialog;
    dialog.messageText = name;
    dialog.informativeText = [self word:@"PasswordHint"];
    dialog.icon = [NSImage imageWithSystemSymbolName:@"lock.fill" accessibilityDescription:nil];
    ZylSecret *field = [[ZylSecret alloc] initWithFrame:NSMakeRect(0, 0, 320, 28)];
    field.eye.toolTip = [self word:@"ShowPassword"];
    dialog.accessoryView = field;
    [dialog addButtonWithTitle:@"OK"];
    [dialog addButtonWithTitle:[self word:@"Cancel"]];
    dialog.window.initialFirstResponder = field.secure;
    [dialog beginSheetModalForWindow:[self operationPromptWindow] completionHandler:^(NSModalResponse choice) {
        NSString *value = choice == NSAlertFirstButtonReturn ? field.stringValue : nil;
        field.stringValue = @"";
        completion(value);
    }];
}

- (void)requestPassword {
    [self askPasswordFor:_pending.lastPathComponent completion:^(NSString *secret) {
        if (secret.length) {
            self->_operationPassword = secret;
            [self run:self->_mode source:self->_pending target:self->_lastTarget member:self->_lastMember];
        } else {
            self->_previewTarget = nil;
            self->_returnFolder = nil;
            [self pruneNested];
            [self refreshInspector];
            zyl_clear(&self->_selection);
            if (self->_promises.count) [self finishPromise:[NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:nil]];
            [self updateStatus];
        }
    }];
}

- (void)cancel:(id)sender {
    if (!_job.pid) return;
    _cancelled = YES;
    zyl_cancel(&_job);
}

- (BOOL)windowShouldClose:(NSWindow *)sender {
    [_preferencesWindow close];
    if (![self confirmQueueClose])
        return NO;
    [self savePanelWidths];
    if (_active.count && !_job.pid) {
        _quick = YES;
        [_window orderOut:nil];
        [self presentPanel];
        return NO;
    }
    if (!_job.pid)
        return YES;
    _closing = YES;
    [self cancel:nil];
    return NO;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    if (![self confirmQueueClose])
        return NSTerminateCancel;
    if (!_job.pid && !_active.count) return NSTerminateNow;
    for (ZylOperation *op in _active) [op cancel];
    _closing = YES;
    [self cancel:nil];
    return NSTerminateCancel;
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender hasVisibleWindows:(BOOL)visible {
    if (_quick && _active.count) {
        [self presentPanel];
        return NO;
    }
    [self bringWorkspace];
    return NO;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
    // При быстрой распаковке AppKit может считать лист пароля последним
    // окном. Задача в панели должна успеть повториться после его закрытия.
    return !_active.count && !_job.pid;
}

- (void)application:(NSApplication *)app openFiles:(NSArray<NSString *> *)paths {
    NSMutableArray *urls = [NSMutableArray array];
    for (NSString *path in paths)
        [urls addObject:[NSURL fileURLWithPath:path]];
    if (!_launchReady) {
        if (!_earlyURLs)
            _earlyURLs = [NSMutableArray array];
        [_earlyURLs addObjectsFromArray:urls];
    } else if (_job.pid || _queue.count) {
        [app replyToOpenOrPrint:NSApplicationDelegateReplyFailure];
        return;
    } else
        [self handleFiles:urls action:[NSUserDefaults.standardUserDefaults boolForKey:@"OpenInstead"] ? @"view" : @"extract"];
    [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path {
    if (_job.pid || _queue.count)
        return NO;
    [self application:app openFiles:@[ path ]];
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)note {
    if (_window.visible) [self savePanelWidths];
    if (_window) [self dailyUpdate];
    [self clearNested];
    zyl_free_copies(&_copies);
    zyl_clear(&_queue);
    zyl_clear(&_selection);
}

#include "archive_files.inc"
#include "batch.inc"
#include "export.inc"
#include "extraction.inc"
#include "navigation.inc"
#include "about.inc"
#include "settings.inc"
#include "preferences_window.inc"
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
