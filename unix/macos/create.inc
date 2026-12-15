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
  [(NSControl *)[grid cellAtColumnIndex:1 rowIndex:1].contentView
      setEnabled:![@[ @"tar", @"iso", @"dmg" ] containsObject:ext]];
  const ZylFormat *format =
      zylFormatForPath([[@"draft." stringByAppendingString:ext] UTF8String]);
  if (format) {
    NSImage *icon = [[NSImage alloc]
        initWithContentsOfURL:[NSBundle.mainBundle
                                  URLForResource:@(format->asset)
                                   withExtension:@"png"]];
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
  for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
    const ZylFormat *type = &zylFormats[i];
    if (!strcmp(type->role, "alias") || !strcmp(type->role, "view") ||
        (!strcmp(type->role, "single") && (files.count != 1 || directory)))
      continue;
    [formats addItemWithTitle:@(type->ext)];
  }
  [formats selectItemWithTitle:@(getenv("ZYL_FORMAT"))];
  NSAlert *options = [NSAlert new];
  options.messageText = [self word:@"Format"];
  NSPopUpButton *levels = [NSPopUpButton new];
  [levels addItemsWithTitles:@[ @"1", @"5", @"9" ]];
  [levels selectItemWithTitle:@(getenv("ZYL_LEVEL"))];
  ZylSecret *secret = [ZylSecret new];
  secret.eye.toolTip = [self word:@"ShowPassword"];
  NSGridView *grid = [NSGridView gridViewWithViews:@[
    @[ [NSTextField labelWithString:[self word:@"Format"]], formats ],
    @[ [NSTextField labelWithString:[self word:@"Level"]], levels ],
    @[ [NSTextField labelWithString:[self word:@"OptionalPassword"]], secret ]
  ]];
  grid.rowSpacing = 8;
  [grid setFrameSize:grid.fittingSize];
  options.accessoryView = grid;
  _draftOptions = options;
  formats.target = self;
  formats.action = @selector(draftFormatChanged:);
  [self draftFormatChanged:formats];
  [options addButtonWithTitle:[self word:@"Create"]];
  [options addButtonWithTitle:[self word:@"Cancel"]];
  if (options.runModal != NSAlertFirstButtonReturn)
    return;
  NSSavePanel *output = [NSSavePanel savePanel];
  output.nameFieldStringValue = [source.lastPathComponent
      stringByAppendingPathExtension:formats.titleOfSelectedItem];
  output.directoryURL = files.firstObject.URLByDeletingLastPathComponent;
  [output
      beginSheetModalForWindow:self->_window
             completionHandler:^(NSModalResponse choice) {
               if (choice == NSModalResponseOK) {
                 NSString *previous = @(getenv("ZYL_LEVEL"));
                 NSString *password = self->_password.stringValue;
                 setenv("ZYL_LEVEL", levels.titleOfSelectedItem.UTF8String, 1);
                 self->_password.stringValue = secret.stringValue;
                 [self packFiles:files target:output.URL.path];
                 self->_password.stringValue = password;
                 setenv("ZYL_LEVEL", previous.UTF8String, 1);
               }
             }];
}
