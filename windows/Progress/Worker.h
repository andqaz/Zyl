// Владелец дескрипторов Windows и интерфейс запуска процесса с контролем времени жизни всего дерева.
#pragma once
#include "Options.h"
#include <vector>
#include <utility>
#include <functional>
struct Handle
{
    // Дескриптор имеет одного владельца, пустое состояние допускает повторный reset.
    HANDLE value = nullptr;

    Handle() = default;

    explicit Handle(HANDLE h) : value(h)
    {
    }

    Handle(const Handle &) = delete;

    ~Handle()
    {
        reset();
    }

    void reset()
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(std::exchange(value, nullptr));
    }
};
struct ChildResult
{
    // Код выхода принадлежит дочернему процессу.
    DWORD code;
    // Последние сообщения декодера для окна ошибки.
    std::string diagnostics;
};

/// Интервал общего индикатора, отведённый текущему запуску ядра.
struct ProgressRange
{
    int start = 0, end = 100;
};

ChildResult RunCore(HWND ui, HANDLE job, HANDLE cancel, const fs::path &exe, const std::vector<std::wstring> &arguments,
                    const std::wstring &password, const fs::path &cwd = {},
                    const std::function<void(const std::string &)> &observe = {}, ProgressRange range = {});
