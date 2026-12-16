// Следит за открытым документом через события файловой системы Darwin.
// Закрывает дескриптор при смене документа. Собственные изменения проверяются
// после завершения фоновой записи, чтобы не потерять очередь пользователя.
- (void)stopArchiveWatch {
    if (_archiveWatch) dispatch_source_cancel(_archiveWatch);
    _archiveWatch = nil;
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(validateArchiveSource) object:nil];
}

- (void)validateArchiveSource {
    if (!_archiveWatch || !_archive || _closing || _quick) return;
    if (_job.pid || _scan || _window.attachedSheet) {
        [self performSelector:_cmd withObject:nil afterDelay:0.4];
        return;
    }
    struct stat current;
    BOOL exists = !stat(_watchedPath.fileSystemRepresentation, &current) && S_ISREG(current.st_mode);
    if (exists && current.st_dev == _watchedStamp.st_dev && current.st_ino == _watchedStamp.st_ino &&
        current.st_size == _watchedStamp.st_size &&
        current.st_mtimespec.tv_sec == _watchedStamp.st_mtimespec.tv_sec &&
        current.st_mtimespec.tv_nsec == _watchedStamp.st_mtimespec.tv_nsec) return;
    if (_queue.count) {
        [self showError:[self word:@"UpdateLocked"]];
        return;
    }
    for (ZylCopy *copy = _copies; copy; copy = copy->next) {
        if (!strcmp(copy->archive, _archive.fileSystemRepresentation) && zyl_copy_changed(copy)) {
            [self showError:[self word:@"SaveBeforeEncoding"]];
            return;
        }
    }
    NSString *path = _watchedPath;
    [self stopArchiveWatch];
    BOOL reload = exists && [path isEqual:_archive];
    NSURL *parent = _directory;
    NSString *folder = _folder;
    [self displayDirectory:parent rows:@[]];
    if (reload) {
        _returnFolder = folder;
        [self run:@"catalog" source:path target:nil];
        return;
    }
    [self browseDirectory:parent];
    [self showError:[NSString stringWithFormat:@"%@\n%@", [self word:@"UpdateLocked"], path]];
}

- (void)watchArchive {
    [self stopArchiveWatch];
    _watchedPath = [self outerPath:_archive];
    int fd = open(_watchedPath.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC);
    if (fd < 0) return;
    if (fstat(fd, &_watchedStamp) != 0) {
        close(fd);
        return;
    }
    _archiveWatch = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, fd,
        DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_WRITE |
        DISPATCH_VNODE_EXTEND | DISPATCH_VNODE_REVOKE, dispatch_get_main_queue());
    if (!_archiveWatch) {
        close(fd);
        return;
    }
    __weak Viewer *owner = self;
    dispatch_source_set_event_handler(_archiveWatch, ^{
        Viewer *viewer = owner;
        if (!viewer) return;
        [NSObject cancelPreviousPerformRequestsWithTarget:viewer selector:@selector(validateArchiveSource) object:nil];
        [viewer performSelector:@selector(validateArchiveSource) withObject:nil afterDelay:0.35];
    });
    dispatch_source_set_cancel_handler(_archiveWatch, ^{ close(fd); });
    dispatch_activate(_archiveWatch);
}
