// Системная панель и раскрывающийся список операций главного окна.
// Карточки перестраиваются при изменении состава, прогресс обновляется на месте.
- (NSButton *)operationButton:(NSString *)symbol title:(NSString *)key action:(SEL)action {
    NSButton *button = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:symbol
        accessibilityDescription:[self word:key]] target:self action:action];
    button.toolTip = [self word:key];
    button.bezelStyle = NSBezelStyleAccessoryBarAction;
    return button;
}

- (NSView *)operationList:(BOOL)floating {
    NSArray *items = floating ? _active : [_active arrayByAddingObjectsFromArray:_completed];
    NSStackView *list = [NSStackView new];
    list.orientation = NSUserInterfaceLayoutOrientationVertical;
    list.alignment = NSLayoutAttributeLeading;
    list.spacing = 12;
    __weak Viewer *owner = self;
    for (ZylOperation *op in items) {
        if (list.arrangedSubviews.count) {
            NSBox *separator = [NSBox new];
            separator.boxType = NSBoxSeparator;
            [list addArrangedSubview:separator];
            [separator.widthAnchor constraintEqualToAnchor:list.widthAnchor].active = YES;
        }
        ZylOperationCard *card = [ZylOperationCard new];
        card.operation = op;
        card.floating = floating;
        card.word = ^NSString *(NSString *key) { return [owner word:key]; };
        card.dismiss = ^(ZylOperation *entry) { [owner forgetOperation:entry]; };
        card.retry = ^(ZylOperation *entry) { [owner retryOperation:entry]; };
        [card configure];
        [list addArrangedSubview:card];
        [card.widthAnchor constraintEqualToAnchor:list.widthAnchor].active = YES;
        [_cards addObject:card];
    }
    if (!items.count) {
        NSTextField *empty = [NSTextField labelWithString:[self word:@"NoOperations"]];
        empty.textColor = NSColor.secondaryLabelColor;
        [list addArrangedSubview:empty];
    }
    NSTextField *title = [NSTextField labelWithString:[self word:@"Operations"]];
    title.font = [NSFont preferredFontForTextStyle:NSFontTextStyleHeadline options:@{}];
    [title setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    NSStackView *header = [NSStackView stackViewWithViews:@[title]];
    if (floating) {
        NSButton *move = [self operationButton:@"arrow.up.and.down.and.arrow.left.and.right"
                                        title:@"HintMovePanel" action:@selector(nextCorner:)];
        move.target = _panel;
        _panel.moveHandle = move;
        header.toolTip = move.toolTip;
        NSMenu *menu = [NSMenu new];
        NSMenuItem *pin = [menu addItemWithTitle:[self word:@"PinPanel"] action:@selector(pinOperations:)
                                   keyEquivalent:@""];
        pin.target = self;
        pin.state = _panel.level == NSFloatingWindowLevel;
        header.menu = move.menu = menu;
        [header addArrangedSubview:move];
        [header addArrangedSubview:[self operationButton:@"minus" title:@"HintHidePanel" action:@selector(hidePanel:)]];
    } else {
        NSButton *clear = [self operationButton:@"trash" title:@"ClearFinished" action:@selector(clearOperations:)];
        clear.toolTip = [self word:@"HintClear"];
        clear.enabled = _completed.count > 0;
        clear.cell.representedObject = _completed.copy;
        [header addArrangedSubview:clear];
        NSButton *detach = [self operationButton:@"macwindow.on.rectangle" title:@"ShowPanel" action:@selector(detachOperations:)];
        detach.enabled = _active.count > 0;
        [header addArrangedSubview:detach];
    }
    NSScrollView *scroll = [NSScrollView new];
    scroll.drawsBackground = NO;
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = YES;
    scroll.documentView = list;
    list.translatesAutoresizingMaskIntoConstraints = NO;
    [list.widthAnchor constraintEqualToAnchor:scroll.contentView.widthAnchor].active = YES;
    [list.leadingAnchor constraintEqualToAnchor:scroll.contentView.leadingAnchor].active = YES;
    [list.topAnchor constraintEqualToAnchor:scroll.contentView.topAnchor].active = YES;
    NSStackView *body = [NSStackView stackViewWithViews:@[header, scroll]];
    [body setVisibilityPriority:NSStackViewVisibilityPriorityMustHold forView:header];
    [body setVisibilityPriority:NSStackViewVisibilityPriorityMustHold forView:scroll];
    body.orientation = NSUserInterfaceLayoutOrientationVertical;
    body.alignment = NSLayoutAttributeLeading;
    body.edgeInsets = NSEdgeInsetsMake(12, 18, 16, 18);
    body.spacing = 12;
    [header.widthAnchor constraintEqualToConstant:360].active = YES;
    [scroll.widthAnchor constraintEqualToAnchor:header.widthAnchor].active = YES;
    CGFloat limit = floating ? 365 : 440;
    [scroll.heightAnchor constraintLessThanOrEqualToConstant:limit].active = YES;
    NSLayoutConstraint *fit = [scroll.heightAnchor constraintEqualToAnchor:list.heightAnchor constant:2];
    fit.priority = NSLayoutPriorityDefaultHigh;
    fit.active = YES;
    [body setFrameSize:body.fittingSize];
    if (floating) _panel.dragHeader = header;
    return body;
}

- (void)pinOperations:(NSMenuItem *)button {
    button.state = button.state == NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    _panel.level = button.state ? NSFloatingWindowLevel : NSNormalWindowLevel;
    [NSUserDefaults.standardUserDefaults setBool:button.state forKey:@"PinOperations"];
}

- (void)hidePanel:(id)sender { [_panel orderOut:nil]; }

- (void)detachOperations:(id)sender {
    [_operationsPopover close];
    [self presentPanel];
}

- (void)presentPanel {
    if (!_active.count) return;
    if (!_panel) {
        _panel = [[ZylOperationPanel alloc] initOnScreen:_window.screen ?: NSScreen.mainScreen];
        _panel.title = [NSString stringWithFormat:@"%@ — Zyl", [self word:@"Operations"]];
        _panel.level = [NSUserDefaults.standardUserDefaults boolForKey:@"PinOperations"]
            ? NSFloatingWindowLevel : NSNormalWindowLevel;
    }
    NSView *body = [self operationList:YES];
    [_panel fitSize:body.frame.size];
    if (@available(macOS 26.0, *)) {
        NSGlassEffectView *glass = [[NSGlassEffectView alloc] initWithFrame:body.bounds];
        glass.cornerRadius = 0;
        glass.contentView = body;
        _panel.contentView = glass;
    } else {
        NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:body.bounds];
        effect.material = NSVisualEffectMaterialPopover;
        [effect addSubview:body];
        _panel.contentView = effect;
    }
    [_panel orderFront:nil];
    [_panel invalidateShadow];
}

