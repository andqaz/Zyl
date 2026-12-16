// Область значка в первой колонке. Показывает системный флажок при наведении
// и передаёт изменения обычному выделению NSTableView без хранения номеров строк.
@interface ZylRowCheck : NSButton
@end

@implementation ZylRowCheck
// NSTableView может забрать первый щелчок у вложенного контрола и снять
// остальное выделение. Отправляем действие только при отпускании внутри кнопки.
- (void)mouseDown:(NSEvent *)event {
    NSWindow *window = self.window;
    [self highlight:YES];
    BOOL inside = NO;
    do {
        event = [window nextEventMatchingMask:NSEventMaskLeftMouseDragged | NSEventMaskLeftMouseUp];
        inside = event && self.window == window && NSPointInRect([self convertPoint:event.locationInWindow
            fromView:nil], self.bounds);
        [self highlight:inside];
    } while (event && event.type == NSEventTypeLeftMouseDragged);
    [self highlight:NO];
    if (inside && self.enabled) [self sendAction:self.action to:self.target];
}
@end

@interface ZylSelectionIcon : NSView
@property(nonatomic, readonly) NSImageView *icon;
@property(nonatomic, readonly) NSButton *check;
/// Привязывает переиспользованную ячейку к текущему представлению каталога.
- (void)configureForTable:(NSTableView *)table row:(NSInteger)row name:(NSString *)name;
/// Синхронизирует видимое состояние с выделением мышью и клавиатурой.
- (void)showSelected:(BOOL)selected;
@end

@implementation ZylSelectionIcon {
    __weak NSTableView *_table;
    BOOL _hovered;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _icon = [NSImageView new];
        _icon.imageScaling = NSImageScaleProportionallyUpOrDown;
        _check = [ZylRowCheck checkboxWithTitle:@"" target:self action:@selector(toggleRow:)];
        _check.hidden = YES;
        for (NSView *view in @[_icon, _check]) {
            view.translatesAutoresizingMaskIntoConstraints = NO;
            [self addSubview:view];
            [view.centerXAnchor constraintEqualToAnchor:self.centerXAnchor].active = YES;
            [view.centerYAnchor constraintEqualToAnchor:self.centerYAnchor].active = YES;
        }
        [_icon.widthAnchor constraintEqualToConstant:16].active = YES;
        [_icon.heightAnchor constraintEqualToConstant:16].active = YES;
        [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
            options:NSTrackingInVisibleRect | NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow
            owner:self userInfo:nil]];
    }
    return self;
}

- (void)configureForTable:(NSTableView *)table row:(NSInteger)row name:(NSString *)name {
    _table = table;
    _hovered = NO;
    _check.accessibilityLabel = name;
    [self showSelected:table && [table isRowSelected:row]];
}

- (void)showSelected:(BOOL)selected {
    _check.state = selected ? NSControlStateValueOn : NSControlStateValueOff;
    _check.hidden = !selected && !_hovered;
    _icon.hidden = !_check.hidden;
}

- (void)mouseEntered:(NSEvent *)event {
    _hovered = _table != nil;
    [self showSelected:_check.state == NSControlStateValueOn];
}

- (void)mouseExited:(NSEvent *)event {
    _hovered = NO;
    [self showSelected:_check.state == NSControlStateValueOn];
}

- (void)toggleRow:(NSButton *)sender {
    NSTableView *table = _table;
    NSInteger row = [table rowForView:self];
    if (!table || row < 0 || row >= table.numberOfRows) return;
    if ([table isRowSelected:row])
        [table deselectRow:row];
    else
        [table selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:YES];
    [self showSelected:[table isRowSelected:row]];
}
@end
