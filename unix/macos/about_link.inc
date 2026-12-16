// Ссылка панели «О программе». AppKit управляет фокусом и нажатием,
// а область курсора ограничена размерами отдельной кнопки.
@interface ZylAboutLink : NSButton
@property(nonatomic, copy, readonly) NSURL *destination;
/// Создаёт ссылку с локализованной подписью и адресом для системного браузера.
- (instancetype)initWithTitle:(NSString *)title destination:(NSURL *)destination;
@end

@implementation ZylAboutLink
- (instancetype)initWithTitle:(NSString *)title destination:(NSURL *)destination {
    self = [super initWithFrame:NSZeroRect];
    if (self) {
        _destination = [destination copy];
        self.bordered = NO;
        self.attributedTitle = [[NSAttributedString alloc] initWithString:title attributes:@{
            NSFontAttributeName: [NSFont systemFontOfSize:12],
            NSForegroundColorAttributeName: NSColor.linkColor
        }];
        self.target = self;
        self.action = @selector(openLink:);
        self.accessibilityRole = NSAccessibilityLinkRole;
        self.accessibilityLabel = title;
    }
    return self;
}

- (void)resetCursorRects {
    [super resetCursorRects];
    [self addCursorRect:self.visibleRect cursor:NSCursor.pointingHandCursor];
}

- (void)openLink:(id)sender {
    if (![NSWorkspace.sharedWorkspace openURL:self.destination]) NSBeep();
}
@end
