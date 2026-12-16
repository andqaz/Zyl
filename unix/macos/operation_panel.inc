// Плавающее окно очереди AppKit. Положение задаётся углом рабочей
// области, поэтому изменение числа карточек не отрывает окно от края.
// Координаты на диске не хранятся и не зависят от масштаба Retina.
@interface ZylOperationPanel : NSPanel
/// Создаёт системную рамку с тенью и без видимой панели заголовка.
- (instancetype)initOnScreen:(NSScreen *)screen;
/// Подгоняет окно под список и сохраняет привязку при обновлении очереди.
- (void)fitSize:(NSSize)size;
/// Подключает жест ко всей верхней полосе, сохраняя обычные нажатия кнопок.
@property(nonatomic, weak) NSView *dragHeader;
/// Область со стрелками принимает тот же жест, что и заголовок.
@property(nonatomic, weak) NSButton *moveHandle;
/// Переносит панель по часовой стрелке при активации с клавиатуры.
- (void)nextCorner:(id)sender;
@end

@implementation ZylOperationPanel {
    NSTimer *_flight;
    __weak NSScreen *_destination;
    BOOL _dragging;
    NSPoint _grabFromTopLeft;
    NSInteger _corner;
}

- (instancetype)initOnScreen:(NSScreen *)screen {
    self = [super initWithContentRect:NSMakeRect(0, 0, 396, 160)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskFullSizeContentView | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO screen:screen];
    if (self) {
        self.titleVisibility = NSWindowTitleHidden;
        self.titlebarAppearsTransparent = YES;
        self.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
        for (NSInteger button = NSWindowCloseButton; button <= NSWindowZoomButton; button++)
            [self standardWindowButton:button].hidden = YES;
        self.releasedWhenClosed = NO;
        self.hidesOnDeactivate = NO;
        self.movable = NO;
        self.hasShadow = YES;
        self.opaque = NO;
        self.backgroundColor = NSColor.clearColor;
        NSNumber *stored = [NSUserDefaults.standardUserDefaults objectForKey:@"OperationCorner"];
        _corner = stored ? (stored.integerValue & 3) : 1;
        _destination = screen;
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(screenLayoutChanged:)
            name:NSApplicationDidChangeScreenParametersNotification object:nil];
    }
    return self;
}

- (NSRect)targetFrame:(NSSize)size screen:(NSScreen *)screen {
    NSRect area = screen.visibleFrame;
    const CGFloat inset = 12;
    return NSMakeRect((_corner & 1) ? NSMaxX(area) - inset - size.width : NSMinX(area) + inset,
                      (_corner & 2) ? NSMinY(area) + inset : NSMaxY(area) - inset - size.height,
                      size.width, size.height);
}

- (void)fitSize:(NSSize)size {
    if (_dragging) {
        // Смена числа задач не должна сдвигать заголовок под мышью.
        NSRect frame = self.frame;
        frame.origin.y = NSMaxY(frame) - size.height;
        frame.size = size;
        [self setFrame:frame display:NO];
        return;
    }
    if (_flight.valid && NSEqualSizes(size, self.frame.size)) return;
    [_flight invalidate];
    NSScreen *screen = _destination ?: self.screen ?: NSScreen.mainScreen;
    [self setFrame:[self targetFrame:size screen:screen] display:NO];
    _destination = nil;
}

- (void)screenLayoutChanged:(NSNotification *)note {
    _dragging = NO;
    [_flight invalidate];
    _destination = nil;
    if (self.visible) [self fitSize:self.frame.size];
}

- (void)chooseCorner:(NSInteger)corner screen:(NSScreen *)screen {
    if (corner < 0 || corner > 3 || !screen) return;
    [_flight invalidate];
    _corner = corner;
    _destination = screen;
    [NSUserDefaults.standardUserDefaults setInteger:corner forKey:@"OperationCorner"];
    NSPoint start = self.frame.origin;
    NSPoint end = [self targetFrame:self.frame.size screen:screen].origin;
    if (NSEqualPoints(start, end) || NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion) {
        [self fitSize:self.frame.size];
        return;
    }
    NSTimeInterval began = NSProcessInfo.processInfo.systemUptime;
    __weak ZylOperationPanel *panel = self;
    _flight = [NSTimer timerWithTimeInterval:1.0/60 repeats:YES block:^(NSTimer *timer) {
        ZylOperationPanel *window = panel;
        if (!window.visible) { [timer invalidate]; return; }
        CGFloat t = MIN(1, (NSProcessInfo.processInfo.systemUptime - began) / 0.22);
        CGFloat eased = 1 - (1-t)*(1-t)*(1-t);
        [window setFrameOrigin:NSMakePoint(round(start.x + (end.x-start.x)*eased),
                                          round(start.y + (end.y-start.y)*eased))];
        if (t >= 1) {
            [timer invalidate];
            [window fitSize:window.frame.size];
        }
    }];
    [NSRunLoop.mainRunLoop addTimer:_flight forMode:NSRunLoopCommonModes];
}

- (void)orderOut:(id)sender {
    _dragging = NO;
    [_flight invalidate];
    [super orderOut:sender];
}

- (void)nextCorner:(id)sender {
    const NSInteger next[] = {1, 3, 0, 2};
    [self chooseCorner:next[_corner] screen:self.screen];
}

- (BOOL)canDragAtEvent:(NSEvent *)event {
    NSView *viewHeader = self.dragHeader;
    if (!viewHeader) return NO;
    NSRect header = [viewHeader convertRect:viewHeader.bounds toView:nil];
    if (event.locationInWindow.y < NSMinY(header) - 4) return NO;
    NSView *hit = [self.contentView.superview hitTest:event.locationInWindow];
    for (NSView *view = hit; view; view = view.superview)
        if ([view isKindOfClass:NSButton.class]) return view == self.moveHandle;
    return YES;
}

// События отслеживает само окно, так как при обновлении очереди
// представление заголовка может смениться до отпускания мыши.
- (void)sendEvent:(NSEvent *)event {
    if (event.type == NSEventTypeLeftMouseDown && [self canDragAtEvent:event]) {
        [_flight invalidate];
        _destination = nil;
        _dragging = YES;
        _grabFromTopLeft = NSMakePoint(event.locationInWindow.x, self.frame.size.height - event.locationInWindow.y);
        return;
    }
    if (!_dragging || (event.type != NSEventTypeLeftMouseDragged && event.type != NSEventTypeLeftMouseUp)) {
        [super sendEvent:event];
        return;
    }
    NSPoint cursor = [self convertPointToScreen:event.locationInWindow];
    [self setFrameTopLeftPoint:NSMakePoint(cursor.x - _grabFromTopLeft.x, cursor.y + _grabFromTopLeft.y)];
    if (event.type != NSEventTypeLeftMouseUp) return;

    _dragging = NO;
    NSScreen *screen = self.screen ?: NSScreen.mainScreen;
    NSRect area = screen.visibleFrame, frame = self.frame;
    // При одинаковых отступах ближайший угол определяется центром окна.
    NSInteger corner = (NSMidX(frame) >= NSMidX(area) ? 1 : 0) | (NSMidY(frame) < NSMidY(area) ? 2 : 0);
    [self chooseCorner:corner screen:screen];
}
@end
