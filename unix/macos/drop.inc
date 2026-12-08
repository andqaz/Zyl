// Рисует подсказку и зоны поверх нативной таблицы. Внутреннее перетаскивание
// строк использует механизм файловых обещаний Finder.
@interface ZylTable : NSTableView
@property(nonatomic, copy) NSString *heading, *welcome, *leftText, *rightText;
@property(nonatomic) BOOL dropActive, splitDrop, documentOpen;
@property(nonatomic) CGFloat dropX;
@end
@implementation ZylTable

- (NSMenu *)menuForEvent:(NSEvent *)event {
    NSInteger row = [self rowAtPoint:[self convertPoint:event.locationInWindow fromView:nil]];
    if (row >= 0 && ![self.selectedRowIndexes containsIndex:row])
        [self selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
    return [super menuForEvent:event];
}

- (void)drawRect:(NSRect)dirty {
    [super drawRect:dirty];
    NSRect bounds = self.visibleRect;
    if (!self.dropActive && (self.documentOpen || !self.welcome.length))
        return;
    NSInteger count = self.dropActive && self.splitDrop ? 2 : 1;
    for (NSInteger i = 0; i < count; i++) {
        NSRect area = bounds;
        area.size.width /= count;
        area.origin.x += i * area.size.width;
        area = NSInsetRect(area, 7, 7);
        NSString *label = self.welcome;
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
        if (!self.dropActive) {
            NSImage *logo = NSApp.applicationIconImage;
            [logo drawInRect:NSMakeRect(NSMidX(area) - 32, NSMidY(area) - 80, 64, 64)
                      fromRect:NSZeroRect
                     operation:NSCompositingOperationSourceOver
                      fraction:1
                respectFlipped:YES
                         hints:nil];
            NSDictionary *headingStyle = @{
                NSFontAttributeName : [NSFont boldSystemFontOfSize:20],
                NSForegroundColorAttributeName : NSColor.labelColor
            };
            NSSize titleSize = [self.heading sizeWithAttributes:headingStyle];
            [self.heading drawAtPoint:NSMakePoint(NSMidX(area) - titleSize.width / 2, NSMidY(area) - 8)
                       withAttributes:headingStyle];
            area.origin.y += 36;
        }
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
