// Набор параметров одинаков для обеих нативных форм. Первыми в списках
// указаны значения по умолчанию; пароль никогда не входит в настройки.
#pragma once

typedef struct {
    const char *env, *label, *values[24];
} ZylPreference;

static const ZylPreference preferences[] = {
    {"ZYL_FORMAT", "Format", {"zip", "7z", 0}},
    {"ZYL_LEVEL", "Level", {"5", "1", "9", 0}},
    {"ZYL_PACK_THREADS", "PackThreads", {"0", "1", "2", "3", "4", "5", "6", "7", "8", 0}},
    {"ZYL_EXTRACT_THREADS", "ExtractThreads", {"0", "1", "2", "3", "4", "5", "6", "7", "8", 0}},
    {"ZYL_ROOT", "Destination", {"UseArchiveRoot", "UseArchiveName", 0}},
    {"ZYL_CONFLICT", "FileConflict", {"ConflictAsk", "ConflictSkip", "ConflictBoth", "ConflictReplace", 0}},
    {"ZYL_ENCODING",
     "Encoding",
     {"0", "866", "1251", "437", "850", "1250", "1252", "1253", "1254", "1255", "1256", "932", "936", "949",
      "950", 0}},
    {"ZYL_THEME", "Theme", {"System", "Light", "Dark", 0}},
    {"ZYL_MENU", "ShellMenu", {"Enabled", "Disabled", 0}},
    {"ZYL_LANGUAGE", "Language", {"System", "en", "ru", "kk", 0}}};
#define ZYL_PREF_COUNT (sizeof(preferences) / sizeof(preferences[0]))
