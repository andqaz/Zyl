// Таблица черновика AppKit принимает локальные URL из Finder и диалога выбора.
// Состав нового архива хранится отдельно от открытого документа до сохранения.
@interface ZylDraftTable
    : NSTableView <NSTableViewDataSource, NSTableViewDelegate>
@property(nonatomic, strong) NSMutableArray<NSURL *> *files;
@property(nonatomic, weak) NSButton *saveButton;
- (void)addURLs:(NSArray<NSURL *> *)urls;
@end
@implementation ZylDraftTable
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
  return self.files.count;
}
- (NSView *)tableView:(NSTableView *)table
    viewForTableColumn:(NSTableColumn *)column
                   row:(NSInteger)row {
  NSURL *url = self.files[row];
  NSTextField *label = [NSTextField labelWithString:url.lastPathComponent];
  label.toolTip = url.path;
  return label;
}
- (void)addURLs:(NSArray<NSURL *> *)urls {
  for (NSURL *url in urls)
    if (url.isFileURL && ![self.files containsObject:url])
      [self.files addObject:url];
  [self.files sortUsingComparator:^NSComparisonResult(NSURL *a, NSURL *b) {
    if (a.hasDirectoryPath != b.hasDirectoryPath)
      return a.hasDirectoryPath ? NSOrderedAscending : NSOrderedDescending;
    return [a.lastPathComponent localizedStandardCompare:b.lastPathComponent];
  }];
  [self reloadData];
  self.saveButton.enabled = self.files.count > 0;
}
- (NSDragOperation)tableView:(NSTableView *)table
                validateDrop:(id<NSDraggingInfo>)info
                 proposedRow:(NSInteger)row
       proposedDropOperation:(NSTableViewDropOperation)op {
  return NSDragOperationCopy;
}
- (BOOL)tableView:(NSTableView *)table
       acceptDrop:(id<NSDraggingInfo>)info
              row:(NSInteger)row
    dropOperation:(NSTableViewDropOperation)op {
  NSArray *urls = [info.draggingPasteboard
      readObjectsForClasses:@[ NSURL.class ]
                    options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
  [self addURLs:urls];
  return urls.count > 0;
}
@end
