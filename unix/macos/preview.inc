// Предпросмотр в системной панели Quick Look. Для записи архива используем
// рабочую копию редактора без открытия файла во внешнем приложении.
- (void)resetPreview:(NSDictionary *)row {
    if ([_preview isKindOfClass:QLPreviewView.class]) [(QLPreviewView *)_preview close];
    [_preview removeFromSuperview];
    _preview = nil;
    _previewHost.hidden = YES;
    _detailStack.hidden = NO;
    _detailMode.selectedSegment = 0;
    [_detailMode setEnabled:row && ![row[@"Directory"] boolValue] forSegment:1];
}

- (void)showPreview:(NSURL *)url {
    _detailStack.hidden = YES;
    _previewHost.hidden = NO;
    NSString *ext = url.pathExtension.lowercaseString;
    if ([@[@"txt", @"ini", @"log", @"md", @"csv", @"json", @"xml", @"yaml", @"yml", @"toml", @"cfg", @"conf",
           @"sh", @"swift", @"go", @"c", @"cpp", @"h", @"m", @"js", @"ts", @"css", @"py", @"sql"] containsObject:ext]) {
        ZylTextPreview *text = [[ZylTextPreview alloc] initWithFrame:_previewHost.bounds];
        _preview = text;
        [text loadURL:url words:_words];
    } else {
        QLPreviewView *quick = [[QLPreviewView alloc] initWithFrame:_previewHost.bounds style:QLPreviewViewStyleCompact];
        _preview = quick;
        quick.previewItem = url;
    }
    _preview.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [_previewHost addSubview:_preview];
}

- (void)togglePreview:(id)sender {
    if (_job.pid || _list.numberOfSelectedRows != 1 || [_rows[_list.selectedRow][@"Directory"] boolValue]) return;
    if (_inspector.collapsed) _inspector.collapsed = NO;
    else if (_detailMode.selectedSegment == 1) {
        [self resetPreview:_rows[_list.selectedRow]];
        return;
    }
    _detailMode.selectedSegment = 1;
    [self changeDetails:sender];
}

- (void)changeDetails:(id)sender {
    NSInteger index = _list.selectedRow;
    NSDictionary *row = index >= 0 && index < _rows.count ? _rows[index] : nil;
    if (_detailMode.selectedSegment != 1 || !row || _job.pid || [row[@"Directory"] boolValue]) {
        [self resetPreview:row];
        return;
    }
    if (!_archive) {
        [self showPreview:row[@"URL"]];
        return;
    }
    if ([row[@"Size"] unsignedLongLongValue] > 32 * 1024 * 1024) {
        [self resetPreview:row];
        [self showError:[self word:@"PreviewLimit"]];
        return;
    }
    NSString *member = row[@"Name"];
    _editing = zyl_working_copy(&_copies, _archive.fileSystemRepresentation, member.UTF8String);
    if (!_editing) {
        [self resetPreview:row];
        [self showError:@(strerror(errno))];
        return;
    }
    NSString *path = @(_editing->path);
    if (!access(_editing->path, F_OK)) {
        [self showPreview:[NSURL fileURLWithPath:path]];
        return;
    }
    _previewTarget = path;
    [self run:@"save-entry" source:_archive target:path member:member];
    if (!_job.pid) {
        _previewTarget = nil;
        [self resetPreview:row];
    }
}
