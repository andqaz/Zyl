// Состояние одной фоновой задачи. Владеет каналом ядра и временным
// манифестом до последнего повтора. Пароль не записывается в историю.
@interface ZylOperation : NSObject {
@public
    ZylTask task;
    ZylQueue manifest;
}
@property(copy) NSString *mode, *source, *target, *member, *name, *failure, *level;
@property(copy) NSString *destinationFolder;
@property(strong) NSDate *date;
@property(weak) NSWindow *prompt;
@property(copy) NSString *queuedPassword;
@property(copy) NSDictionary<NSString *, NSString *> *packSettings;
@property ZylTask *linked;
@property(strong) dispatch_source_t exitSource;
@property BOOL finished, cancelled, waiting, changing, started;
@property NSTimeInterval began, pausedAt, suspended, duration;
- (void)start:(NSString *)password;
- (void)pauseOrResume;
- (void)cancel;
- (NSTimeInterval)elapsed;
- (void)finish;
- (void)stopObservingExit;
@end

@implementation ZylOperation
- (instancetype)init {
    if ((self = [super init])) {
        task.input = -1;
        task.percent = -1;
        _date = NSDate.date;
    }
    return self;
}

- (void)start:(NSString *)password {
    _failure = nil;
    _waiting = _changing = NO;
    _started = YES;
    _began = NSProcessInfo.processInfo.systemUptime;
    _pausedAt = _suspended = 0;
    NSString *path = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent
                      stringByAppendingPathComponent:@"zyl"];
    NSString *previous = @(getenv("ZYL_LEVEL"));
    if (_level) setenv("ZYL_LEVEL", _level.UTF8String, 1);
    NSMutableDictionary *saved = [NSMutableDictionary dictionary];
    for (NSString *key in _packSettings) {
        const char *value = getenv(key.UTF8String);
        if (value) saved[key] = @(value);
        setenv(key.UTF8String, _packSettings[key].UTF8String, 1);
    }
    int code = zyl_start(&task, path.fileSystemRepresentation, _mode.UTF8String,
                         _source.fileSystemRepresentation, _target.fileSystemRepresentation,
                         _member.UTF8String, (password ?: @"").UTF8String);
    // При отказе в создании рабочей папки упаковку нужно повторить
    // с тем же шифрованием. Секрет не должен попасть в историю.
    if (![_mode hasPrefix:@"pack"]) _queuedPassword = nil;
    for (NSString *key in _packSettings) {
        if (saved[key]) setenv(key.UTF8String, [saved[key] UTF8String], 1);
        else unsetenv(key.UTF8String);
    }
    if (_level) setenv("ZYL_LEVEL", previous.UTF8String, 1);
    if (code) _failure = @(strerror(code));
}

- (NSTimeInterval)elapsed {
    if (_finished || !_started) return _duration;
    return MAX(0, (_pausedAt ?: NSProcessInfo.processInfo.systemUptime) - _began - _suspended);
}

- (void)pauseOrResume {
    if (!task.pid || _cancelled || _changing || _waiting || task.finalizing) return;
    _changing = YES;
    dprintf(_linked ? _linked->input : task.input, "%s\n", task.paused ? "RESUME" : "PAUSE");
}

- (void)cancel {
    if (_finished) return;
    _cancelled = YES;
    _queuedPassword = nil;
    if (_prompt.sheetParent) [_prompt.sheetParent endSheet:_prompt returnCode:NSModalResponseCancel];
    if (_linked) zyl_cancel(_linked);
    else if (task.pid) zyl_cancel(&task);
}

- (void)stopObservingExit {
    if (!_exitSource) return;
    dispatch_source_cancel(_exitSource);
    _exitSource = nil;
}

- (void)finish {
    _queuedPassword = nil;
    [self stopObservingExit];
    _duration = self.elapsed;
    _linked = NULL;
    _finished = YES;
    _waiting = NO;
    zyl_clear(&manifest);
    zyl_dispose(&task);
}
- (void)dealloc {
    if (_exitSource) dispatch_source_cancel(_exitSource);
    zyl_clear(&manifest);
    zyl_dispose(&task);
}
@end
