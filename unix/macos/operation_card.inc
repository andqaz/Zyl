// Карточка одной операции для NSPopover и плавающей панели.
// Оба представления читают состояние из одного экземпляра ZylOperation.
// В неактивном NSPanel рисуем полосу сразу в её размере. Масштабирование
// NSLevelIndicator обрезает верхнюю кромку его внутренних слоёв на Retina.
@interface ZylProgressTrack : NSView
@property(nonatomic) NSInteger percent;
@end

@implementation ZylProgressTrack
- (void)setPercent:(NSInteger)value {
    if (_percent == value) return;
    _percent = value;
    [self setAccessibilityValue:@(value)];
    self.needsDisplay = YES;
}

- (void)drawRect:(NSRect)dirtyRect {
    NSRect rect = self.bounds;
    CGFloat radius = NSHeight(rect) / 2;
    NSBezierPath *track = [NSBezierPath bezierPathWithRoundedRect:rect xRadius:radius yRadius:radius];
    [NSColor.separatorColor setFill];
    [track fill];
    if (_percent <= 0) return;
    [track addClip];
    rect.size.width *= _percent / 100.0;
    [NSColor.controlAccentColor setFill];
    [[NSBezierPath bezierPathWithRoundedRect:rect xRadius:MIN(radius, NSWidth(rect) / 2) yRadius:radius] fill];
}
@end

@interface ZylOperationCard : NSStackView
@property(strong) ZylOperation *operation;
@property(strong) NSTextField *actionLabel, *timing, *percent;
@property(strong) NSProgressIndicator *bar;
@property(strong) ZylProgressTrack *track;
@property BOOL floating;
@property(strong) NSButton *pauseButton, *cancelButton;
@property(copy) NSString *(^word)(NSString *);
@property(copy) void (^dismiss)(ZylOperation *);
@property(copy) void (^retry)(ZylOperation *);
- (void)configure;
- (void)refresh;
@end

static NSString *ZylClock(NSTimeInterval elapsed) {
    NSInteger seconds = (NSInteger)elapsed;
    return [NSString stringWithFormat:@"%02ld:%02ld", (long)(seconds / 60), (long)(seconds % 60)];
}

static const CGFloat ZylTrackHeight = 6;

@implementation ZylOperationCard
- (void)showDestination:(id)sender {
    if (![NSWorkspace.sharedWorkspace selectFile:nil inFileViewerRootedAtPath:_operation.destinationFolder])
        NSBeep();
}

- (NSButton *)button:(NSString *)symbol label:(NSString *)label action:(SEL)action {
    NSButton *button = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:symbol
        accessibilityDescription:label] target:self action:action];
    button.toolTip = label;
    button.bezelStyle = NSBezelStyleAccessoryBarAction;
    return button;
}

- (void)pause:(id)sender { [_operation pauseOrResume]; }
- (void)retryJob:(id)sender { _retry(_operation); }
- (void)remove:(id)sender {
    if (_operation.finished) _dismiss(_operation);
    else [_operation cancel];
}

