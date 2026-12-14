// Стартовая панель AppKit использует те же команды открытия и создания, что
// панель архива. При перетаскивании файлов таблица показывает зоны назначения.
- (NSView *)welcomePanel {
    NSImageView *logo = [NSImageView imageViewWithImage:NSApp.applicationIconImage];
    [logo.widthAnchor constraintEqualToConstant:64].active = YES;
    [logo.heightAnchor constraintEqualToConstant:64].active = YES;
    NSTextField *title = [NSTextField labelWithString:[self word:@"Choose"]];
    title.font = [NSFont boldSystemFontOfSize:22];
    NSTextField *hint = [NSTextField labelWithString:[self word:@"DropArchive"]];
    hint.textColor = NSColor.secondaryLabelColor;
    NSButton *open = [NSButton buttonWithTitle:[self word:@"Open"] target:self action:@selector(open:)];
    NSButton *create =
        [NSButton buttonWithTitle:[self word:@"Create"] target:self action:@selector(create:)];
    open.image = [NSImage imageWithSystemSymbolName:@"folder" accessibilityDescription:nil];
    create.image = [NSImage imageWithSystemSymbolName:@"plus" accessibilityDescription:nil];
    open.imagePosition = create.imagePosition = NSImageLeft;
    NSStackView *buttons = [NSStackView stackViewWithViews:@[ open, create ]];
    NSStackView *panel = [NSStackView stackViewWithViews:@[ logo, title, hint, buttons ]];
    panel.orientation = NSUserInterfaceLayoutOrientationVertical;
    panel.alignment = NSLayoutAttributeCenterX;
    panel.spacing = 10;
    panel.translatesAutoresizingMaskIntoConstraints = NO;
    return panel;
}

- (NSView *)homeUtilities {
    NSMutableArray *buttons = [NSMutableArray array];
    for (NSString *key in @[ @"Settings", @"HelpGuide", @"About" ]) {
        NSButton *b = [NSButton buttonWithTitle:[self word:key] target:self action:@selector(homeUtility:)];
        b.identifier = key;
        b.image = [NSImage imageWithSystemSymbolName:[key isEqual:@"About"] ? @"info.circle" : ([key isEqual:@"HelpGuide"] ? @"questionmark.circle" : @"gearshape")
                            accessibilityDescription:nil];
        b.imagePosition = NSImageOnly;
        b.bordered = NO;
        b.toolTip = [self word:key];
        [b setAccessibilityLabel:b.toolTip];
        [buttons addObject:b];
    }
    NSStackView *row = [NSStackView stackViewWithViews:buttons];
    row.translatesAutoresizingMaskIntoConstraints = NO;
    return row;
}

- (void)homeUtility:(NSButton *)sender {
    NSMenuItem *item = [NSMenuItem new];
    item.representedObject = sender.identifier;
    [self utility:item];
}
