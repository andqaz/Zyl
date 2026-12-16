// Управляет созданием архива из черновика, выбором параметров и места
// сохранения. После подтверждения передаёт выбранные пути штатному обработчику
// упаковки.
- (void)draftFormatChanged:(NSPopUpButton *)formats {
  NSGridView *grid = (NSGridView *)formats.superview;
  while (grid && ![grid isKindOfClass:NSGridView.class])
    grid = (NSGridView *)grid.superview;
  ZylSecret *secret =
      (ZylSecret *)[grid cellAtColumnIndex:1 rowIndex:2].contentView;
  NSString *ext = formats.titleOfSelectedItem;
  secret.enabled = [@[ @"zip", @"7z" ] containsObject:ext];
  if (!secret.enabled)
    secret.stringValue = @"";
  ZylSecret *confirm = (ZylSecret *)[grid cellAtColumnIndex:1 rowIndex:3].contentView;
  confirm.enabled = secret.enabled;
  if (!secret.enabled) confirm.stringValue = @"";
  [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:4].contentView setEnabled:secret.enabled];
  [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:5].contentView setEnabled:secret.enabled];
  [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:6].contentView setEnabled:[ext isEqual:@"7z"]];
  [grid rowAtIndex:6].hidden = ![ext isEqual:@"7z"];
  [grid rowAtIndex:7].hidden = ![ext isEqual:@"cab"];
  [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:1].contentView
      setEnabled:![@[ @"tar", @"iso", @"dmg" ] containsObject:ext]];
  const ZylFormat *format =
      zylFormatForPath([[@"draft." stringByAppendingString:ext] UTF8String]);
  if (format) {
    NSImage *icon = [NSImage imageNamed:@(format->asset)];
    if (icon)
      _draftOptions.icon = icon;
  }
}

- (void)create:(id)sender {
  if (_job.pid)
    return;
  if (!_archive && _list.numberOfSelectedRows) {
    NSMutableArray *files = [NSMutableArray array];
    [_list.selectedRowIndexes enumerateIndexesUsingBlock:^(NSUInteger index, BOOL *stop) {
      [files addObject:self->_rows[index][@"URL"]];
    }];
    [self configureArchive:files];
    return;
  }
  ZylDraftTable *table = [ZylDraftTable new];
  table.files = [NSMutableArray array];
  table.dataSource = table;
  table.delegate = table;
  NSTableColumn *col = [[NSTableColumn alloc] initWithIdentifier:@"Name"];
  col.title = [self word:@"Name"];
  col.width = 440;
  [table addTableColumn:col];
  [table registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
  NSScrollView *scroll =
      [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 460, 220)];
  scroll.hasVerticalScroller = YES;
  scroll.documentView = table;
  NSAlert *draft = [NSAlert new];
  draft.messageText = [self word:@"NewArchive"];
  draft.informativeText = [self word:@"DraftHint"];
  draft.accessoryView = scroll;
  table.saveButton = [draft addButtonWithTitle:[self word:@"ToolSave"]];
  table.saveButton.enabled = NO;
  [draft addButtonWithTitle:[self word:@"AddFiles"]];
  [draft addButtonWithTitle:[self word:@"ToolDelete"]];
  [draft addButtonWithTitle:[self word:@"Cancel"]];
  for (;;) {
    NSModalResponse result = draft.runModal;
    if (result == NSAlertFirstButtonReturn && table.files.count)
      break;
    if (result == NSAlertSecondButtonReturn) {
      NSOpenPanel *input = [NSOpenPanel openPanel];
      input.canChooseDirectories = YES;
      input.canChooseFiles = YES;
      input.allowsMultipleSelection = YES;
      if (input.runModal == NSModalResponseOK)
        [table addURLs:input.URLs];
    } else if (result == NSAlertThirdButtonReturn) {
      if (table.selectedRow >= 0)
        [table.files removeObjectAtIndex:table.selectedRow];
      [table addURLs:@[]];
    } else
      return;
  }
  [self configureArchive:[table.files copy]];
}

