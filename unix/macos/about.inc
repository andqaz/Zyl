// Нативная панель сведений Zyl. Отдельные строки сохраняют лицензию целиком,
// ссылки открываются средствами AppKit в браузере по умолчанию.
- (void)showAboutPanel {
    if (_aboutPanel) {
        [_aboutPanel makeKeyAndOrderFront:nil];
        return;
    }
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 284, 216)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskFullSizeContentView
        backing:NSBackingStoreBuffered defer:NO];
    panel.releasedWhenClosed = NO;
    panel.title = [self word:@"About"];
    panel.titleVisibility = NSWindowTitleHidden;
    panel.titlebarAppearsTransparent = YES;
    panel.movableByWindowBackground = YES;
    [panel standardWindowButton:NSWindowMiniaturizeButton].hidden = YES;
    [panel standardWindowButton:NSWindowZoomButton].hidden = YES;

    NSImageView *icon = [NSImageView imageViewWithImage:
        [NSWorkspace.sharedWorkspace iconForFile:NSBundle.mainBundle.bundlePath]];
    icon.imageScaling = NSImageScaleProportionallyUpOrDown;
    [icon.widthAnchor constraintEqualToConstant:64].active = YES;
    [icon.heightAnchor constraintEqualToConstant:64].active = YES;
    NSTextField *title = [NSTextField labelWithString:@"Zyl"];
    title.font = [NSFont systemFontOfSize:16 weight:NSFontWeightSemibold];
    NSString *number = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    NSTextField *version = [NSTextField labelWithString:[NSString stringWithFormat:@"%@ %@", [self word:@"AboutVersion"], number ?: @""]];
    NSTextField *copyright = [NSTextField labelWithString:@"Copyright © 2026 Andrey Komarov"];
    NSTextField *license = [NSTextField labelWithString:@"Zyl Source Available License 1.0"];
    version.font = [NSFont systemFontOfSize:NSFont.systemFontSize];
    copyright.font = license.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    copyright.textColor = license.textColor = NSColor.secondaryLabelColor;

    NSString *site = [self word:@"ProjectWebsite"];
    NSString *website = [@"https://andqaz.github.io/Zyl/?lang=" stringByAppendingString:_language];
    ZylAboutLink *home = [[ZylAboutLink alloc] initWithTitle:site destination:[NSURL URLWithString:website]];
    ZylAboutLink *github = [[ZylAboutLink alloc] initWithTitle:@"GitHub"
        destination:[NSURL URLWithString:@"https://github.com/andqaz/Zyl"]];
    NSTextField *separator = [NSTextField labelWithString:@"·"];
    separator.font = [NSFont systemFontOfSize:12];
    separator.textColor = NSColor.secondaryLabelColor;
    NSStackView *footer = [NSStackView stackViewWithViews:@[home, separator, github]];
    footer.alignment = NSLayoutAttributeCenterY;
    footer.spacing = 6;
    NSStackView *stack = [NSStackView stackViewWithViews:@[icon, title, version, copyright, license, footer]];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeCenterX;
    stack.spacing = 4;
    [stack setCustomSpacing:8 afterView:icon];
    [stack setCustomSpacing:16 afterView:version];
    [stack setCustomSpacing:16 afterView:license];
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [panel.contentView addSubview:stack];
    [stack.centerXAnchor constraintEqualToAnchor:panel.contentView.centerXAnchor].active = YES;
    const CGFloat topInset = 40, contentInset = 24;
    [stack.topAnchor constraintEqualToAnchor:panel.contentView.topAnchor constant:topInset].active = YES;
    NSSize content = stack.fittingSize;
    [panel setContentSize:NSMakeSize(MAX(284, ceil(content.width) + 2 * contentInset),
                                     topInset + ceil(content.height) + contentInset)];
    [panel center];
    _aboutPanel = panel;
    [panel makeKeyAndOrderFront:nil];
}
