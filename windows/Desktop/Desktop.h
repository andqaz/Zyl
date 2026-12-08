// Общий контракт нативного окна, настроек и сеанса редактирования.
#pragma once
#include "../Progress/Operation.h"
#include <vector>
struct Entry
{
    // Полное имя внутри архива, включая виртуальные родительские папки.
    std::wstring name;
    // Размер содержимого после распаковки, в байтах.
    uint64_t size;
    // Признаки из каталога архива определяют доступные действия для строки.
    bool folder, encrypted;
};
struct Session
{
    // Исходный архив, закрытый каталог сеанса и рабочая копия для внешнего редактора.
    fs::path archive, work, file;
    // Имя открытой записи и пароль, которым её можно прочитать повторно.
    std::wstring member, password;
    // Время изменения архива при открытии записи. Проверяется повторно перед заменой.
    fs::file_time_type stamp;
    // Размер архива в тот же момент. Вместе со временем помогает заметить постороннее изменение.
    uintmax_t size{};
    // При сохранении защищённой записи нужен кодировщик с поддержкой шифрования.
    bool encrypted{};
};

std::vector<Entry> Catalog(const Options &, const fs::path &, const std::wstring &);

void PrepareEntry(HWND, const Options &, Session &, const Entry &);

void SaveEntry(HWND, const Options &, Session &);

void Release(Session &);

/// Показывает модальное окно со сведениями о версии Zyl, лицензии и ссылкой на GitHub.
void ShowAbout(HWND owner, const Options &options);

void Settings(HWND, Options &);

void Register(const Options &);
void RegisterTypes(const Options &, bool zip, bool seven);
void SetSetupMenu(Options &, bool enabled, bool save);

/// Применяет настройки обоих меню Проводника для текущего пользователя.
void ApplyExplorerMenu(const Options &options);

void StartProgress(HWND, const Options &, const wchar_t *, const fs::path &, const fs::path &output = {},
                   const std::wstring &password = {});

fs::path Pick(HWND, bool folder, bool archives);

void ApplyTheme(HWND, const Options &);

bool IsDark(const Options &);

std::wstring WindowText(HWND);

void CreateArchive(HWND, const Options &);
#include "Ids.h"

// Показывает или скрывает приветствие и размещает команды в зависимости от открытого архива.
void Welcome(HWND window, bool empty, const Options &options);

// Обрабатывает сообщения отрисовки и возвращает результат для диалоговой процедуры.
INT_PTR Palette(HWND, UINT, WPARAM, LPARAM);

/// Сохраняет системное поведение ComboBox и подключает отрисовку выбранной темы.
void ThemeCombo(HWND box);

/// Рисует строку раскрытого списка в системных цветах выделения.
INT_PTR ComboItem(HWND parent, const DRAWITEMSTRUCT &item);
