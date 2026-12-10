// Проверяет выбор словаря, используемого нативными окнами на macOS и Linux.
#include "../ui_language.h"
#include <assert.h>

int main(void)
{
    assert(!strcmp(zyl_ui_language("System", "ru-RU"), "ru"));
    assert(!strcmp(zyl_ui_language("System", "kk_KZ.UTF-8"), "kk"));
    assert(!strcmp(zyl_ui_language("System", "de-DE"), "en"));
    assert(!strcmp(zyl_ui_language("System", "rup_RO"), "en"));
    assert(!strcmp(zyl_ui_language(NULL, NULL), "en"));
    assert(!strcmp(zyl_ui_language("en", "ru-RU"), "en"));
    assert(!strcmp(zyl_ui_language("kk", "en-US"), "kk"));
}
