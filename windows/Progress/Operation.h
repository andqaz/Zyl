// Параметры одной операции и её результат. Пароль живёт в памяти до выхода из процесса.
#pragma once
#include "Worker.h"
#include <atomic>
#include <set>
// Пустой source обозначает удаление; replace разрешает замену существующего файла.
struct PendingChange
{
    std::wstring member;
    fs::path source;
    bool replace = false;
    std::wstring renameTo;
};

struct ConflictPrompt;
struct Operation
{
    // Снимок настроек на момент запуска задания.
    Options options;
    unsigned codePage{};
    unsigned volumeMiB{};
    bool repair = false;
    // Полная перепаковка архива в новый ZIP или 7z, без изменения источника.
    bool convert = false;
    unsigned long long recovered{}, skipped{};
    // test и create выбирают вид задания, verified отмечает результат проверки, needsPassword запрашивает ввод пароля.
    bool test = false, verified = false, create = false, needsPassword = false;
    // Путь входа, запрошенное назначение и фактическое имя после разрешения конфликтов.
    fs::path source, output, published;
    // Проводник подбирает свободное имя. После «Сохранить как» используем точный путь.
    enum class Destination { Automatic, Exact, Replace } destinationMode = Destination::Automatic;
    // Пароль для дочернего процесса и отдельное сообщение об ошибке для интерфейса.
    std::wstring password, error;
    // Вид изменения определяет, как интерпретировать выбранные имена.
    enum class Change
    {
        None,
        Add,
        Delete,
        Batch
    } change = Change::None;
    std::vector<PendingChange> batch;
    uintmax_t archiveSize{};
    fs::file_time_type archiveStamp{};
    // Папка внутри архива, в которую просмотрщик добавляет записи.
    std::wstring folder;
    // Список элементов операции. Интерпретация имён зависит от команды просмотрщика.
    std::vector<std::wstring> selected;
    // Действие просмотрщика использует общий диалог прогресса и его отменяемое задание.
    std::function<void(HWND, Operation &)> extractSelection;
    // Дескриптор окна доступен из разных потоков до закрытия диалога.
    std::atomic<HWND> dialog{};
    // Job Object объединяет дочерние процессы, событие cancel доступно каждому работнику.
    Handle job, cancel;
    // При редактировании из WinUI удерживает исходный файл до атомарной замены.
    Handle sourceGuard;
    // Необязательный приёмник имени файла. Может вызываться параллельно из разных потоков.
    std::function<void(std::wstring_view)> currentFile;
    // WinUI передаёт решение в рабочий поток без вложенного диалога Win32.
    std::function<void(ConflictPrompt &)> resolveConflict;
};

/// Распознаёт запрос пароля по диагностике поддерживаемых декодеров.
bool PasswordError(std::wstring message);

void Execute(HWND window, Operation &operation);

// Возвращает true при вводе пароля пользователем и сохраняет его в состоянии операции.
bool RequestPassword(HWND parent, Operation &op);

/// Создаёт отменяемое задание Windows до запуска фоновой операции.
void InitJob(Operation &);

int ShowProgress(Operation &);

void UpdateArchive(HWND, Operation &);

/// Возвращает имена защищённых записей 7z с открытым заголовком для каталога просмотрщика.
std::set<std::wstring> EncryptedMembers(Operation &op);
