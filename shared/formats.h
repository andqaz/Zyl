// Общий каталог интерфейсов. Самое длинное расширение различает TAR.GZ и GZ.
#pragma once
#include <string.h>
#ifdef _WIN32
#include <wchar.h>
#define ZYL_TEXT(s) L##s
typedef wchar_t ZylChar;
#define zylLength wcslen
#define zylCompare _wcsicmp
#else
#include <strings.h>
#define ZYL_TEXT(s) s
typedef char ZylChar;
#define zylLength strlen
#define zylCompare strcasecmp
#endif
typedef struct { const ZylChar *ext, *asset, *role; int icon; } ZylFormat;
static const ZylFormat zylFormats[] = {
#define ZYL_FORMAT(ext,asset,id,role,mime,uti,hue) {ZYL_TEXT(ext),ZYL_TEXT(asset),ZYL_TEXT(role),id},
#include "formats.inc"
#undef ZYL_FORMAT
};
#define ZYL_FORMAT_COUNT (sizeof(zylFormats)/sizeof(zylFormats[0]))
static inline const ZylFormat *zylFormatForPath(const ZylChar *path) {
    const size_t length = zylLength(path);
    const ZylFormat *best = NULL;
    size_t longest = 0;
    for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
        const size_t n = zylLength(zylFormats[i].ext);
        if (n > longest && length > n && path[length-n-1] == '.' &&
            !zylCompare(path+length-n, zylFormats[i].ext)) {
            longest = n;
            best = &zylFormats[i];
        }
    }
    return best;
}

// Индексы настроек сохраняют первые два исторических значения ZIP и 7z.
// Для перетаскивания набора файлов пригодны только форматы контейнеров.
static inline const ZylFormat *zylDefaultFormat(int index) {
    for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
        const ZylFormat *type = &zylFormats[i];
        if (!zylCompare(type->role,ZYL_TEXT("edit")) || !zylCompare(type->role,ZYL_TEXT("pack"))) {
            if (index-- == 0) return type;
        }
    }
    return &zylFormats[0];
}
