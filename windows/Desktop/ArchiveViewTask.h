// Выполняет фильтрацию и сортировку для одного неизменяемого каталога.
// Окно забирает только последнюю выдачу и уничтожает задачу до смены каталога.
#pragma once
#include "ArchiveIndex.h"
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

/// Один рабочий поток на открытый большой архив, без очереди старых запросов.
class ArchiveViewTask {
    struct Query {
        std::wstring root, text;
        int column;
        bool descending;
        std::stop_token stop;
    };
    const HWND window;
    const ArchiveIndex &index;
    const std::vector<Entry> &entries;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::stop_source cancel;
    std::optional<Query> pending;
    std::optional<ArchiveRows> ready;
    std::exception_ptr error;
    std::jthread worker;

    void run(std::stop_token shutdown);
public:
    static constexpr UINT completed = WM_APP + 151;
    /// Указанные каталог и индекс должны жить дольше задачи.
    ArchiveViewTask(HWND window, const ArchiveIndex &index, const std::vector<Entry> &entries);
    ~ArchiveViewTask();
    /// Прерывает предыдущий расчёт и запоминает последний запрос окна.
    void submit(std::wstring root, std::wstring text, int column, bool descending);
    /// Возвращает готовые строки, игнорирует устаревшие сообщения и передаёт ошибки окну.
    std::optional<ArchiveRows> take();
};
