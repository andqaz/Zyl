// Рисует подсказку и зоны поверх нативной таблицы. Внутреннее перетаскивание
// строк использует механизм файловых обещаний Finder.
@interface ZylTable : NSTableView
@property(nonatomic, copy) void (^previewSelection)(void);
@property(nonatomic, copy) BOOL (^fileCommand)(NSString *, BOOL);
@property(nonatomic, copy) NSString *leftText, *rightText;
@property(nonatomic) BOOL dropActive, splitDrop;
@property(nonatomic) CGFloat dropX;
@end
@implementation ZylTable
// Стандартные команды попадают сюда только при фокусе таблицы.
// В текстовых полях остаётся штатный редактор AppKit.
- (void)copy:(id)sender { if (_fileCommand) _fileCommand(@"copy", YES); }
- (void)cut:(id)sender { if (_fileCommand) _fileCommand(@"cut", YES); }
- (void)paste:(id)sender { if (_fileCommand) _fileCommand(@"paste", YES); }
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (item.action == @selector(copy:) || item.action == @selector(cut:) || item.action == @selector(paste:))
        return _fileCommand && _fileCommand([NSStringFromSelector(item.action) componentsSeparatedByString:@":"].firstObject, NO);
    return [super validateMenuItem:item];
}
// Флажок должен получить первый щелчок до обычного выделения строки таблицей.
- (BOOL)validateProposedFirstResponder:(NSResponder *)responder forEvent:(NSEvent *)event {
    if ([responder isKindOfClass:NSButton.class] &&
        [[(NSButton *)responder superview] isKindOfClass:ZylSelectionIcon.class]) return YES;
    return [super validateProposedFirstResponder:responder forEvent:event];
}

- (void)keyDown:(NSEvent *)event {
    NSEventModifierFlags modifiers = event.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask;
    if (modifiers == (NSEventModifierFlagCommand | NSEventModifierFlagOption) &&
        [event.charactersIgnoringModifiers.lowercaseString isEqual:@"v"] &&
        _fileCommand && _fileCommand(@"moveHere", !event.isARepeat)) return;
    if ([event.charactersIgnoringModifiers isEqual:@" "] &&
        !(event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption))) {
        if (!event.isARepeat && self.previewSelection) self.previewSelection();
        return;
    }
    [super keyDown:event];
}


- (NSMenu *)menuForEvent:(NSEvent *)event {
    NSInteger row = [self rowAtPoint:[self convertPoint:event.locationInWindow fromView:nil]];
    if (row >= 0 && ![self.selectedRowIndexes containsIndex:row])
        [self selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
    if (row < 0) [self deselectAll:nil];
    return [super menuForEvent:event];
}

- (void)drawRect:(NSRect)dirty {
    [super drawRect:dirty];
    NSRect bounds = self.visibleRect;
    if (!self.dropActive)
        return;
    NSInteger count = self.dropActive && self.splitDrop ? 2 : 1;
    for (NSInteger i = 0; i < count; i++) {
        NSRect area = bounds;
        area.size.width /= count;
        area.origin.x += i * area.size.width;
        area = NSInsetRect(area, 7, 7);
        NSString *label = self.rightText;
        if (self.dropActive) {
            label = count == 2 && i == 0 ? self.leftText : self.rightText;
            NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:area xRadius:8 yRadius:8];
            CGFloat dash[] = {6, 4};
            [path setLineDash:dash count:2 phase:0];
            [[NSColor.controlAccentColor
                colorWithAlphaComponent:NSPointInRect(NSMakePoint(self.dropX, NSMidY(area)), area) ? .18
                                                                                                   : .07]
                setFill];
            [path fill];
            [NSColor.controlAccentColor setStroke];
            [path stroke];
        }
        NSDictionary *attrs = @{
            NSFontAttributeName : [NSFont systemFontOfSize:14 weight:NSFontWeightMedium],
            NSForegroundColorAttributeName : NSColor.labelColor
        };
        NSSize s = [label sizeWithAttributes:attrs];
        [label drawAtPoint:NSMakePoint(NSMidX(area) - s.width / 2, NSMidY(area) - s.height / 2)
            withAttributes:attrs];
    }
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    self.dropActive = NO;
    [self setNeedsDisplay:YES];
    [super draggingExited:sender];
}

- (void)concludeDragOperation:(id<NSDraggingInfo>)sender {
    self.dropActive = NO;
    [self setNeedsDisplay:YES];
    [super concludeDragOperation:sender];
}

@end
