// Рабочие копии для внешних редакторов. Каждая запись получает собственный
// приватный каталог; файл и каталог освобождаются вместе с документом.
#pragma once
typedef struct ZylCopy {char *archive,*member,*path,*dir;struct ZylCopy *next;} ZylCopy;
// Находит существующую копию или выделяет путь для извлечения одной записи.
ZylCopy *zyl_working_copy(ZylCopy **copies,const char *archive,const char *member);
// Удаляет временные копии документа при его закрытии.
void zyl_free_copies(ZylCopy **copies);
