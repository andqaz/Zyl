// Формирует команды упаковки и распаковки, очищает рабочий каталог и публикует результат одним переименованием.
#include "../Updater/UpdateRequest.h"
#include "../../shared/formats.h"
#include "Operation.h"
#include "ExtractMerge.h"
#include "UpdateInputs.h"
#include "resource.h"
#include <algorithm>
#include <cwctype>
#include <thread>
#include <system_error>

static bool PasswordError(std::wstring message)
{
    std::transform(message.begin(), message.end(), message.begin(), ::towlower);
    for (auto word : {L"password", L"break signaled", L"encrypt", L"парол", L"шифр"})
        if (message.find(word) != message.npos)
            return true;
    return false;
}

// В автоматическом режиме убираем каталоги-обёртки вокруг единственного
// обычного файла. Точки повторной обработки не обходим.
static fs::path SingleFileOrDirectory(const fs::path &root)
{
    auto current = root;
    while (true)
    {
        fs::directory_iterator it(current), end;
        if (it == end)
            return root;
        auto child = it->path();
        if (++it != end)
            return root;
        DWORD attributes = GetFileAttributesW(child.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return root;
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return child;
        current = std::move(child);
    }
}

static fs::path Publish(const fs::path &candidate, fs::path target, bool file)
{
    // Первое имя сохраняет исходное написание, суффикс появляется со второй попытки.
    for (unsigned index = 1;; ++index)
    {
        // На каждой попытке строим новое имя от исходного target.
        auto dest = target;
        if (index > 1)
        {
            // Номер вставляется до расширения файла.
            auto suffix = L" (" + std::to_wstring(index) + L")";
            const auto *type = file ? zylFormatForPath(target.c_str()) : nullptr;
            auto ext = type ? L"." + std::wstring(type->ext) : target.extension().wstring();
            auto base = target.filename().wstring();
            dest = file ? target.parent_path() / (base.substr(0, base.size()-ext.size()) + suffix + ext)
                        : fs::path(target.wstring() + suffix);
        }
        if (MoveFileExW(candidate.c_str(), dest.c_str(), 0))
            return dest;
        // Код ошибки сохраняется сразу после отказа, пока следующий вызов Win32 его не изменил.
        auto code = GetLastError();
        if (code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS &&
            !(code == ERROR_ACCESS_DENIED && fs::exists(dest)))
            throw std::system_error(code, std::system_category());
    }
}

void Execute(HWND window, Operation &op)
{
    zylupdate::ArchiveWork updateActivity(op.options.home);
    // Рабочий каталог удерживается до публикации или очистки при ошибке.
    fs::path stage;
    try
    {
        if (op.extractSelection)
        {
            op.extractSelection(window, op);
            PostMessageW(window, WM_ZYL_FINISH, 0, 0);
            return;
        }
        if (op.change != Operation::Change::None)
        {
            UpdateArchive(window, op);
            PostMessageW(window, WM_ZYL_FINISH, 0, 0);
            return;
        }
        if (op.test)
        {
            // Код завершения и диагностика возвращаются вместе.
            const auto *type = zylFormatForPath(op.source.c_str());
            bool stream = type && (!wcsncmp(type->ext,L"tar",3) || !wcscmp(type->role,L"alias") || !wcscmp(type->role,L"single"));
            std::vector<std::wstring> args = stream
                ? std::vector<std::wstring>{L"check-stream", L"--", op.source.wstring()}
                : std::vector<std::wstring>{L"t", L"-bso0", L"-bsp1", L"-sccUTF-8", L"-spd", L"--", op.source.wstring()};
            auto result = RunCore(window, op.job.value, op.cancel.value, op.options.home / (stream ? L"zyl.exe" : L"7z.exe"), args, op.password);
            if (WaitForSingleObject(op.cancel.value, 0) != WAIT_OBJECT_0)
            {
                if (!result.code)
                    op.verified = true;
                else
                {
                    // Текст декодера переводится из UTF-8 для интерфейса Win32.
                    auto detail = Wide(result.diagnostics);
                    if (op.password.empty() && PasswordError(detail))
                        op.needsPassword = true;
                    else
                        op.error = op.options.text(L"TestFailed") + L"\n" + detail;
                }
            }
            PostMessageW(window, WM_ZYL_FINISH, 0, 0);
            return;
        }
        // Результат готовится на томе конечного назначения.
        auto parent = op.output.empty() ? op.source.parent_path() : op.output.parent_path();
        if (parent.empty() || op.source.filename().empty())
            throw std::runtime_error("Invalid source path");
        // Системный идентификатор даёт операции отдельное имя, в том числе при одновременном запуске.
        GUID id{};
        if (FAILED(CoCreateGuid(&id)))
            throw std::runtime_error("CoCreateGuid");
        // Идентификатор отделяет рабочие файлы одновременно запущенных заданий.
        wchar_t guid[40];
        StringFromGUID2(id, guid, 40);
        // Путь предназначен только этой операции.
        auto unique = parent / (std::wstring(L".zyl-work-") + guid);
        if (!fs::create_directory(unique))
            throw std::runtime_error("Cannot create workspace");
        stage = unique;
        // Проверка события отмены не блокирует рабочего.
        auto stopped = [&] { return WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0; };
        // Базовое имя архива участвует в выборе выходного каталога.
        auto stem = op.source.stem().wstring();
        if (stem.empty() || stem == L".")
            stem = L"Archive";
        bool separateFolder = false;
        if (!op.create)
        {
            const fs::path base(stem);
            const auto inner = base.extension().wstring();
            const auto name = base.stem().wstring();
            if ((!_wcsicmp(inner.c_str(), L".deb") || !_wcsicmp(inner.c_str(), L".tar")) &&
                !name.empty() && name != L"." && name != L"..")
            {
                stem = name;
                separateFolder = true;
            }
        }
        // target задаёт назначение пользователя, candidate содержит подготовленный результат.
        fs::path target = op.output, candidate;
        if (op.create && target.empty())
            target = parent / ((fs::is_directory(op.source) ? op.source.filename().wstring() : stem) +
                               (L"." + std::wstring(zylDefaultFormat(op.options.format)->ext)));
        // Для нескольких входов создаём дерево только выбранных имён. На одном томе
        // PrepareInputs использует жёсткие ссылки, а кодеки получают обычный корень.
        fs::path input = op.source;
        if (op.create && !op.selected.empty())
        {
            const auto inputs = PlanInputs(op, stage);
            input = stage / L"inputs";
            fs::create_directory(input);
            PrepareInputs(op, inputs, input, op.options.packThreads ? op.options.packThreads :
                          std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
        }
        for (;;)
        {
            if (stopped())
                break;
            // Аргументы формируются отдельно от секретов, передаваемых через stdin.
            std::vector<std::wstring> args;
            if (op.create)
            {
                const auto *type = zylFormatForPath(target.c_str());
                candidate = stage / (type ? L"output." + std::wstring(type->ext) : L"output" + target.extension().wstring());
                args = {L"pack",   L"-progress",
                        L"-j",     std::to_wstring(op.options.packThreads),
                        L"-level", std::to_wstring(1 + 4 * op.options.level)};
                if (!op.password.empty())
                    args.push_back(L"-password");
            }
            else
            {
                candidate = stage / stem;
                args = {L"extract", L"-smart", L"-progress", L"-j", std::to_wstring(op.options.extractThreads)};
                if (op.codePage) args.insert(args.end(), {L"-cp", std::to_wstring(op.codePage)});
                if (!op.options.smart)
                    args.push_back(L"-wrap");
                if (!op.password.empty())
                    args.push_back(L"-native");
            }
            args.insert(args.end(), {L"--", input.wstring(), candidate.wstring()});
            // Код завершения и диагностика возвращаются вместе.
            auto result =
                RunCore(window, op.job.value, op.cancel.value, op.options.home / L"zyl.exe", args, op.password);
            if (stopped())
                break;
            if (result.code)
            {
                // Сообщение кодировщика нужно для запроса пароля или показа ошибки.
                auto message = Wide(result.diagnostics);
                if (!op.create && op.password.empty() && PasswordError(message))
                {
                    op.needsPassword = true;
                    break;
                }
                op.error = message.empty() ? L"Zyl (" + std::to_wstring(result.code) + L")" : message;
                break;
            }
            if (!op.create)
            {
                // Один корневой каталог можно опубликовать напрямую.
                auto entries = fs::directory_iterator(stage);
                if (entries == fs::directory_iterator{} || !entries->is_directory())
                    throw std::runtime_error("Missing extracted directory");
                candidate = op.options.smart ? SingleFileOrDirectory(entries->path()) : entries->path();
                target = parent / candidate.filename();
            }
            if (op.create && op.destinationMode != Operation::Destination::Automatic) {
                DWORD flags = op.destinationMode == Operation::Destination::Replace ? MOVEFILE_REPLACE_EXISTING : 0;
                if (!MoveFileExW(candidate.c_str(), target.c_str(), flags))
                    throw std::system_error(GetLastError(), std::system_category());
                op.published = target;
            } else if (!op.create && separateFolder && candidate == stage / stem && fs::is_directory(candidate))
                op.published = Publish(candidate, target, false);
            else if (op.create)
                op.published = Publish(candidate, target, true);
            else
                PublishExtracted(window, op, candidate, target, false);
            break;
        }
    }
    catch (const std::exception &e)
    {
        if (WaitForSingleObject(op.cancel.value, 0) != WAIT_OBJECT_0)
            op.error = Wide(e.what());
    }
    if (!stage.empty())
    {
        // Вариант файлового API с кодом ошибки позволяет проверить результат без исключения.
        std::error_code ec;
        fs::remove_all(stage, ec);
        if (ec && op.error.empty())
            op.error = stage.wstring() + L"\n" + Wide(ec.message());
    }
    PostMessageW(window, WM_ZYL_FINISH, 0, 0);
}

void InitJob(Operation &op)
{
    op.job.value = CreateJobObjectW(nullptr, nullptr);
    op.cancel.value = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // Закрытие последнего дескриптора задания завершает дерево процессов.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!op.job.value || !op.cancel.value ||
        !SetInformationJobObject(op.job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        throw std::system_error(GetLastError(), std::system_category());
}
