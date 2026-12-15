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
    _window.contentViewController = nil;
    _window.contentView = view;
    [_window setContentSize:NSMakeSize(420, 168)];
    NSImageView *icon = [NSImageView new];
    const ZylFormat *type = zylFormatForPath(path.UTF8String);
    NSString *asset = type ? @(type->asset) : @"Zyl";
    icon.image = [[NSImage alloc]
        initWithContentsOfURL:[NSBundle.mainBundle URLForResource:asset withExtension:@"png"]];
    [icon.widthAnchor constraintEqualToConstant:48].active = YES;
    [icon.heightAnchor constraintEqualToConstant:48].active = YES;
    NSTextField *name = [NSTextField labelWithString:path.lastPathComponent];
    name.lineBreakMode = NSLineBreakByTruncatingMiddle;
    NSStackView *top = [NSStackView stackViewWithViews:@[ icon, name ]];
    _quickBar = [NSProgressIndicator new];
    _quickBar.maxValue = 100;
    _quickValue=[NSTextField labelWithString:@""];
    // Кнопка имеет собственные ограничения, поэтому длинное имя или строка
    // прогресса не вытесняет её за нижний край компактного окна.
    _cancel = [NSButton buttonWithTitle:[self word:@"Cancel"] target:self action:@selector(cancel:)];
    _cancel.bezelStyle = NSBezelStyleRounded;
    [_cancel setContentCompressionResistancePriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
    _cancel.keyEquivalent = @"\e";
    _status = [NSTextField labelWithString:@""];
    _status.lineBreakMode = NSLineBreakByTruncatingMiddle;
    for (NSView *control in @[ top, _quickBar, _quickValue, _status, _cancel ]) {
        control.translatesAutoresizingMaskIntoConstraints = NO;
        [view addSubview:control];
    }
    [NSLayoutConstraint activateConstraints:@[
        [top.leadingAnchor constraintEqualToAnchor:view.leadingAnchor constant:16],
        [top.trailingAnchor constraintLessThanOrEqualToAnchor:view.trailingAnchor constant:-16],
        [top.topAnchor constraintEqualToAnchor:view.topAnchor constant:12],
        [_quickBar.leadingAnchor constraintEqualToAnchor:top.leadingAnchor],
        [_quickBar.trailingAnchor constraintEqualToAnchor:_quickValue.leadingAnchor constant:-8],
        [_quickValue.trailingAnchor constraintEqualToAnchor:view.trailingAnchor constant:-16],
        [_quickValue.centerYAnchor constraintEqualToAnchor:_quickBar.centerYAnchor],
        [_quickBar.topAnchor constraintEqualToAnchor:top.bottomAnchor constant:10],
        [_status.leadingAnchor constraintEqualToAnchor:top.leadingAnchor],
        [_status.trailingAnchor constraintLessThanOrEqualToAnchor:_cancel.leadingAnchor constant:-8],
        [_status.centerYAnchor constraintEqualToAnchor:_cancel.centerYAnchor],
        [_cancel.trailingAnchor constraintEqualToAnchor:view.trailingAnchor constant:-16],
        [_cancel.bottomAnchor constraintEqualToAnchor:view.bottomAnchor constant:-12],
    ]];
}
