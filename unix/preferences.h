// Набор параметров одинаков для обеих нативных форм. Первыми в списках
// указаны значения по умолчанию; пароль никогда не входит в настройки.
#pragma once

typedef enum { Compression, Extraction, Appearance, Integration, Updates, PreferenceGroupCount } ZylGroup;
static const char *const groupLabels[] = {"Compression", "Extraction", "Appearance", "ShellMenu", "UpdatesTab"};

typedef struct {
    ZylGroup group;
    const char *env, *label, *values[24];
} ZylPreference;

static const ZylPreference preferences[] = {
    {Updates, "ZYL_AUTO_UPDATE", "AutoUpdate", {"Enabled", "Disabled", 0}},
    {Compression, "ZYL_FORMAT", "Format", {"zip", "7z", "cab", "iso", "dmg", "tar", "tar.gz", "tar.xz", "tar.zst", "tar.bz2", "tar.lz4", 0}},
    {Compression, "ZYL_LEVEL", "Level", {"5", "1", "9", 0}},
    {Compression, "ZYL_PACK_THREADS", "PackThreads", {"0", "1", "2", "3", "4", "5", "6", "7", "8", 0}},
    {Extraction, "ZYL_EXTRACT_THREADS", "ExtractThreads", {"0", "1", "2", "3", "4", "5", "6", "7", "8", 0}},
    {Extraction, "ZYL_ROOT", "Destination", {"UseArchiveRoot", "UseArchiveName", 0}},
    {Extraction,
     "ZYL_CONFLICT",
     "FileConflict",
     {"ConflictAsk", "ConflictSkip", "ConflictBoth", "ConflictReplace", 0}},
    {Extraction,
     "ZYL_ENCODING",
     "Encoding",
     {"0", "866", "1251", "437", "850", "1250", "1252", "1253", "1254", "1255", "1256", "932", "936", "949",
      "950", 0}},
    {Appearance, "ZYL_THEME", "Theme", {"System", "Light", "Dark", 0}},
    {Integration, "ZYL_MENU", "ShellMenu", {"Enabled", "Disabled", 0}},
    {Integration, "ZYL_MENU_VIEW", "BrowseVerb", {"Enabled", "Disabled", 0}},
    {Integration, "ZYL_MENU_EXTRACT", "ExtractVerb", {"Enabled", "Disabled", 0}},
    {Integration, "ZYL_MENU_PACK", "CreateVerb", {"Enabled", "Disabled", 0}},
    {Appearance, "ZYL_LANGUAGE", "Language", {"System", "en",
#ifdef __APPLE__
        "zh", "es", "fr", "pt", "ru", "de", "ja", "ko", "it",
#else
        "ru",
#endif
        "kk", 0}}};
#define ZYL_PREF_COUNT (sizeof(preferences) / sizeof(preferences[0]))
