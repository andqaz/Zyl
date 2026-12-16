// Запоминает ширину раскрытых панелей в точках AppKit. При восстановлении
// оставляет таблице место даже на экране меньшего размера.
- (void)savePanelWidths {
    if (!_layoutReady || _quick || !_window.contentViewController) return;
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    NSArray *items = _split.splitViewItems;
    for (NSNumber *index in @[@0, @2]) {
        NSSplitViewItem *item = items[index.integerValue];
        CGFloat width = NSWidth(item.viewController.view.frame);
        if (!item.collapsed && width >= item.minimumThickness && width <= item.maximumThickness)
            [defaults setDouble:width forKey:index.integerValue ? @"InspectorWidth" : @"SidebarWidth"];
    }
}

- (void)restorePanelWidths {
    NSSplitView *view = _split.splitView;
    [_window.contentView layoutSubtreeIfNeeded];
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    NSSplitViewItem *left = _split.splitViewItems.firstObject;
    CGFloat a = [defaults doubleForKey:@"SidebarWidth"] ?: 204;
    CGFloat b = [defaults doubleForKey:@"InspectorWidth"] ?: 274;
    CGFloat available = NSWidth(view.bounds) - 2 * view.dividerThickness - _split.splitViewItems[1].minimumThickness;
    a = MAX(left.minimumThickness, MIN(MIN(a, left.maximumThickness), available - _inspector.minimumThickness));
    b = MAX(_inspector.minimumThickness, MIN(MIN(b, _inspector.maximumThickness), available - a));
    if (!left.collapsed) [view setPosition:a ofDividerAtIndex:0];
    if (!_inspector.collapsed) {
        // В Liquid Glass граница инспектора может перекрываться разделителем.
        // Сверяем фактическую ширину, чтобы исключить накопление смещения.
        CGFloat position = NSWidth(view.bounds) - b;
        [view setPosition:position ofDividerAtIndex:1];
        [_window.contentView layoutSubtreeIfNeeded];
        CGFloat delta = NSWidth(_inspector.viewController.view.frame) - b;
        if (fabs(delta) >= 0.5) [view setPosition:position + delta ofDividerAtIndex:1];
    }
    _layoutReady = YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(panelsResized:)
        name:NSSplitViewDidResizeSubviewsNotification object:view];
}

- (void)panelsResized:(NSNotification *)notification {
    if (NSApp.currentEvent.type == NSEventTypeLeftMouseDragged ||
        NSApp.currentEvent.type == NSEventTypeLeftMouseUp) [self savePanelWidths];
}
