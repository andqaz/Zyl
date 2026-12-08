// Окно быстрой операции Finder использует системные отступы и цвета AppKit.
// Изображение соответствует формату архива, шкала отражает данные ядра.
- (void)showQuick:(NSString *)mode path:(NSString *)path {
    if (_archive)
        return;
    _quick = YES;
    _window.toolbar = nil;
    _window.minSize = NSMakeSize(350, 150);
    NSString *title = [self word:[mode isEqual:@"extract"] ? @"Extract" : @"Create"];
    _window.title = title;
    NSView *view = [NSView new];
    _window.contentView = view;
    [_window setContentSize:NSMakeSize(400, 150)];
    NSImageView *icon = [NSImageView new];
    NSString *asset = [path.pathExtension.lowercaseString isEqual:@"7z"] ? @"SevenZip" : @"Zip";
    icon.image = [[NSImage alloc]
        initWithContentsOfURL:[NSBundle.mainBundle URLForResource:asset withExtension:@"png"]];
    [icon.widthAnchor constraintEqualToConstant:48].active = YES;
    [icon.heightAnchor constraintEqualToConstant:48].active = YES;
    NSTextField *name = [NSTextField labelWithString:path.lastPathComponent];
    name.lineBreakMode = NSLineBreakByTruncatingMiddle;
    NSStackView *top = [NSStackView stackViewWithViews:@[ icon, name ]];
    _quickBar = [NSProgressIndicator new];
    _quickBar.maxValue = 100;
    NSStackView *bottom = [NSStackView stackViewWithViews:@[ _status, _cancel ]];
    NSStackView *stack = [NSStackView stackViewWithViews:@[ top, _quickBar, bottom ]];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = 8;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [view addSubview:stack];
    [NSLayoutConstraint activateConstraints:@[
        [stack.leadingAnchor constraintEqualToAnchor:view.leadingAnchor constant:16],
        [stack.trailingAnchor constraintEqualToAnchor:view.trailingAnchor constant:-16],
        [stack.topAnchor constraintEqualToAnchor:view.topAnchor constant:12],
        [_quickBar.widthAnchor constraintEqualToAnchor:stack.widthAnchor]
    ]];
}
