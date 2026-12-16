// Объединяет распакованное дерево с существующим каталогом. Журнал переименований позволяет
// вернуть прежние файлы при отмене и не требует второй копии распакованных данных.
#include "ExtractMerge.h"
#include "resource.h"
#ifdef ZYL_WINUI
#include "../WinUIPrototype/ProtectedOutput.h"
#endif
#include <memory>
#include <system_error>

namespace
{
DWORD Attributes(const fs::path &p)
{
    // Маска атрибутов отличает каталог и точку повторной обработки от обычного файла.
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES && GetLastError() != ERROR_FILE_NOT_FOUND &&
        GetLastError() != ERROR_PATH_NOT_FOUND)
        throw std::system_error(GetLastError(), std::system_category());
    return a;
}

bool Directory(DWORD a)
{
    return (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

struct Rename
{
    // Откат переносит путь to обратно в from в обратном порядке журнала.
    fs::path from, to;
};
class Merge
{
    // Окно прогресса показывает запрос о конфликте на своём UI-потоке.
    HWND owner;
    bool deferred;
#ifdef ZYL_WINUI
    protected_output::Moves pending;
#endif
    // Операция владеет событием отмены и принимает результат публикации.
    Operation &op;
    // Начинаем с пользовательской настройки. Флажок в диалоге меняет решение для последующих конфликтов.
    ConflictAction policy;
    // Журнал хранит успешные перемещения в порядке выполнения. Откат читает его с конца.
    std::vector<Rename> changes;
    // Старые версии остаются на том же томе до успешного завершения слияния.
    std::vector<fs::path> backups;
    // Пока выполняется операция, уже проверенные каталоги нельзя заменить ссылкой.
    std::vector<std::unique_ptr<Handle>> directories;

    void CheckCancel()
    {
        if (WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
            throw std::runtime_error("Cancelled");
    }

    void Move(const fs::path &from, const fs::path &to)
    {
        CheckCancel();
#ifdef ZYL_WINUI
        if (deferred)
        {
            pending.emplace_back(from, to);
            return;
        }
#endif
        changes.push_back({from, to});
        if (!MoveFileExW(from.c_str(), to.c_str(), 0))
        {
            // Сохраняем код Win32 до изменения журнала.
            auto error = GetLastError();
            changes.pop_back();
            throw std::system_error(error, std::system_category());
        }
    }

    void LockDirectory(const fs::path &dir)
    {
        // Отсутствие FILE_SHARE_DELETE удерживает имя каталога до конца операции.
        auto lock = std::make_unique<Handle>(
            CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        // Атрибуты проверяются на открытом объекте, который останется заблокированным.
        BY_HANDLE_FILE_INFORMATION info{};
        if (lock->value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(lock->value, &info))
            throw std::system_error(GetLastError(), std::system_category());
        if (!Directory(info.dwFileAttributes))
            throw std::runtime_error(Utf8(dir.wstring()));
        directories.push_back(std::move(lock));
    }

    ConflictAction Decide(const fs::path &dest, bool replace)
    {
        if (policy != ConflictAction::Ask)
            return policy == ConflictAction::Replace && !replace ? ConflictAction::KeepBoth : policy;
        // SendMessage синхронен: адрес запроса действителен, пока UI выбирает ответ.
        ConflictPrompt prompt{dest, replace};
        if (op.resolveConflict)
            op.resolveConflict(prompt);
        else
            SendMessageW(owner, WM_ZYL_CONFLICT, 0, (LPARAM)&prompt);
        if (prompt.choice == ConflictAction::Ask)
        {
            SetEvent(op.cancel.value);
            CheckCancel();
        }
        if (prompt.applyAll)
            policy = prompt.choice;
        return prompt.choice;
    }

    fs::path BackupName(const fs::path &dest)
    {
        // Системный идентификатор даёт операции отдельное имя, в том числе при одновременном запуске.
        GUID id{};
        if (FAILED(CoCreateGuid(&id)))
            throw std::runtime_error("GUID");
        // Текстовый GUID входит во временное имя старой версии рядом с назначением.
        wchar_t guid[40];
        StringFromGUID2(id, guid, 40);
        return dest.parent_path() / (std::wstring(L".zyl-backup-") + guid);
    }

  public:
    Merge(HWND w, Operation &o, bool fallback) : owner(w), deferred(fallback), op(o), policy(o.options.conflict)
    {
    }

    void Children(const fs::path &src, const fs::path &dest)
    {
        LockDirectory(dest);
        // Сначала фиксируем имена: перенос детей меняет каталог, по которому идёт обход.
        std::vector<fs::path> names;
        for (const auto &item : fs::directory_iterator(src))
            names.push_back(item.path().filename());
        std::sort(names.begin(), names.end());
        for (const auto &name : names)
            Entry(src / name, dest / name);
    }

    fs::path Entry(const fs::path &src, const fs::path &dest)
    {
        CheckCancel();
        // Атрибуты уже существующего назначения определяют вид конфликта.
        DWORD have = Attributes(dest);
        if (have == INVALID_FILE_ATTRIBUTES)
        {
            Move(src, dest);
            return dest;
        }
        // Тип входящего объекта определяет, можно ли объединить папки.
        DWORD incoming = Attributes(src);
        if (Directory(incoming) && Directory(have))
        {
            Children(src, dest);
            return dest;
        }
        // Заменять можно только обычный файл. Сам открытый архив тоже должен пережить распаковку.
        const bool replace = !(have & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                             !(incoming & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                             !fs::equivalent(dest, op.source);
        // Решение относится к этой паре путей.
        auto action = Decide(dest, replace);
        if (action == ConflictAction::Skip)
            return dest;
        if (action == ConflictAction::Replace)
        {
            // Старая версия остаётся доступной для отката до успешного окончания.
            if (deferred)
            {
                Move(src, dest);
                return dest;
            }
            auto backup = BackupName(dest);
            backups.push_back(backup);
            Move(dest, backup);
            Move(src, dest);
            return dest;
        }
        // При сохранении обоих файлов номер вставляется перед расширением.
        const auto extension = Directory(incoming) ? fs::path() : dest.extension();
        // Для папки сохраняем всё имя, включая точки.
        const auto stem = Directory(incoming) ? dest.filename() : dest.stem();
        // У исходного имени номер один подразумевается, первая копия получает два.
        for (unsigned n = 2;; ++n)
        {
            CheckCancel();
            // Имя проверяется и среди опубликованных, и среди ожидающих объектов.
            auto name = stem.wstring() + L" (" + std::to_wstring(n) + L")" + extension.wstring();
            // Имя должно быть свободно и в назначении, и среди ещё не опубликованных соседей.
            auto target = dest.parent_path() / name;
            if (Attributes(target) != INVALID_FILE_ATTRIBUTES ||
                Attributes(src.parent_path() / name) != INVALID_FILE_ATTRIBUTES)
                continue;
            Move(src, target);
            return target;
        }
    }

    void Rollback()
    {
        // Обратный обход восстанавливает дочерние пути до их родителей.
        for (auto it = changes.rbegin(); it != changes.rend(); ++it)
            if (!MoveFileExW(it->to.c_str(), it->from.c_str(), 0))
            {
                if (op.error.empty())
                    op.error = op.options.text(L"RestoreFailed");
                op.error += L"\\n" + it->to.wstring();
            }
        if (!op.error.empty())
            throw std::runtime_error(Utf8(op.error));
    }

    void Finish(fs::path &result, bool contents)
    {
#ifdef ZYL_WINUI
        if (deferred)
            result = protected_output::Publish(op, pending, result, owner, contents);
#endif
        for (const auto &backup : backups)
        {
            // Атрибут только для чтения может мешать удалению резервной версии.
            DWORD attributes = Attributes(backup);
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
                SetFileAttributesW(backup.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
            if (!DeleteFileW(backup.c_str()))
                throw std::runtime_error(Utf8(op.options.text(L"BackupCleanup") + L"\\n" + backup.wstring()));
        }
    }
};
} // namespace

void PublishExtracted(HWND owner, Operation &op, const fs::path &source, const fs::path &destination, bool contents, bool fallback)
{
    Merge merge(owner, op, fallback);
    // После «Сохранить оба» фактическое назначение отличается от запрошенного.
    fs::path result = destination;
    try
    {
        if (contents)
            merge.Children(source, destination);
        else
            result = merge.Entry(source, destination);
        if (WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
            throw std::runtime_error("Cancelled");
    }
#ifdef ZYL_WINUI
    catch (const std::system_error &error)
    {
        merge.Rollback();
        // Вложенная папка может требовать прав даже при доступном для записи корне.
        if (fallback || error.code().value() != ERROR_ACCESS_DENIED ||
            WaitForSingleObject(op.cancel.value, 0) != WAIT_TIMEOUT)
            throw;
        return PublishExtracted(owner, op, source, destination, contents, true);
    }
#endif
    catch (...)
    {
        merge.Rollback();
        throw;
    }
    merge.Finish(result, contents);
    op.published = std::move(result);
}
