// Сериализует намерения пользователя без передачи списка или пароля в argv.
// Имена с кавычками, переводами строк и обратной косой чертой сохраняются
// точно.
#include "queue.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int below(const char *a, const char *b) {
    size_t n = strlen(b);
    return !strncmp(a, b, n) && (!a[n] || a[n] == '/');
}

static int overlaps(const char *a, const char *b) { return below(a, b) || below(b, a); }

int zyl_enqueue(ZylQueue *q, const char *op, const char *name, const char *target) {
    if (!name || !*name)
        return EINVAL;
    if (!target)
        target = "";
    int rename = !strcmp(op, "rename") || !strcmp(op, "copy");
    if (rename && overlaps(name, target))
        return EINVAL;
    for (size_t i = 0; i < q->count; i++) {
        ZylEdit e = q->edits[i];
        if (overlaps(name, e.name) || (rename && overlaps(target, e.name)))
            return EEXIST;
        if ((!strcmp(e.op, "rename") || !strcmp(e.op, "copy")) &&
            (overlaps(name, e.target) || (rename && overlaps(target, e.target))))
            return EEXIST;
    }
    ZylEdit *next = realloc(q->edits, (q->count + 1) * sizeof(*next));
    if (!next)
        return ENOMEM;
    q->edits = next;
    ZylEdit e = {strdup(op), strdup(name), strdup(target)};
    if (!e.op || !e.name || !e.target) {
        free(e.op);
        free(e.name);
        free(e.target);
        return ENOMEM;
    }
    q->edits[q->count++] = e;
    return 0;
}

void zyl_undo(ZylQueue *q) {
    if (q->count) {
        ZylEdit e = q->edits[--q->count];
        free(e.op);
        free(e.name);
        free(e.target);
    }
}

static void unlink_plan(ZylQueue *q) {
    if (q->manifest) {
        unlink(q->manifest);
        free(q->manifest);
        q->manifest = NULL;
    }
}

void zyl_clear(ZylQueue *q) {
    while (q->count)
        zyl_undo(q);
    free(q->edits);
    q->edits = NULL;
    unlink_plan(q);
}

static void quoted(FILE *f, const char *s) {
    fputc('"', f);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 32)
            fprintf(f, "\\u%04x", (unsigned)*p);
        else {
            if (*p == '"' || *p == '\\')
                fputc('\\', f);
            fputc(*p, f);
        }
    }
    fputc('"', f);
}

int zyl_manifest(ZylQueue *q) {
    unlink_plan(q);
    char path[] = "/tmp/zyl-edits-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0)
        return errno;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        int err = errno;
        close(fd);
        unlink(path);
        return err;
    }
    fputc('[', f);
    for (size_t i = 0; i < q->count; i++) {
        ZylEdit e = q->edits[i];
        if (i)
            fputc(',', f);
        fputs("{\"op\":", f);
        quoted(f, e.op);
        fputs(",\"name\":", f);
        quoted(f, e.name);
        fputs(",\"target\":", f);
        quoted(f, e.target);
        fputc('}', f);
    }
    fputc(']', f);
    int err = ferror(f) ? EIO : 0;
    if (fclose(f))
        err = errno;
    if (!err && !(q->manifest = strdup(path)))
        err = ENOMEM;
    if (err)
        unlink(path);
    return err;
}
