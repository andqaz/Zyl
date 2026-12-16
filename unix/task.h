// Общее управление асинхронной операцией для окон GTK и AppKit.
// Окно периодически вызывает poll и закрывает входной канал для отмены.
#pragma once
#include <stdio.h>
#include <sys/types.h>
#include <time.h>

typedef struct {
    pid_t pid;
    int input, percent, status;
    int paused, finalizing, pauseError;
    int absoluteLinks;
    FILE *output, *errors;
    off_t position;
    time_t started;
    char line[4096], conflict[4096];
    size_t length;
} ZylTask;

// Возвращает 0 при запуске или код ошибки POSIX. Пароль передаётся только по каналу.
int zyl_start(ZylTask *task, const char *core, const char *mode, const char *source, const char *target,
              const char *member, const char *password);
// Возвращает 1 после завершения. Для операций над данными обновляет percent.
int zyl_poll(ZylTask *task, int progress);
// Запрашивает отмену. Владелец продолжает опрос до завершения очистки.
void zyl_cancel(ZylTask *task);
// Читает результат или диагностику. Полученный буфер освобождается через free().
char *zyl_text(FILE *file, size_t limit);
// Закрывает каналы и временные файлы завершённого задания.
void zyl_dispose(ZylTask *task);

// Передаёт выбор коллизии ожидающему процессу.
void zyl_answer(ZylTask *task, const char *choice, int all);
// Формирует процент и оценку оставшегося времени из прошедшего времени.
void zyl_progress_text(const ZylTask *task, char *text, size_t size);
