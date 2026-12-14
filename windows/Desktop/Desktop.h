// Общий контракт нативного окна, настроек и сеанса редактирования.
#pragma once
#include "../Progress/Operation.h"
#include <vector>
#include <future>
#include <stop_token>
struct Entry
{
    // Полное имя внутри архива, включая виртуальные родительские папки.
    std::wstring name;
    // Размер содержимого после распаковки, в байтах.
    uint64_t size;
    // Признаки из каталога архива определяют доступные действия для строки.
    bool folder, encrypted;
    // Поддерживаемые кодовые страницы вплоть до UTF-8 (65001) помещаются в 16 бит.
    uint16_t codePage{};
    unsigned modifiedDay{}; // ГГГГММДД, ноль при отсутствии даты.
};
struct Session
{
    // Исходный архив, закрытый каталог сеанса и рабочая копия для внешнего редактора.
    fs::path archive, work, file;
    // Имя открытой записи и пароль, которым её можно прочитать повторно.
    std::wstring member, password;
    std::wstring autoEncoding;
    // Время изменения архива при открытии записи. Проверяется повторно перед заменой.
    fs::file_time_type stamp;
    // Размер архива в тот же момент. Вместе со временем помогает заметить постороннее изменение.
    uintmax_t size{};
    // При сохранении защищённой записи нужен кодировщик с поддержкой шифрования.
    bool encrypted{};
    unsigned codePage{};
};

/// Читает проверенный двоичный каталог ядра и возвращает метку обнаруженной кодировки.
// Передаёт ограниченный фрагмент каталога только для предварительного показа.
inline constexpr size_t backgroundThreshold = 8192;
using CatalogPreview = std::promise<std::vector<Entry>>;
std::vector<Entry> ReadViewerCatalog(const fs::path &, unsigned, std::wstring *, CatalogPreview * = nullptr, std::stop_token stop = {});
std::vector<Entry> Catalog(const Options &, const fs::path &, const std::wstring &, unsigned codePage = 0, std::wstring *autoEncoding = nullptr, HANDLE ownerJob = nullptr, CatalogPreview *preview = nullptr, std::stop_token stop = {});

/// Формирует подпись выбора кодировки текущего архива.
std::wstring EncodingCaption(unsigned, const std::wstring &, const Options &);
/// Показывает список кодировок; отмена сохраняет прежний выбор.
unsigned PickEncoding(HWND, unsigned, const std::wstring &, const Options &);
/// Возвращает проверенное имя без пути либо пустую строку при отмене.
std::wstring PickMemberName(HWND, const Options &, const std::wstring &);

void PrepareEntry(HWND, const Options &, Session &, const Entry &);

void SaveEntry(HWND, const Options &, Session &);

/// Сравнивает рабочую копию с оригиналом перед закрытием просмотрщика.
bool EntryModified(const Session &);

void Release(Session &);

/// Показывает модальное окно со сведениями о версии Zyl, лицензии и ссылкой на GitHub.
void ShowAbout(HWND owner, const Options &options);

/// Заполняет вкладки текущего диалога локализованными названиями.
/// Обновляет локализованный статус и значок по локальным данным агента.
void RefreshSettingsUpdate(HWND dialog, const Options &options);
void InitSettingsPages(HWND, const Options &);
/// Показывает поля выбранной вкладки, сохраняя введённые на других страницах значения.
void SelectSettingsPage(HWND);
/// Рисует подпись и индикатор активной вкладки в теме диалога.
void DrawSettingsTab(HWND, const DRAWITEMSTRUCT &);
/// Обновляет локализованные подписи только у зарегистрированных команд Проводника.
void RefreshExplorerLabels(const Options &);

void Settings(HWND, Options &);

// Выполняет команду установки с полным argv и возвращает код завершения для установщика.
int RunSetupCommand(Options &options, const std::vector<std::wstring> &args);
void Register(const Options &);
void RegisterTypes(const Options &, bool zip, bool seven, bool rar, bool images, bool others);
void SetSetupMenu(Options &, bool enabled, bool save);

/// Применяет настройки обоих меню Проводника для текущего пользователя.
void ApplyExplorerMenu(const Options &options);

void StartProgress(HWND, const Options &, const wchar_t *, const fs::path &, const fs::path &output = {},
                   const std::wstring &password = {});

// Возвращает выбранный путь нового архива или пустой путь при отмене системного диалога.
fs::path PickArchiveDestination(HWND, const Options &, const fs::path &suggested, const wchar_t *extension,
                                const std::vector<std::wstring> &sources);

fs::path Pick(HWND, bool folder, bool archives);

void ApplyTheme(HWND, const Options &);

bool IsDark(const Options &);

std::wstring WindowText(HWND);

/// Возвращает подготовленную операцию или пустой указатель при отмене.
std::shared_ptr<Operation> ConfigureArchive(HWND, const Options &, const std::vector<std::wstring> &paths);
/// Открывает черновик и возвращает опубликованный архив после успешного сохранения.
fs::path ComposeArchive(HWND owner, const Options &options);
#include "Ids.h"

// Показывает или скрывает приветствие и размещает команды в зависимости от открытого архива.
void Welcome(HWND window, bool empty, const Options &options);

// Обрабатывает сообщения отрисовки и возвращает результат для диалоговой процедуры.
INT_PTR Palette(HWND, UINT, WPARAM, LPARAM);

/// Сохраняет системное поведение ComboBox и подключает отрисовку выбранной темы.
void ThemeCombo(HWND box);

/// Рисует строку раскрытого списка в системных цветах выделения.
INT_PTR ComboItem(HWND parent, const DRAWITEMSTRUCT &item);

/// Закрывает программы из указанного каталога установки. При отказе Windows сообщает ошибку.
void StopInstalledProcesses(const fs::path &directory);

/// Запускает мастер самораспаковывающегося EXE для набора файлов и папок.
void StartSfx(const Options &, const std::vector<std::wstring> &paths, bool fromArchive = false, unsigned codePage = 0, const std::wstring &password = {}, bool beside = false);