- (void)toggleOperations:(NSButton *)sender {
    if (_operationsPopover.shown) { [_operationsPopover close]; return; }
    _operationsPopover = [NSPopover new];
    _operationsPopover.behavior = NSPopoverBehaviorTransient;
    _operationsPopover.contentViewController = [NSViewController new];
    NSView *body = [self operationList:NO];
    NSView *host = [[NSView alloc] initWithFrame:body.bounds];
    [host addSubview:body];
    _operationsPopover.contentViewController.view = host;
    [_operationsPopover showRelativeToRect:sender.bounds ofView:sender preferredEdge:NSRectEdgeMinY];
}

// Finder может прислать сразу сотни URL. Группируем изменения модели
// в один проход Auto Layout вместо перестройки после каждого добавления.
- (void)scheduleOperationRefresh {
    if (_operationsRefreshPending) return;
    _operationsRefreshPending = YES;
    dispatch_async(dispatch_get_main_queue(), ^{
        self->_operationsRefreshPending = NO;
        [self refreshOperations];
    });
}

- (void)refreshHistory {
    if (_operationsPopover.shown) {
        NSView *view = [self operationList:NO];
        // Контейнер остаётся привязанным к стрелке NSPopover при изменении
        // числа карточек. Новый список сразу получает собственную высоту.
        NSView *host = _operationsPopover.contentViewController.view;
        host.subviews = @[view];
        _operationsPopover.contentSize = view.frame.size;
    }
}

- (void)refreshOperations {
    _operationsButton.title = _active.count ? [NSString stringWithFormat:@" %lu", (unsigned long)_active.count] : @"";
    [self refreshHistory];
    if (!_active.count) { [_panel orderOut:nil]; _panel.contentView = nil; }
    else if (_panel.visible) [self presentPanel];
}
