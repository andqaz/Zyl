// Формирует новую версию рядом с архивом и атомарно публикует её после сверки каталога.
#include "BatchUpdate.h"
#include <fstream>
#include <thread>
struct Stage
{
    // Путь удерживается до завершения обработки текущего объекта.
    fs::path path;

    ~Stage()
    {
        // Вариант файлового API с кодом ошибки позволяет проверить результат без исключения.
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static std::wstring Error(const ChildResult &r)
{
    return r.diagnostics.empty() ? L"7-Zip (" + std::to_wstring(r.code) + L")" : Wide(r.diagnostics);
}

static ChildResult Run(HWND w, const Operation &op, const std::vector<std::wstring> &args, const fs::path &cwd,
                       const std::function<void(const std::string &)> &observer = {})
{
    // Рабочий ввод для текущего этапа обновления архива.
    auto input = op.password.empty() ? L"" : op.password + L"\n" + op.password + L"\n" + op.password;
    auto command = args;
    if (op.codePage) command.insert(command.begin()+1, L"-mcp="+std::to_wstring(op.codePage));
    return RunCore(w, op.job.value, op.cancel.value, op.options.home / L"7z.exe", command, input, cwd, observer);
}

static CatalogMap Catalog(HWND w, Operation &op, const fs::path &archive)
{
    // Карта каталога индексируется по полному архивному имени.
    CatalogMap result;
    // Текущая запись технического листинга получает последующие поля.
    Record *current = nullptr;
    // Результат дочернего кодировщика включает выходной код и диагностику.
    auto r = Run(w, op, {L"l", L"-slt", L"-ba", L"-sccUTF-8", L"--", archive.wstring()}, op.options.home,
                 [&](const std::string &line) {
                     if (line.starts_with("Path = "))
                     {
                         // Имя проверяется по правилам пути внутри архива до обращения к файловой системе.
                         auto name = MemberPath(Wide(line.substr(7)));
                         // Позиция в упорядоченном каталоге используется для проверки совпадений.
                         auto [it, fresh] = result.try_emplace(name);
                         if (!fresh)
                             throw std::runtime_error("Duplicate archive entry");
                         current = &it->second;
                     }
                     else if (current)
                     {
                         if (line.starts_with("Size = "))
                             current->size = std::stoull(line.substr(7));
                         else if (line == "Folder = +" || line.starts_with("Attributes = D"))
                             current->folder = true;
                         else if (line == "Encrypted = +")
                             current->encrypted = true;
                         else if (line.starts_with("CRC = "))
                             current->crc = line.substr(6);
                     }
                 });
    if (r.code)
    {
        if (op.password.empty() && (r.diagnostics.find("password") != std::string::npos ||
                                    r.diagnostics.find("Break signaled") != std::string::npos))
            op.needsPassword = true;
        throw std::runtime_error(Utf8(Error(r)));
    }
    return result;
}

static bool Under(const std::wstring &name, const std::wstring &path)
{
    return name == path || (name.size() > path.size() && name.starts_with(path) && name[path.size()] == '/');
}

std::set<std::wstring> EncryptedMembers(Operation &op)
{
    // Имена записей сохраняются отдельно от командной строки.
    std::set<std::wstring> names;
    // Путь удерживается до завершения обработки текущего объекта.
    std::wstring path;
    // Результат дочернего кодировщика включает выходной код и диагностику.
    auto r = Run(nullptr, op, {L"l", L"-slt", L"-ba", L"-sccUTF-8", L"--", op.source.wstring()}, op.options.home,
                 [&](const std::string &line) {
                     if (line.starts_with("Path = "))
                     {
                         path = Wide(line.substr(7));
                         std::replace(path.begin(), path.end(), L'\\', L'/');
                     }
                     else if (line == "Encrypted = +")
                         names.insert(path);
                 });
    if (r.code)
        throw std::runtime_error(Utf8(Error(r)));
    return names;
}

static void ListFile(const fs::path &file, const std::vector<std::wstring> &entries)
{
    // Файл списка передаёт кодировщику по одному имени на строку.
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(file, std::ios::binary);
    for (auto &name : entries)
        out << Utf8(name) << "\n";
    out.close();
}

void UpdateArchive(HWND w, Operation &op)
{
    // Опрос события не задерживает обработку данных.
    auto cancelled = [&] { return WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0; };
    try
    {
        const bool batch = op.change == Operation::Change::Batch;
        if (op.selected.empty() && op.batch.empty())
            throw std::runtime_error("Empty selection");
        // Одно имя блокировки используется для всех способов изменения архива.
        auto lock = op.source.wstring() + L".zyl-save.lock";
        // Эксклюзивный дескриптор удерживает блокировку до конца операции.
        Handle gate(CreateFileW(lock.c_str(), DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
        if (gate.value == INVALID_HANDLE_VALUE)
            throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
        // Размер используется для сравнения с ожидаемым снимком.
        auto size = fs::file_size(op.source);
        // Снимок времени изменения сигнализирует о сторонней записи.
        auto stamp = fs::last_write_time(op.source);
        // Каталог до изменения служит основой для проверки результата.
        if (batch && (op.archiveSize != size || op.archiveStamp != stamp))
            throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
        auto before = Catalog(w, op, op.source);
        if (cancelled())
            return;
        // Итератор первой шифрованной записи нужен для проверки пароля.
        auto secret = before.end();
        // Позиция в упорядоченном каталоге используется для проверки совпадений.
        for (auto it = before.begin(); it != before.end(); ++it)
            if (it->second.encrypted && !it->second.folder &&
                (secret == before.end() || it->second.size < secret->second.size))
                secret = it;
        if (secret != before.end() && op.password.empty())
        {
            op.needsPassword = true;
            return;
        }
        // При обновлении сохраняется защита исходного архива.
        bool protectedArchive = secret != before.end() || !op.password.empty();
        if (secret != before.end())
        {
            // Результат дочернего кодировщика включает выходной код и диагностику.
            auto r = Run(w, op, {L"t", L"-spd", L"-sccUTF-8", L"-bso0", L"--", op.source.wstring(), secret->first},
                         op.options.home);
            if (r.code)
                throw std::runtime_error(Utf8(Error(r)));
        }
        // Системный идентификатор даёт операции отдельное имя, в том числе при одновременном запуске.
        GUID id;
        if (FAILED(CoCreateGuid(&id)))
            throw std::runtime_error("GUID");
        // GUID исключает совпадение временных имён между заданиями.
        wchar_t guid[40];
        StringFromGUID2(id, guid, 40);
        // Кандидат остаётся на томе исходного файла.
        auto stagePath = op.source.parent_path() / (std::wstring(L".zyl-change-") + guid);
        if (!fs::create_directory(stagePath))
            throw std::runtime_error("Workspace");
        // Владелец каталога отвечает за очистку после исключения.
        Stage stage{stagePath};
        // Рабочий ввод для текущего этапа обновления архива.
        auto input = stage.path / L"input";
        fs::create_directory(input);
        // Новую версию проверяем до замены исходного архива.
        auto candidate = stage.path / (L"result" + op.source.extension().wstring());
        // Список имён отделён от аргументов запуска.
        auto list = stage.path / L"names.txt";
        // Добавление и удаление используют одну схему проверки каталога.
        bool add = op.change == Operation::Change::Add;
        // Пользовательский бюджет ограничивает подготовку входных файлов.
        unsigned workers =
            op.options.packThreads ? op.options.packThreads : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        // Имена записей сохраняются отдельно от командной строки.
        std::vector<std::wstring> names;
        // Карта проверенных источников задаёт план упаковки.
        UpdateInputs inputs;
        // Модель ожидаемого каталога вычисляется до запуска кодировщика.
        auto expected = before;
        const bool edits = !batch || std::any_of(op.batch.begin(), op.batch.end(), [](const auto &c){return c.renameTo.empty();});
        if (batch) {
            if (edits) PlanBatch(op, input, workers, protectedArchive, expected, inputs, names);
        } else if (add)
        {
            inputs = PlanInputs(op);
            for (auto &[name, item] : inputs)
            {
                // Позиция в упорядоченном каталоге используется для проверки совпадений.
                auto it = before.find(name);
                if (it != before.end() && !(item.directory && it->second.folder))
                    throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + name));
                if (!item.directory)
                {
                    // Завершающий слеш отличает потомков от имён с общим началом.
                    const auto prefix = name + L"/";
                    // Упорядоченный поиск позволяет найти первого возможного потомка.
                    auto child = before.lower_bound(prefix);
                    if (child != before.end() && child->first.starts_with(prefix))
                        throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + name));
                }
                // Каждый префикс пути проверяется как потенциальная папка.
                for (auto slash = name.find(L'/'); slash != name.npos; slash = name.find(L'/', slash + 1))
                {
                    // Существующий файл не может стать родителем добавляемой записи.
                    auto parent = before.find(name.substr(0, slash));
                    if (parent != before.end() && !parent->second.folder)
                        throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + parent->first));
                }
                expected[name] = {item.size, item.directory, protectedArchive && !item.directory, {}};
            }
            for (auto &source : op.selected)
                names.push_back((op.folder.empty() ? L"" : MemberPath(op.folder) + L"/") +
                                fs::path(source).filename().wstring());
            // Общий каталог позволяет передать исходники без подготовки копий.
            auto common = fs::absolute(op.selected.front()).parent_path();
            // Прямой доступ возможен, если внутренние имена совпадают с исходными.
            bool direct = op.folder.empty() &&
                          std::all_of(op.selected.begin(), op.selected.end(),
                                      [&](const auto &path) { return fs::absolute(path).parent_path() == common; });
            if (direct)
                input = common;
            else
                PrepareInputs(op, inputs, input, workers);
        }
        else
        {
            for (auto &path : op.selected)
            {
                // Имя проверяется по правилам пути внутри архива до обращения к файловой системе.
                auto name = MemberPath(path);
                // Для удаления нужно подтвердить наличие записи или её потомков.
                bool found = false;
                // Позиция в упорядоченном каталоге используется для проверки совпадений.
                for (auto it = expected.lower_bound(name); it != expected.end() && it->first.starts_with(name);)
                {
                    if (Under(it->first, name))
                    {
                        it = expected.erase(it);
                        found = true;
                    }
                    else
                        ++it;
                }
                if (!found)
                    throw std::runtime_error(Utf8(name));
                names.push_back(name);
            }
        }
        if (cancelled())
            return;
        auto renames = PlanRenames(op, expected);
        auto intermediate = edits && !renames.empty() ? stage.path / (L"edited" + op.source.extension().wstring()) : candidate;
        if (edits) {
            ListFile(list, names);
            // Кодировщику передаются только нужные ключи для текущей операции.
            std::vector<std::wstring> args = {batch ? L"u" : add ? L"a" : L"d",
                                              L"-spd",
                                              L"-ssc",
                                              L"-scsUTF-8",
                                              L"-sccUTF-8",
                                              L"-bso0",
                                              L"-bsp1",
                                              L"-u-",
                                              batch ? L"-up1q0r2x2y2z2w2!" + intermediate.wstring() : add ? L"-up1q1r2x2y2z2w2!" + intermediate.wstring()
                                                  : L"-u!" + intermediate.wstring(),
                                              L"-mmt=" + std::to_wstring(workers),
                                              L"-i@" + list.wstring()};
            if (batch || add)
                args.push_back(L"-mx=" + std::to_wstring(1 + 4 * op.options.level));
            if ((batch || add) && !_wcsicmp(op.source.extension().c_str(), L".zip"))
                args.push_back(L"-mcu=on");
            if (protectedArchive)
            {
                args.push_back(L"-p");
                if (!_wcsicmp(op.source.extension().c_str(), L".7z"))
                    args.push_back(L"-mhe=on");
                else if (batch || add)
                    args.push_back(L"-mem=AES256");
            }
            args.insert(args.end(), {L"--", op.source.wstring()});
            // Результат дочернего кодировщика включает выходной код и диагностику.
            auto r = Run(w, op, args, input);
            if (cancelled())
                return;
            if (r.code)
                throw std::runtime_error(Utf8(Error(r)));
        }
        if (!renames.empty()) {
            std::vector<std::wstring> args{L"rn", L"-spd", L"-ssc", L"-sccUTF-8", L"-bsp1", L"-u-", L"-u!" + candidate.wstring()};
            if (protectedArchive) {
                args.push_back(L"-p");
                if (!_wcsicmp(op.source.extension().c_str(), L".7z")) args.push_back(L"-mhe=on");
            }
            if (!_wcsicmp(op.source.extension().c_str(), L".zip")) args.push_back(L"-mcu=on");
            // Пары имён могут превышать лимит строки CreateProcess. Оба пути
            // абсолютные, имена из архива передаём только как данные списка.
            ListFile(list, renames);
            args.insert(args.end(), {L"-scsUTF-8", fs::absolute(edits ? intermediate : op.source).wstring(),
                                     L"@" + list.wstring()});
            auto result = Run(w, op, args, input);
            if (cancelled()) return;
            if (result.code) throw std::runtime_error(Utf8(Error(result)));
        }
        // Фактический каталог кандидата сверяется с ожидаемым.
        auto actual = Catalog(w, op, candidate);
        if (cancelled())
            return;
        for (auto &[name, record] : expected)
        {
            // Позиция в упорядоченном каталоге используется для проверки совпадений.
            auto it = actual.find(name);
            if (it == actual.end() || it->second.size != record.size || it->second.folder != record.folder ||
                (!record.folder && record.size != 0 && it->second.encrypted != record.encrypted) ||
                (!record.crc.empty() && it->second.crc != record.crc))
                throw std::runtime_error("Verification: " + Utf8(name));
        }
        for (auto &[name, record] : actual)
            if (!expected.contains(name))
                throw std::runtime_error("Unexpected entry: " + Utf8(name));
        for (auto &[name, item] : inputs)
            if (!item.directory &&
                (fs::file_size(item.source) != item.size || fs::last_write_time(item.source) != item.modified))
                throw std::runtime_error("Input changed: " + Utf8(name));
        // Кратковременное чтение каталога оболочкой может пересечься с атомарной заменой.
        auto deadline = GetTickCount64() + 1500;
        for (;;)
        {
            if (cancelled())
                return;
            if (fs::file_size(op.source) != size || fs::last_write_time(op.source) != stamp)
                throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
            op.sourceGuard.reset();
            if (ReplaceFileW(op.source.c_str(), candidate.c_str(), nullptr, 0, nullptr, nullptr))
                break;
            // Код ошибки сохраняется сразу после отказа, пока следующий вызов Win32 его не изменил.
            auto error = GetLastError();
            if (error != ERROR_SHARING_VIOLATION || GetTickCount64() >= deadline)
                throw std::system_error(error, std::system_category());
            WaitForSingleObject(op.cancel.value, 50);
        }
        op.published = op.source;
    }
    catch (const std::exception &e)
    {
        if (!cancelled() && !op.needsPassword)
            op.error = Wide(e.what());
    }
}
