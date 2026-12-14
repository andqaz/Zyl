// Выбирает словарь для окон GTK и AppKit по настройке Zyl и основной локали ОС.
#pragma once
#include <string.h>

/** Возвращает код встроенного словаря. В режиме System учитывает регион и кодировку локали. */
static inline const char *zyl_ui_language(const char *setting, const char *system_locale)
{
    const char *locale = setting && strcmp(setting, "System") ? setting : system_locale;
    if (locale && strcspn(locale, "-_.@") == 2) {
        if (!strncmp(locale, "ru", 2)) return "ru";
        if (!strncmp(locale, "kk", 2)) return "kk";
    }
    return "en";
}
