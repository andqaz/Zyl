// Подготавливает только добавляемые записи. Независимые файлы обрабатываются ограниченным пулом потоков.
#include "UpdateInputs.h"
#include <atomic>
#include <future>
#include <system_error>

std::wstring MemberPath(std::wstring name)
{
    std::replace(name.begin(), name.end(), L'\\', L'/');
    while (!name.empty() && name.back() == L'/')
        name.pop_back();

    fs::path path(name);
    if (name.empty() || path.has_root_path() || name.find(L"//") != name.npos ||
        name.find_first_of(L":*?\"<>|") != name.npos)
        throw std::runtime_error("Invalid archive path");
    for (auto c : name)
        if (c < 32)
            throw std::runtime_error("Invalid archive path");
    for (auto &part : path)
    {
        // Компоненты проверяются по отдельности, до построения пути назначения.
        auto s = part.wstring();
        if (s.empty() || s.back() == L'.' || s.back() == L' ')
            throw std::runtime_error("Invalid archive path");
        // Имена устройств Windows остаются зарезервированными при добавлении расширения.
        auto stem = s.substr(0, s.find(L'.'));
        CharUpperBuffW(stem.data(), (DWORD)stem.size());
        if (stem == L"NUL" || stem == L"CON" || stem == L"AUX" || stem == L"PRN" || stem == L"CONIN$" ||
            stem == L"CONOUT$" ||
            (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             wcschr(L"123456789¹²³", stem[3])))
            throw std::runtime_error("Invalid archive path");
    }
    return name;
}

static UpdateInputs CollectInputs(const Operation &op, const fs::path &excluded, const std::vector<std::wstring> &paths,
                                  const std::wstring &folder, const std::wstring &target)
{
    // План связывает внутреннее имя с проверенным источником.
    UpdateInputs inputs;
    // Канонический путь нужен для исключения исходного архива из входов.
    auto archive = fs::canonical(excluded.empty() ? op.source : excluded);
    // Каждое допустимое имя попадает в план ровно один раз.
    auto insert = [&](const fs::path &src, const std::wstring &member) {
        if (WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
            throw std::runtime_error("Cancelled");
        // Маска атрибутов отличает каталог и точку повторной обработки от обычного файла.
        auto attr = GetFileAttributesW(src.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || attr & FILE_ATTRIBUTE_REPARSE_POINT)
            throw std::runtime_error("Unsupported link: " + Utf8(src.wstring()));
        // Папка попадает в план и при отсутствии дочерних файлов.
        bool dir = fs::is_directory(src);
        if (!dir && !fs::is_regular_file(src))
            throw std::runtime_error("Invalid file");
        // Имя проверяется по правилам пути внутри архива до обращения к файловой системе.
        auto [it, ok] = inputs.emplace(MemberPath(member),
                                       UpdateInput{src, dir, dir ? 0 : fs::file_size(src), fs::last_write_time(src)});
        if (!ok)
            throw std::runtime_error("Duplicate: " + Utf8(member));
    };
    for (auto &value : paths)
    {
        // Нормализованный путь устраняет неоднозначность относительных компонентов.
        fs::path src = fs::absolute(value).lexically_normal();
        if (fs::equivalent(src, archive))
            throw std::runtime_error("Archive is an input");
        if (fs::is_directory(src))
        {
            // Проверяем, не захватит ли рекурсивный обход сам архив.
            auto rel = fs::relative(archive, src);
            if (!rel.empty() && !rel.is_absolute() && *rel.begin() != L"..")
                throw std::runtime_error("Archive is inside the input directory");
        }
        // Имя проверяется по правилам пути внутри архива до обращения к файловой системе.
        auto prefix = target.empty() ? (folder.empty() ? L"" : MemberPath(folder) + L"/") + src.filename().wstring() : MemberPath(target);
        insert(src, prefix);
        if (fs::is_directory(src))
            for (auto &child : fs::recursive_directory_iterator(src))
                insert(child.path(), prefix + L"/" + child.path().lexically_relative(src).generic_wstring());
    }
    return inputs;
}

UpdateInputs PlanInputs(const Operation &op, const fs::path &excluded)
{
    return CollectInputs(op, excluded, op.selected, op.folder, {});
}

UpdateInputs BatchInputs(const Operation &op, const PendingChange &change)
{
    return CollectInputs(op, op.source, {change.source.wstring()}, {}, change.member);
}

static DWORD CALLBACK CopyProgress(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE,
                                   HANDLE, LPVOID cancel)
{
    return WaitForSingleObject((HANDLE)cancel, 0) == WAIT_OBJECT_0 ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

void PrepareInputs(const Operation &op, const UpdateInputs &inputs, const fs::path &root, unsigned workers)
{
    // Пары путей для обработки после создания родительских папок.
    std::vector<std::pair<fs::path, fs::path>> files;
    for (auto &[name, input] : inputs)
    {
        // Путь в рабочем дереве повторяет имя внутри архива.
        auto dest = root / name;
        if (input.directory)
            fs::create_directories(dest);
        else
        {
            fs::create_directories(dest.parent_path());
            files.emplace_back(input.source, dest);
        }
    }
    // Следующая пара выдаётся свободному работнику атомарно.
    std::atomic_size_t index{};
    // Завершение подготовки всех входов предшествует запуску кодировщика.
    std::vector<std::future<void>> tasks;
    // Запускаем не больше работников, чем есть отдельных файлов.
    for (size_t n = 0; n < std::min<size_t>(workers, files.size()); ++n)
        tasks.emplace_back(std::async(std::launch::async, [&] {
            for (;;)
            {
                // Индекс закрепляет одну пару путей за одним работником.
                auto i = index.fetch_add(1);
                if (i >= files.size() || WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
                    return;
                // Первый путь задаёт источник данных, второй — имя в рабочем дереве. Путь в рабочем дереве повторяет имя внутри архива.
                auto &[source, dest] = files[i];
                if (!(GetFileAttributesW(source.c_str()) & FILE_ATTRIBUTE_READONLY) &&
                    CreateHardLinkW(dest.c_str(), source.c_str(), nullptr))
                    continue;
                if (op.currentFile) op.currentFile(source.native());
                if (!CopyFileExW(source.c_str(), dest.c_str(), CopyProgress, op.cancel.value, nullptr,
                                 COPY_FILE_FAIL_IF_EXISTS))
                    throw std::system_error(GetLastError(), std::system_category());
                // Маска атрибутов отличает каталог и точку повторной обработки от обычного файла.
                auto attrs = GetFileAttributesW(dest.c_str());
                if (attrs & FILE_ATTRIBUTE_READONLY)
                    SetFileAttributesW(dest.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
            }
        }));
    for (auto &t : tasks)
        t.get();
}
