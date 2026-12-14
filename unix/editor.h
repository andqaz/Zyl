// Рабочие копии для внешних редакторов. Каждая запись получает собственный
// приватный каталог; файл и каталог освобождаются вместе с документом.
#pragma once
#include <sys/stat.h>

typedef struct ZylCopy {
    struct stat baseline;
    int recorded;
    char *archive, *member, *path, *dir;
    struct ZylCopy *next;
} ZylCopy;

// Находит существующую копию или выделяет путь для извлечения одной записи.
ZylCopy *zyl_working_copy(ZylCopy **copies, const char *archive, const char *member);
// Удаляет временные копии документа при его закрытии.
void zyl_free_copies(ZylCopy **copies);

// Фиксирует момент открытия или последнего успешного сохранения копии.
void zyl_record_copy(ZylCopy *copy);
// Сравнивает размер, время и inode, включая редакторы с атомарной заменой.
int zyl_copy_changed(const ZylCopy *copy);
