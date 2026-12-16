// Текстовый предпросмотр AppKit с отдельным выбором кодировки документа.
// Исходные байты доступны только до смены выделения. Данные не записываются.
@interface ZylTextPreview : NSView
@property(strong) NSTextView *text;
@property(strong) NSPopUpButton *encoding;
@property(strong) NSData *bytes;
@property(copy) NSString *automatic;
@property(copy) NSString *unavailable;
@property NSStringEncoding detected;
- (void)loadURL:(NSURL *)url words:(NSDictionary *)words;
@end

@implementation ZylTextPreview
- (void)loadURL:(NSURL *)url words:(NSDictionary *)words {
    _automatic = words[@"AutoEncoding"];
    _unavailable = words[@"PreviewUnavailable"];
    NSScrollView *scroll = [NSTextView scrollableTextView];
    _text = scroll.documentView;
    _text.editable = NO;
    _text.richText = NO;
    _text.font = [NSFont monospacedSystemFontOfSize:NSFont.smallSystemFontSize weight:NSFontWeightRegular];
    _text.textContainerInset = NSMakeSize(6, 8);
    _text.automaticLinkDetectionEnabled = NO;
    _encoding = [NSPopUpButton new];
    _encoding.target = self;
    _encoding.action = @selector(decode:);
    [_encoding setAccessibilityLabel:words[@"Encoding"]];
    _encoding.toolTip = words[@"Encoding"];
    [_encoding addItemWithTitle:_automatic];
    for (NSString *name in @[@"UTF-8", @"UTF-16LE", @"UTF-16BE", @"Windows-1251", @"CP866", @"KOI8-R",
                              @"Windows-1252", @"ISO-8859-1", @"Windows-1250", @"Shift_JIS", @"GB18030", @"Big5", @"EUC-KR"]) {
        CFStringEncoding code = CFStringConvertIANACharSetNameToEncoding((__bridge CFStringRef)name);
        if (code == kCFStringEncodingInvalidId) continue;
        [_encoding addItemWithTitle:name];
        _encoding.lastItem.representedObject = @(CFStringConvertEncodingToNSStringEncoding(code));
    }
    _encoding.enabled = NO;
    for (NSView *view in @[scroll, _encoding]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:view];
        [view.leadingAnchor constraintEqualToAnchor:self.leadingAnchor].active = YES;
        [view.trailingAnchor constraintEqualToAnchor:self.trailingAnchor].active = YES;
    }
    [scroll.topAnchor constraintEqualToAnchor:self.topAnchor].active = YES;
    [_encoding.topAnchor constraintEqualToSystemSpacingBelowAnchor:scroll.bottomAnchor multiplier:1].active = YES;
    [_encoding.bottomAnchor constraintEqualToAnchor:self.bottomAnchor].active = YES;

    __weak ZylTextPreview *owner = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        NSFileHandle *file = [NSFileHandle fileHandleForReadingFromURL:url error:&error];
        NSData *data = [file readDataUpToLength:(2 << 20) + 1 error:&error];
        [file closeAndReturnError:nil];
        NSString *failure = data.length > (2 << 20) ? words[@"PreviewLimit"] : error.localizedDescription;
        NSStringEncoding detected = NSUTF8StringEncoding;
        if (data && !failure) {
            const unsigned char *b = data.bytes;
            if (data.length >= 2 && ((b[0] == 255 && b[1] == 254) || (b[0] == 254 && b[1] == 255)))
                detected = NSUTF16StringEncoding;
            else if (![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]) {
                detected = [NSString stringEncodingForData:data encodingOptions:@{
                    NSStringEncodingDetectionSuggestedEncodingsKey: @[@(NSWindowsCP1251StringEncoding),
                        @(NSWindowsCP1252StringEncoding), @(NSShiftJISStringEncoding)]
                } convertedString:NULL usedLossyConversion:NULL];
                if (!detected) detected = NSWindowsCP1252StringEncoding;
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            ZylTextPreview *view = owner;
            if (!view) return;
            if (!data || failure) { view.text.string = failure ?: view.unavailable; return; }
            view.bytes = data;
            view.detected = detected;
            CFStringEncoding code = CFStringConvertNSStringEncodingToEncoding(detected);
            NSString *name = (__bridge NSString *)CFStringConvertEncodingToIANACharSetName(code);
            if (name.length) [view.encoding itemAtIndex:0].title = [NSString stringWithFormat:@"%@ (%@)", view.automatic, name.uppercaseString];
            view.encoding.enabled = YES;
            [view decode:nil];
        });
    });
}

- (void)decode:(id)sender {
    NSStringEncoding code = [_encoding.selectedItem.representedObject unsignedIntegerValue] ?: _detected;
    NSString *value = [[NSString alloc] initWithData:_bytes encoding:code];
    if ([value hasPrefix:@"\uFEFF"]) value = [value substringFromIndex:1];
    _text.string = value ?: _unavailable;
    [_text scrollRangeToVisible:NSMakeRange(0, 0)];
}
@end