- (void)configure {
    self.orientation = NSUserInterfaceLayoutOrientationVertical;
    self.alignment = NSLayoutAttributeLeading;
    ZylOperation *op = _operation;
    const ZylFormat *format = zylFormatForPath(op.name.UTF8String);
    NSImageView *icon = [NSImageView new];
    icon.image = format ? [NSImage imageNamed:@(format->asset)]
                        : [NSWorkspace.sharedWorkspace iconForFile:NSBundle.mainBundle.bundlePath];
    icon.imageScaling = NSImageScaleProportionallyUpOrDown;
    [icon.widthAnchor constraintEqualToConstant:38].active = YES;
    [icon.heightAnchor constraintEqualToConstant:38].active = YES;
    NSTextField *name = [NSTextField labelWithString:op.name];
    name.font = [NSFont preferredFontForTextStyle:NSFontTextStyleHeadline options:@{}];
    name.lineBreakMode = NSLineBreakByTruncatingMiddle;
    name.toolTip = op.name;
    _actionLabel = [NSTextField labelWithString:@""];
    _actionLabel.lineBreakMode = NSLineBreakByTruncatingTail;
    _actionLabel.textColor = NSColor.secondaryLabelColor;
    NSStackView *title = [NSStackView stackViewWithViews:@[name, _actionLabel]];
    title.orientation = NSUserInterfaceLayoutOrientationVertical;
    title.alignment = NSLayoutAttributeLeading;
    title.spacing = 2;
    for (NSTextField *text in @[name, _actionLabel]) {
        [text setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
        [text setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
        [text.widthAnchor constraintEqualToAnchor:title.widthAnchor].active = YES;
    }
    BOOL today = [NSCalendar.currentCalendar isDateInToday:op.date];
    NSTextField *stamp = [NSTextField labelWithString:[NSDateFormatter localizedStringFromDate:op.date
        dateStyle:today ? NSDateFormatterNoStyle : NSDateFormatterShortStyle timeStyle:NSDateFormatterShortStyle]];
    stamp.textColor = NSColor.secondaryLabelColor;
    NSStackView *header = [NSStackView stackViewWithViews:@[icon, title, stamp]];
    if (op.destinationFolder && (!op.finished || (!op.failure && !op.cancelled))) {
        NSButton *folder = [self button:@"folder" label:_word(@"OpenLocation") action:@selector(showDestination:)];
        folder.toolTip = op.destinationFolder;
        [header addArrangedSubview:folder];
    }
    [title setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [title setHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [title setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [stamp setContentHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
    [stamp setContentCompressionResistancePriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
    _bar = [NSProgressIndicator new];
    _bar.maxValue = 100;
    if (_floating && !op.finished) {
        _track = [ZylProgressTrack new];
        [_track setAccessibilityElement:YES];
        [_track setAccessibilityRole:NSAccessibilityProgressIndicatorRole];
        [_track setAccessibilityLabel:op.name];
        [_track setAccessibilityMinValue:@0];
        [_track setAccessibilityMaxValue:@100];
        [_track setAccessibilityValue:@0];
        [_track.heightAnchor constraintEqualToConstant:ZylTrackHeight].active = YES;
        _track.hidden = YES;
    }
    _bar.controlSize = NSControlSizeSmall;
    _timing = [NSTextField labelWithString:@""];
    _timing.lineBreakMode = NSLineBreakByTruncatingTail;
    [_timing setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_timing setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    _percent = [NSTextField labelWithString:@""];
    for (NSTextField *field in @[_timing, stamp, _actionLabel, _percent])
        field.font = [NSFont preferredFontForTextStyle:NSFontTextStyleCaption1 options:@{}];
    _pauseButton = [self button:@"pause.fill" label:_word(@"Pause") action:@selector(pause:)];
    _cancelButton = [self button:@"xmark" label:_word(op.finished ? @"DismissOperation" : @"HintCancelOne") action:@selector(remove:)];
    NSStackView *footer = [NSStackView stackViewWithViews:@[_timing, _percent, _pauseButton, _cancelButton]];
    if (op.finished) {
        if ((op.failure || op.cancelled) && op.source && !op.member && ![op.mode isEqual:@"pack-list"])
            [header addArrangedSubview:[self button:@"arrow.clockwise" label:_word(@"Retry") action:@selector(retryJob:)]];
        [header addArrangedSubview:_cancelButton];
    }
    for (NSView *view in @[header, _bar, footer]) {
        [self addArrangedSubview:view];
        [view.widthAnchor constraintEqualToAnchor:self.widthAnchor].active = YES;
    }
    if (_track) {
        [self insertArrangedSubview:_track atIndex:2];
        [_track.widthAnchor constraintEqualToAnchor:self.widthAnchor].active = YES;
        // Сохраняем 25 точек между заголовком и кнопками при смене индикатора.
        CGFloat gap = MAX(0, (25 - ZylTrackHeight) / 2);
        [self setCustomSpacing:gap afterView:header];
        [self setCustomSpacing:gap afterView:_track];
        [self setCustomSpacing:gap afterView:_bar];
        [_bar.heightAnchor constraintEqualToConstant:ZylTrackHeight].active = YES;
    }
    _bar.hidden = footer.hidden = op.finished;
    [self refresh];
}

- (void)refresh {
    ZylOperation *op = _operation;
    NSString *action = _word([op.mode isEqual:@"batch"] ? @"ToolSave" : [op.mode isEqual:@"hash"] ? @"Digest" : [op.mode isEqual:@"repair"] ? @"RepairZip" :
        [op.mode hasPrefix:@"pack"] ? @"Compression" :
        [op.mode isEqual:@"test"] ? @"TestArchive" : @"Extraction");
    if ([@[@"compare", @"manifest", @"audit", @"sync", @"convert"] containsObject:op.mode])
        action = [_word(op.mode) stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"…"]];
    if (op.finished) {
        NSString *result = _word(op.cancelled ? @"Cancelled" : op.failure ? @"Error" : @"Done");
        _actionLabel.stringValue = [NSString stringWithFormat:@"%@ · %@ · %@", action, result, ZylClock(op.duration)];
        _actionLabel.toolTip = op.failure;
        return;
    }
    BOOL paused = op->task.paused;
    NSString *state = op.cancelled ? @"Cancelling" : !op.started ? @"Queued" :
        op.waiting ? @"Waiting" : paused ? @"Paused" : op->task.finalizing ? @"Finishing" : nil;
    _actionLabel.stringValue = state ? [NSString stringWithFormat:@"%@ · %@", action, _word(state)] : action;
    int percent = MIN(99, op->task.percent);
    if (_track) {
        _track.hidden = percent < 0;
        _bar.hidden = percent >= 0;
        _track.percent = MAX(0, percent);
    }
    if (_bar.indeterminate && percent >= 0) [_bar stopAnimation:nil];
    _bar.indeterminate = percent < 0;
    if (percent >= 0) _bar.doubleValue = percent;
    else if (!paused && op.started) [_bar startAnimation:nil];
    else [_bar stopAnimation:nil];
    _percent.stringValue = percent < 0 ? @"" : [NSString stringWithFormat:@"%d %%", percent];
    NSTimeInterval seconds = op.elapsed;
    NSString *remaining = @"—";
    if (percent > 0 && seconds > 0 && !op->task.finalizing && !op.waiting && !op.cancelled)
        remaining = ZylClock(ceil(seconds * (100 - percent) / percent));
    _timing.stringValue = op.started ? [NSString stringWithFormat:@"%@ %@ · %@ %@",
        _word(@"Spent"), ZylClock(seconds), _word(@"Left"), remaining] : @"";
    _pauseButton.enabled = op->task.pid && !op.cancelled && !op.changing && !op.waiting && !op->task.finalizing;
    _pauseButton.toolTip = _word(paused ? @"Resume" : @"Pause");
    _pauseButton.image = [NSImage imageWithSystemSymbolName:paused ? @"play.fill" : @"pause.fill"
                                  accessibilityDescription:_pauseButton.toolTip];
    _cancelButton.enabled = !op.cancelled;
}
@end
