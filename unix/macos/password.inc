// Поле пароля AppKit переключает защищённый и обычный редакторы с сохранением
// введённого текста. Значение используется только для текущей операции.
@interface ZylSecret : NSStackView
@property(nonatomic, strong) NSSecureTextField *secure;
@property(nonatomic, strong) NSTextField *plain;
@property(nonatomic, strong) NSButton *eye;
@property(nonatomic, copy) NSString *stringValue;
@property(nonatomic, copy) NSString *placeholderString;
@property(nonatomic) BOOL enabled;
@end
@implementation ZylSecret
- (instancetype)initWithFrame:(NSRect)frame {
  if ((self = [super initWithFrame:frame])) {
    _secure = [NSSecureTextField new];
    _plain = [NSTextField new];
    _plain.hidden = YES;
    _eye = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"eye"
                                               accessibilityDescription:nil]
                              target:self
                              action:@selector(reveal:)];
    _eye.bordered = NO;
    self.spacing = 4;
    for (NSView *v in @[ _secure, _plain, _eye ])
      [self addArrangedSubview:v];
  }
  return self;
}
- (void)reveal:(id)sender {
  NSString *value = self.stringValue;
  BOOL show = self.plain.hidden;
  self.plain.hidden = !show;
  self.secure.hidden = show;
  self.stringValue = value;
  self.eye.image =
      [NSImage imageWithSystemSymbolName:show ? @"eye.slash" : @"eye"
                accessibilityDescription:nil];
  [self.window makeFirstResponder:show ? self.plain : self.secure];
}
- (NSString *)stringValue {
  return self.plain.hidden ? self.secure.stringValue : self.plain.stringValue;
}
- (void)setStringValue:(NSString *)v {
  self.secure.stringValue = self.secure.hidden ? @"" : v;
  self.plain.stringValue = self.plain.hidden ? @"" : v;
}
- (void)setEnabled:(BOOL)v {
  _enabled = v;
  self.secure.enabled = v;
  self.plain.enabled = v;
  self.eye.enabled = v;
}
- (void)setPlaceholderString:(NSString *)v {
  _placeholderString = [v copy];
  self.secure.placeholderString = v;
  self.plain.placeholderString = v;
}
@end