- (void)configureArchive:(NSArray<NSURL *> *)files {
  NSString *source =
      files.count == 1 ? files.firstObject.path
                       : files.firstObject.URLByDeletingLastPathComponent.path;
  BOOL directory = NO;
  [NSFileManager.defaultManager fileExistsAtPath:source isDirectory:&directory];
  NSPopUpButton *formats =
      [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 240, 28)
                                 pullsDown:NO];
  formats.toolTip = [self word:@"HintFormat"];
  for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
    const ZylFormat *type = &zylFormats[i];
    if (!strcmp(type->role, "alias") || !strcmp(type->role, "view") ||
        (!strcmp(type->role, "single") && (files.count != 1 || directory)))
      continue;
    [formats addItemWithTitle:@(type->ext)];
  }
  [formats selectItemWithTitle:@(getenv("ZYL_FORMAT"))];
  NSAlert *options = [NSAlert new];
  options.messageText = [self word:@"NewArchive"];
  NSPopUpButton *levels = [NSPopUpButton new];
  levels.toolTip = [self word:@"HintLevel"];
  for (NSString *key in @[@"Fast", @"Normal", @"Maximum"]) [levels addItemWithTitle:[self word:key]];
  NSArray *values = @[@"1", @"5", @"9"];
  [levels selectItemAtIndex:[values indexOfObject:@(getenv("ZYL_LEVEL"))]];
  ZylSecret *secret = [ZylSecret new];
  secret.eye.toolTip = [self word:@"ShowPassword"];
  ZylSecret *confirm = [ZylSecret new];
  confirm.eye.toolTip = secret.eye.toolTip;
  NSPopUpButton *parts = [NSPopUpButton new];
  parts.toolTip = [self word:@"HintVolume"];
  [parts addItemWithTitle:[self word:@"NoSplit"]];
  for (NSNumber *size in @[@1, @10, @50, @100, @500, @1024, @2048, @4096]) {
    [parts addItemWithTitle:[NSString stringWithFormat:@"%@ %@", size, [self word:@"VolumeUnit"]]];
    parts.lastItem.representedObject = size.stringValue;
  }
  NSButton *verify = [NSButton checkboxWithTitle:[self word:@"VerifyAfter"] target:nil action:NULL];
  NSButton *solid = [NSButton checkboxWithTitle:[self word:@"SolidMode"] target:nil action:NULL];
  NSButton *skip = [NSButton checkboxWithTitle:[self word:@"SkipEmpty"] target:nil action:NULL];
  NSGridView *grid = [NSGridView gridViewWithViews:@[
    @[ [NSTextField labelWithString:[self word:@"Format"]], formats ],
    @[ [NSTextField labelWithString:[self word:@"Level"]], levels ],
    @[ [NSTextField labelWithString:[self word:@"OptionalPassword"]], secret ],
    @[ [NSTextField labelWithString:[self word:@"RepeatPassword"]], confirm ],
    @[ [NSTextField labelWithString:[self word:@"VolumeSize"]], parts ],
    @[ NSGridCell.emptyContentView, verify ],
    @[ NSGridCell.emptyContentView, solid ],
    @[ NSGridCell.emptyContentView, skip ]
  ]];
  [formats.widthAnchor constraintGreaterThanOrEqualToConstant:220].active = YES;
  [grid columnAtIndex:0].xPlacement = NSGridCellPlacementTrailing;
  [grid columnAtIndex:1].xPlacement = NSGridCellPlacementFill;
  grid.rowAlignment = NSGridRowAlignmentFirstBaseline;
  [levels.widthAnchor constraintEqualToAnchor:formats.widthAnchor].active = YES;
  [secret.widthAnchor constraintEqualToAnchor:formats.widthAnchor].active = YES;
  grid.rowSpacing = 10;
  [grid setFrameSize:grid.fittingSize];
  options.accessoryView = grid;
  _draftOptions = options;
  formats.target = self;
  formats.action = @selector(draftFormatChanged:);
  [self draftFormatChanged:formats];
  [options addButtonWithTitle:[self word:@"Create"]];
  [options addButtonWithTitle:[self word:@"Cancel"]];
  while (YES) {
    if (options.runModal != NSAlertFirstButtonReturn) return;
    if ([secret.stringValue isEqual:confirm.stringValue]) break;
    options.informativeText = [self word:@"PasswordMismatch"];
    confirm.stringValue = @"";
    options.window.initialFirstResponder = confirm.secure;
  }
  NSString *format = formats.titleOfSelectedItem;
  NSDictionary *settings = @{
    @"ZYL_MAC_VOLUME": parts.enabled ? (parts.selectedItem.representedObject ?: @"0") : @"0",
    @"ZYL_MAC_VERIFY": verify.enabled && verify.state ? @"1" : @"0",
    @"ZYL_MAC_SOLID": [format isEqual:@"7z"] && solid.state ? @"1" : @"0",
    @"ZYL_MAC_SKIP_EMPTY_DIRS": [format isEqual:@"cab"] && skip.state ? @"1" : @"0"
  };
  confirm.stringValue = @"";
  NSSavePanel *output = [NSSavePanel savePanel];
  output.nameFieldStringValue = [source.lastPathComponent
      stringByAppendingPathExtension:formats.titleOfSelectedItem];
  output.directoryURL = files.firstObject.URLByDeletingLastPathComponent;
  [output
      beginSheetModalForWindow:self->_window
             completionHandler:^(NSModalResponse choice) {
               if (choice == NSModalResponseOK) {
                 NSString *previous = @(getenv("ZYL_LEVEL"));
                 if (![output.URL.path.lowercaseString hasSuffix:[@"." stringByAppendingString:format]]) {
                   [self showError:[self word:@"Invalid"]];
                   return;
                 }
                 setenv("ZYL_LEVEL", [values[levels.indexOfSelectedItem] UTF8String], 1);
                 self->_packSettings = settings;
                 self->_operationPassword = secret.stringValue;
                 secret.stringValue = @"";
                 [self packFiles:files target:output.URL.path];
                 self->_operationPassword = nil;
                 self->_packSettings = nil;
                 setenv("ZYL_LEVEL", previous.UTF8String, 1);
               }
             }];
}
