// Формирует новую версию рядом с архивом и атомарно публикует её после сверки каталога.
#include "UpdateInputs.h"
#include <fstream>
#include <thread>
struct Record
{
    uintmax_t size = 0;
    bool folder = false, encrypted = false;
    std::string crc;
};
using CatalogMap = std::map<std::wstring, Record>;
struct Stage
{
    fs::path path;

    ~Stage()
    {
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
    auto input = op.password.empty() ? L"" : op.password + L"\n" + op.password + L"\n" + op.password;
    return RunCore(w, op.job.value, op.cancel.value, op.options.home / L"7z.exe", args, input, cwd, observer);
}

static CatalogMap Catalog(HWND w, Operation &op, const fs::path &archive)
{
    CatalogMap result;
    Record *current = nullptr;
    auto r = Run(w, op, {L"l", L"-slt", L"-ba", L"-sccUTF-8", L"--", archive.wstring()}, op.options.home,
                 [&](const std::string &line) {
                     if (line.starts_with("Path = "))
                     {
                         auto name = MemberPath(Wide(line.substr(7)));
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
    std::set<std::wstring> names;
    std::wstring path;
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
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(file, std::ios::binary);
    for (auto &name : entries)
        out << Utf8(name) << "\n";
    out.close();
}

void UpdateArchive(HWND w, Operation &op)
{
    auto cancelled = [&] { return WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0; };
    try
    {
        if (op.selected.empty())
            throw std::runtime_error("Empty selection");
        auto lock = op.source.wstring() + L".zyl-save.lock";
        Handle gate(CreateFileW(lock.c_str(), DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
        if (gate.value == INVALID_HANDLE_VALUE)
            throw std::runtime_error(Utf8(op.options.text(L"UpdateLocked")));
        auto size = fs::file_size(op.source);
        auto stamp = fs::last_write_time(op.source);
        auto before = Catalog(w, op, op.source);
        if (cancelled())
            return;
        auto secret = before.end();
        for (auto it = before.begin(); it != before.end(); ++it)
            if (it->second.encrypted && !it->second.folder &&
                (secret == before.end() || it->second.size < secret->second.size))
                secret = it;
        if (secret != before.end() && op.password.empty())
        {
            op.needsPassword = true;
            return;
        }
        bool protectedArchive = secret != before.end() || !op.password.empty();
        if (secret != before.end())
        {
            auto r = Run(w, op, {L"t", L"-spd", L"-sccUTF-8", L"-bso0", L"--", op.source.wstring(), secret->first},
                         op.options.home);
            if (r.code)
                throw std::runtime_error(Utf8(Error(r)));
        }
        GUID id;
        if (FAILED(CoCreateGuid(&id)))
            throw std::runtime_error("GUID");
        wchar_t guid[40];
        StringFromGUID2(id, guid, 40);
        auto stagePath = op.source.parent_path() / (std::wstring(L".zyl-change-") + guid);
        if (!fs::create_directory(stagePath))
            throw std::runtime_error("Workspace");
        Stage stage{stagePath};
        auto input = stage.path / L"input";
        fs::create_directory(input);
        auto candidate = stage.path / (L"result" + op.source.extension().wstring());
        auto list = stage.path / L"names.txt";
        bool add = op.change == Operation::Change::Add;
        unsigned workers =
            op.options.packThreads ? op.options.packThreads : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        std::vector<std::wstring> names;
        UpdateInputs inputs;
        auto expected = before;
        if (add)
        {
            inputs = PlanInputs(op);
            for (auto &[name, item] : inputs)
            {
                auto it = before.find(name);
                if (it != before.end() && !(item.directory && it->second.folder))
                    throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + name));
                if (!item.directory)
                {
                    const auto prefix = name + L"/";
                    auto child = before.lower_bound(prefix);
                    if (child != before.end() && child->first.starts_with(prefix))
                        throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + name));
                }
                for (auto slash = name.find(L'/'); slash != name.npos; slash = name.find(L'/', slash + 1))
                {
                    auto parent = before.find(name.substr(0, slash));
                    if (parent != before.end() && !parent->second.folder)
                        throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + parent->first));
                }
                expected[name] = {item.size, item.directory, protectedArchive && !item.directory, {}};
            }
            for (auto &source : op.selected)
                names.push_back((op.folder.empty() ? L"" : MemberPath(op.folder) + L"/") +
                                fs::path(source).filename().wstring());
            auto common = fs::absolute(op.selected.front()).parent_path();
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
                auto name = MemberPath(path);
                bool found = false;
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
        ListFile(list, names);
        std::vector<std::wstring> args = {add ? L"a" : L"d",
                                          L"-spd",
                                          L"-ssc",
                                          L"-scsUTF-8",
                                          L"-sccUTF-8",
                                          L"-bso0",
                                          L"-bsp1",
                                          L"-u-",
                                          add ? L"-up1q1r2x2y2z2w2!" + candidate.wstring()
                                              : L"-u!" + candidate.wstring(),
                                          L"-mmt=" + std::to_wstring(workers),
                                          L"-i@" + list.wstring()};
        if (add)
            args.push_back(L"-mx=" + std::to_wstring(1 + 4 * op.options.level));
        if (add && !_wcsicmp(op.source.extension().c_str(), L".zip"))
            args.push_back(L"-mcu=on");
        if (protectedArchive)
        {
            args.push_back(L"-p");
            if (!_wcsicmp(op.source.extension().c_str(), L".7z"))
                args.push_back(L"-mhe=on");
            else if (add)
                args.push_back(L"-mem=AES256");
        }
        args.insert(args.end(), {L"--", op.source.wstring()});
        auto r = Run(w, op, args, input);
        if (cancelled())
            return;
        if (r.code)
            throw std::runtime_error(Utf8(Error(r)));
        auto actual = Catalog(w, op, candidate);
        if (cancelled())
            return;
        for (auto &[name, record] : expected)
        {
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
            if (ReplaceFileW(op.source.c_str(), candidate.c_str(), nullptr, 0, nullptr, nullptr))
                break;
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
