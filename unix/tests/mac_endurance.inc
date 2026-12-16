// Прогоняет очередь AppKit без перезапуска процесса. Каждая группа создаёт
// архивы, распаковывает их и сравнивает данные с исходным каталогом.
// После освобождения карточек фиксирует память и число открытых дескрипторов.
- (void)recordIdleResources:(NSInteger)round {
    struct task_vm_info stats = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&stats, &count) != KERN_SUCCESS) exit(140);
    int fds = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, NULL, 0);
    if (fds <= 0) exit(141);
    NSMutableData *buffer = [NSMutableData dataWithLength:fds];
    fds = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, buffer.mutableBytes, fds);
    if (fds <= 0) exit(141);
    NSLog(@"IDLE round=%ld footprint=%llu descriptors=%lu", (long)round,
          (unsigned long long)stats.phys_footprint, (unsigned long)(fds / sizeof(struct proc_fdinfo)));
}

- (void)checkEndurance {
    NSString *root = @(getenv("OP"));
    NSArray *formats = @[@"zip", @"7z", @"tar", @"tar.gz", @"tar.zst"];
    NSFileManager *manager = NSFileManager.defaultManager;
    NSString *input = [root stringByAppendingPathComponent:@"Original"];
    NSArray *names = @[@"Документ.txt", @"Құжат.bin", @"写真.csv"];
    if (![manager createDirectoryAtPath:input withIntermediateDirectories:NO attributes:nil error:nil]) exit(142);
    for (NSString *name in names) {
        NSMutableData *content = [NSMutableData dataWithLength:65536];
        arc4random_buf(content.mutableBytes, content.length);
        if (![content writeToFile:[input stringByAppendingPathComponent:name] atomically:YES]) exit(143);
    }
    setenv("ZYL_ROOT", "UseArchiveName", 1);
    NSInteger rounds = getenv("ENDURANCE_ROUNDS") ? [@(getenv("ENDURANCE_ROUNDS")) integerValue] : 10;
    if (rounds < 1 || rounds > 50) exit(150);
    NSMutableSet<NSString *> *expected = [NSMutableSet set];
    __block NSInteger round = 0;
    __block BOOL extracting = NO;
    [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *timer) {
        NSArray *active = [self valueForKey:@"active"];
        NSUInteger running = 0;
        for (ZylOperation *op in active) if (op->task.pid) running++;
        if (running > 2) exit(151);
        if (active.count) return;
        if ([self valueForKey:@"operationsTimer"] || [[self valueForKey:@"panel"] isVisible]) exit(144);
        NSArray *history = [self valueForKey:@"completed"];
        if (history.count > 25) exit(145);
        if (round || extracting) {
            if (history.count < formats.count) exit(148);
            for (ZylOperation *op in [history subarrayWithRange:NSMakeRange(0, formats.count)]) {
                if (!op.finished || op.failure || op.cancelled || op->task.pid) exit(146);
                if (![expected containsObject:op.target]) exit(152);
                [expected removeObject:op.target];
                if (!extracting) {
                    NSArray *files = [manager contentsOfDirectoryAtPath:op.target error:nil];
                    if (files.count != names.count) exit(149);
                    for (NSString *name in names) {
                        if (![manager contentsEqualAtPath:[input stringByAppendingPathComponent:name]
                                                  andPath:[op.target stringByAppendingPathComponent:name]]) exit(147);
                    }
                }
            }
        }
        if (!extracting) [self recordIdleResources:round];
        if (round == rounds) {
            [timer invalidate];
            NSUInteger total = rounds * formats.count;
            NSLog(@"PASS endurance: %lu archives, %lu extractions and %lu files",
                  (unsigned long)total, (unsigned long)total, (unsigned long)(total * names.count));
            [[self valueForKey:@"window"] performClose:nil];
            return;
        }
        for (NSString *format in formats) {
            NSString *base = [root stringByAppendingPathComponent:[NSString stringWithFormat:@"set-%ld-%@", (long)round, format]];
            NSString *archive = [base stringByAppendingPathExtension:format];
            NSString *target = extracting ? [base stringByAppendingString:@"-out"] : archive;
            [expected addObject:target];
            [self run:extracting ? @"extract" : @"pack" source:extracting ? archive : input target:target];
        }
        if (extracting) round++;
        extracting = !extracting;
    }];
}
