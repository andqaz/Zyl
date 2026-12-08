// Рисует подсказку и зоны поверх нативной таблицы. Внутреннее перетаскивание
// строк использует механизм файловых обещаний Finder.
@interface ZylTable : NSTableView
@property(nonatomic, copy) NSString *leftText, *rightText;
@property(nonatomic) BOOL dropActive, splitDrop, documentOpen;
@property(nonatomic) CGFloat dropX;
@property(nonatomic, weak) NSView *welcomePanel;
@end
@implementation ZylTable

- (void)setDropActive:(BOOL)active {
    _dropActive = active;
    self.welcomePanel.hidden = active || self.documentOpen;
}

- (void)setDocumentOpen:(BOOL)open {
    _documentOpen = open;
    self.welcomePanel.hidden = open || self.dropActive;
    self.usesAlternatingRowBackgroundColors = open;
}

- (NSMenu *)menuForEvent:(NSEvent *)event {
    NSInteger row = [self rowAtPoint:[self convertPoint:event.locationInWindow fromView:nil]];
    if (row >= 0 && ![self.selectedRowIndexes containsIndex:row])
        [self selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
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
