// Общая для GTK и AppKit координация фонового обновления. Окна держат
// разделяемую блокировку до выхода, агент получает исключительную при
// установке.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int updateLease = -1;
static char updateDirectory[PATH_MAX];

static int update_path(char *out, const char *leaf) {
  return *updateDirectory &&
         snprintf(out, PATH_MAX, "%s/%s", updateDirectory, leaf) < PATH_MAX;
}

static void begin_update_session(const char *dir) {
  if (strlen(dir) >= sizeof(updateDirectory))
    return;
  strcpy(updateDirectory, dir);
  char path[PATH_MAX];
  if (!update_path(path, "activity"))
    return;
  updateLease = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (updateLease >= 0 && flock(updateLease, LOCK_SH)) {
    close(updateLease);
    updateLease = -1;
  }
}

static void update_preference(int enabled) {
  char path[PATH_MAX];
  if (!update_path(path, "disabled"))
    return;
  if (enabled)
    unlink(path);
  else {
    int fd = open(path, O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    if (fd >= 0)
      close(fd);
  }
}

static int update_due(void) {
  struct stat st;
  char path[PATH_MAX];
  const char *setting = getenv("ZYL_AUTO_UPDATE");
  if (geteuid() == 0 || updateLease < 0 || !setting ||
      strcmp(setting, "Enabled") ||
      !update_path(path, "last-check"))
    return 0;
  return stat(path, &st) ? errno == ENOENT
                         : difftime(time(NULL), st.st_mtime) >= 86400;
}

static const char *update_status(void) {
  char path[PATH_MAX], text[32] = {0};
  if (update_path(path, "status")) {
    FILE *f = fopen(path, "r");
    if (f) {
      (void)fgets(text, sizeof(text), f);
      fclose(f);
    }
  }
  const char *states[] = {"checking", "current",   "downloading",
                          "ready",    "activated", "failed"};
  const char *keys[] = {"UpdateState_checking",    "UpdateState_current",
                        "UpdateState_downloading", "UpdateState_ready",
                        "UpdateState_activated",   "UpdateState_failed"};
  for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++)
    if (!strcmp(text, states[i]))
      return keys[i];
  return "UpdateState_idle";
}
