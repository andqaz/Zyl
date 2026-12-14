// Запускает команду Проводника до инициализации XAML. Быстрые операции
// завершаются без окна, остальные передают текущее состояние в RunTransfer.
#pragma once
#include "../Progress/Operation.h"
#include "../Progress/OperationQueue.h"
#include "Activity.h"
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>

class QuickTask
{
    std::mutex lock;
    std::wstring file;
    HWND receiver{};
    std::atomic_bool awaitingChoice{};
    bool NotifyTransfer(bool completed);
    void Start();
    std::promise<std::function<void(ConflictPrompt &)>> attach;
    std::shared_future<std::function<void(ConflictPrompt &)>> resolver = attach.get_future().share();
    void Prepare(const std::vector<std::wstring> &args);

  public:
    Operation job;
    transfer::Activity activity;
    OperationQueue slots;
    std::future<void> work;
    std::chrono::steady_clock::time_point start{}, finishedAt{};
    int percent{};
    bool sfx{};
    /// Создаёт задание с теми же настройками, что у главного окна. Ошибки показывает WinUI.
    QuickTask(const std::vector<std::wstring> &args, const Options &options);
    ~QuickTask();
    /// Возвращает true только для завершённой успешной публикации без вопросов.
    bool Finished();
    /// После запроса пароля или совпадения имён сообщает результат той же операции.
    void ReportResult();
    /// Связывает обработчик конфликтов с готовым диалогом.
    void Attach(std::function<void(ConflictPrompt &)> resolve);
    /// Передаёт последнее имя из фона без обращения к XAML из рабочего потока.
    std::wstring CurrentFile();
};
