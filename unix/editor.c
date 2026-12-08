// Изолирует одноимённые документы из разных архивов и каталогов. Внешнему
// приложению передаётся только локальный файл после успешного извлечения.
#include "editor.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void zyl_free_copies(ZylCopy **head) {
    while (*head) {
        ZylCopy *c = *head;
        *head = c->next;
        if (c->path && !zyl_copy_changed(c))
            unlink(c->path);
        if (c->dir)
            rmdir(c->dir);
        free(c->archive);
        free(c->member);
        free(c->dir);
        free(c->path);
        free(c);
    }
}

ZylCopy *zyl_working_copy(ZylCopy **head, const char *archive, const char *member) {
    for (ZylCopy *c = *head; c; c = c->next)
        if (!strcmp(c->archive, archive) && !strcmp(c->member, member))
            return c;
    const char *leaf = strrchr(member, '/');
    leaf = leaf ? leaf + 1 : member;
    if (!*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..")) {
        errno = EINVAL;
        return NULL;
    }
    ZylCopy *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->archive = strdup(archive);
    c->member = strdup(member);
    c->dir = strdup("/tmp/zyl-edit-XXXXXX");
    if (!c->archive || !c->member || !c->dir || !mkdtemp(c->dir)) {
        int e = errno;
        free(c->dir);
        c->dir = NULL;
        zyl_free_copies(&c);
        errno = e;
        return NULL;
    }
    size_t n = strlen(c->dir) + strlen(leaf) + 2;
    c->path = malloc(n);
    if (!c->path) {
        zyl_free_copies(&c);
        errno = ENOMEM;
        return NULL;
    }
    snprintf(c->path, n, "%s/%s", c->dir, leaf);
    c->next = *head;
    *head = c;
    return c;
}

void zyl_record_copy(ZylCopy *c) {
    if (c)
        c->recorded = stat(c->path, &c->baseline) == 0;
}

int zyl_copy_changed(const ZylCopy *c) {
    struct stat st;
    if (!c || !c->recorded || stat(c->path, &st))
        return 0;
#ifdef __APPLE__
#define ZYL_MTIME st_mtimespec
#else
#define ZYL_MTIME st_mtim
#endif
    return st.st_ino != c->baseline.st_ino || st.st_size != c->baseline.st_size ||
           st.ZYL_MTIME.tv_sec != c->baseline.ZYL_MTIME.tv_sec ||
           st.ZYL_MTIME.tv_nsec != c->baseline.ZYL_MTIME.tv_nsec;
}
