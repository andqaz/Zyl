// Очередь общая для GTK и AppKit. Имена хранятся в UTF-8 до подтверждения
// пользователем, а закрытый файл плана существует только во время сохранения.
#pragma once
#include <stddef.h>
typedef struct {
  char *op, *name, *target;
} ZylEdit;
typedef struct {
  ZylEdit *edits;
  size_t count;
  char *manifest;
} ZylQueue;
// Добавляет независимую операцию, возвращает errno при конфликте или нехватке
// памяти.
int zyl_enqueue(ZylQueue *q, const char *op, const char *name,
                const char *target);
// Снимает последнюю операцию; clear освобождает также файл плана.
void zyl_undo(ZylQueue *q);
void zyl_clear(ZylQueue *q);
// Записывает приватный JSON для архивного процесса. При ошибке возвращает
// errno.
int zyl_manifest(ZylQueue *q);
