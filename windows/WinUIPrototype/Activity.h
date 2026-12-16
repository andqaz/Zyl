// Состояние одной операции и команды центра. Общий журнал связывает процессы
// Проводника и WinUI без постоянно работающего фонового приложения.
#pragma once
#include "../Progress/Operation.h"
#include <chrono>
#include <vector>

namespace transfer
{
enum class State : unsigned
{
    Empty,
    Queued,
    Running,
    Paused,
    Waiting,
    Done,
    Cancelled,
    Failed,
    Interrupted
};
enum class Request : unsigned
{
    None,
    Pause,
    Resume,
    Cancel
};
enum class Kind : unsigned
{
    Pack,
    Extract,
    Test,
    Repair,
    Edit,
    Convert
};

/// Данные фиксированного размера для общей памяти. Содержат только имена, без путей и паролей.
struct Snapshot
{
    wchar_t id[37], archive[260], file[260];
    uint64_t created, updated, elapsed, size, birth;
    DWORD pid;
    Kind kind;
    State state;
    Request request;
    int percent;
    bool canPause;
    bool Active() const
    {
        return state >= State::Queued && state <= State::Waiting;
    }
};

/// Публикует состояния из управляющего потока. При досрочном выходе освобождает активную запись.
class Activity
{
    Snapshot data{};
    std::chrono::steady_clock::time_point next{};
    void Publish();

  public:
    Activity() = default;
    Activity(const Activity &) = delete;
    ~Activity();
    /// Регистрирует операцию до ожидания свободного места в очереди.
    void Begin(const Operation &job);
    /// Под общим мьютексом забирает только прежнюю неудачную попытку.
    /// Устаревший снимок или повтор из второго окна отклоняются.
    bool Restart(const Snapshot &previous);
    /// Сохраняет прогресс и забирает запрос пользователя только для этого задания.
    Request Update(State state, int percent, std::wstring_view file, uint64_t elapsed, bool canPause);
    /// Завершает запись, сохраняя фактическое имя после разрешения конфликтов.
    void Finish(const Operation &job, State state, uint64_t elapsed);
    std::wstring Id() const
    {
        return data.id;
    }
};
/// Получает актуальный список, применяет лимит истории и отмечает остановленные процессы.
std::vector<Snapshot> Activities();
/// При занятом журнале возвращает false и сохраняет предыдущий снимок интерфейса.
bool ReadActivities(std::vector<Snapshot> &rows);
/// Очищает только завершённые попытки, показанные пользователю перед нажатием.
void ClearFinished(const std::vector<Snapshot> &displayed);
/// Удаляет из журнала только завершённую запись с указанным идентификатором.
/// Возвращает false, если запись недоступна или задание ещё выполняется.
bool Dismiss(std::wstring_view id);
/// Передаёт действие только активной операции с указанным идентификатором.
bool Control(std::wstring_view id, Request request);
/// Передаёт фокус уже открытому окну или оставляет команду новому экземпляру.
bool FocusCenter(std::wstring_view id);
/// Регистрирует окно и забирает ожидающий переход к карточке.
std::wstring CenterRequest(HWND window, bool detach = false);
/// Возвращает предложенный или окончательный путь архива без изменения задания.
fs::path ArchivePath(const Operation &job, bool finished);
} // namespace transfer
