// Передаёт архивному ядру аргументы без оболочки и пароль через закрываемый канал.
// Безымянные файлы исключают блокировку кодека, когда графический поток занят.
#include "task.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;

void zyl_cancel(ZylTask *t) {
    if (t->input >= 0) {
        close(t->input);
        t->input = -1;
    }
}

void zyl_dispose(ZylTask *t) {
    zyl_cancel(t);
    if (t->output)
        fclose(t->output);
    if (t->errors)
        fclose(t->errors);
    *t = (ZylTask){.input = -1};
}

int zyl_start(ZylTask *t, const char *core, const char *mode, const char *source, const char *target,
              const char *member, const char *password) {
    *t = (ZylTask){.input = -1, .percent = -1, .started = time(NULL)};
    if (strlen(password) > 4000 || strpbrk(password, "\r\n"))
        return EINVAL;
    int pipefd[2];
    if (pipe(pipefd))
        return errno;
    t->input = pipefd[1];
    t->output = tmpfile();
    t->errors = tmpfile();
    int err = t->errors && t->output ? 0 : errno;
    posix_spawn_file_actions_t actions;
    if (!err)
        err = posix_spawn_file_actions_init(&actions);
    if (!err) {
        err = posix_spawn_file_actions_adddup2(&actions, pipefd[0], STDIN_FILENO);
        if (!err)
            err = posix_spawn_file_actions_adddup2(&actions, fileno(t->output), STDOUT_FILENO);
        if (!err)
            err = posix_spawn_file_actions_adddup2(&actions, fileno(t->errors), STDERR_FILENO);
        int private_fds[] = {pipefd[0], pipefd[1], fileno(t->output), fileno(t->errors)};
        for (size_t i = 0; !err && i < 4; ++i) {
            if (fcntl(private_fds[i], F_SETFD, FD_CLOEXEC) < 0)
                err = errno;
            else if (private_fds[i] > 2)
                err = posix_spawn_file_actions_addclose(&actions, private_fds[i]);
        }
        char *argv[] = {(char *)core,   "desktop-job",  (char *)mode, (char *)source,
                        (char *)target, (char *)member, NULL};
        if (!err)
            err = posix_spawn(&t->pid, core, &actions, NULL, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(pipefd[0]);
    if (err) {
        zyl_dispose(t);
        return err;
    }
    signal(SIGPIPE, SIG_IGN);
    size_t length = strlen(password);
    if ((length && write(t->input, password, length) != (ssize_t)length) || write(t->input, "\n", 1) != 1)
        zyl_cancel(t);
    return 0;
}

static void scan_progress(ZylTask *t) {
    char buffer[8192];
    ssize_t n;
    while ((n = pread(fileno(t->output), buffer, sizeof(buffer), t->position)) > 0) {
        t->position += n;
        for (ssize_t i = 0; i < n; i++) {
            char c = buffer[i];
            if (c == '\n' || c == '\r' || c == '\b') {
                t->line[t->length] = 0;
                if (!strncmp(t->line, "CONFLICT ", 9))
                    snprintf(t->conflict, sizeof(t->conflict), "%s", t->line + 9);
                if (!strcmp(t->line, "ZYL_STATE PAUSE")) t->paused = 1;
                if (!strcmp(t->line, "ZYL_STATE RESUME")) t->paused = 0;
                if (!strcmp(t->line, "ZYL_STATE ERROR")) t->pauseError = 1;
                if (!strcmp(t->line, "ZYL_STATE FINAL")) t->finalizing = 1;
                int value;
                if (sscanf(t->line, "ZYL_LINKS %d", &value) == 1 && value > 0)
                    t->absoluteLinks = value;
                char suffix;
                if ((sscanf(t->line, "PROGRESS %d", &value) == 1 ||
                     (sscanf(t->line, " %d%c", &value, &suffix) == 2 && suffix == '%')) &&
                    value >= 0 && value <= 100)
                    t->percent = value;
                t->length = 0;
            } else if (t->length + 1 < sizeof(t->line))
                t->line[t->length++] = c;
        }
    }
}

int zyl_poll(ZylTask *t, int progress) {
    int status = 0;
    pid_t ended = waitpid(t->pid, &status, WNOHANG);
    int interrupted = ended < 0 && errno == EINTR;
    if (progress)
        scan_progress(t);
    if (ended == 0 || interrupted)
        return 0;
    t->status = ended > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    t->pid = 0;
    zyl_cancel(t);
    return 1;
}

char *zyl_text(FILE *file, size_t limit) {
    off_t end = lseek(fileno(file), 0, SEEK_END);
    if (end < 0 || (unsigned long long)end > limit)
        return NULL;
    char *text = malloc((size_t)end + 1);
    if (!text)
        return NULL;
    if (fseeko(file, 0, SEEK_SET) || fread(text, 1, (size_t)end, file) != (size_t)end) {
        free(text);
        return NULL;
    }
    text[end] = 0;
    return text;
}

void zyl_answer(ZylTask *t, const char *choice, int all) {
    t->conflict[0] = 0;
    if (t->input >= 0)
        dprintf(t->input, "%s%s\n", choice, all ? " ALL" : "");
}

void zyl_progress_text(const ZylTask *t, char *s, size_t size) {
    int value = t->percent;
    long elapsed = (long)difftime(time(NULL), t->started);
    if (value <= 0 || value >= 100 || elapsed < 1) {
        snprintf(s, size, "%d %%", value);
        return;
    }
    long left = elapsed * (100 - value) / value;
    time_t end = time(NULL) + left;
    struct tm local;
    localtime_r(&end, &local);
    snprintf(s, size, "%d %% · %ld:%02ld → %02d:%02d", value, left / 60, left % 60, local.tm_hour,
             local.tm_min);
}
