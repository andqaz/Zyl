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
        auto s = part.wstring();
        if (s.empty() || s.back() == L'.' || s.back() == L' ')
            throw std::runtime_error("Invalid archive path");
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

UpdateInputs PlanInputs(const Operation &op)
{
    UpdateInputs inputs;
    auto archive = fs::canonical(op.source);
    auto insert = [&](const fs::path &src, const std::wstring &member) {
        if (WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
            throw std::runtime_error("Cancelled");
        auto attr = GetFileAttributesW(src.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || attr & FILE_ATTRIBUTE_REPARSE_POINT)
            throw std::runtime_error("Unsupported link: " + Utf8(src.wstring()));
        bool dir = fs::is_directory(src);
        if (!dir && !fs::is_regular_file(src))
            throw std::runtime_error("Invalid file");
        auto [it, ok] = inputs.emplace(MemberPath(member),
                                       UpdateInput{src, dir, dir ? 0 : fs::file_size(src), fs::last_write_time(src)});
        if (!ok)
            throw std::runtime_error("Duplicate: " + Utf8(member));
    };
    for (auto &value : op.selected)
    {
        fs::path src = fs::absolute(value).lexically_normal();
        if (fs::equivalent(src, archive))
            throw std::runtime_error("Archive is an input");
        if (fs::is_directory(src))
        {
            auto rel = fs::relative(archive, src);
            if (!rel.empty() && !rel.is_absolute() && *rel.begin() != L"..")
                throw std::runtime_error("Archive is inside the input directory");
        }
        auto prefix = (op.folder.empty() ? L"" : MemberPath(op.folder) + L"/") + src.filename().wstring();
        insert(src, prefix);
        if (fs::is_directory(src))
            for (auto &child : fs::recursive_directory_iterator(src))
                insert(child.path(), prefix + L"/" + child.path().lexically_relative(src).generic_wstring());
    }
    return inputs;
}

static DWORD CALLBACK CopyProgress(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE,
                                   HANDLE, LPVOID cancel)
{
    return WaitForSingleObject((HANDLE)cancel, 0) == WAIT_OBJECT_0 ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

void PrepareInputs(const Operation &op, const UpdateInputs &inputs, const fs::path &root, unsigned workers)
{
    std::vector<std::pair<fs::path, fs::path>> files;
    for (auto &[name, input] : inputs)
    {
        auto dest = root / name;
        if (input.directory)
            fs::create_directories(dest);
        else
        {
            fs::create_directories(dest.parent_path());
            files.emplace_back(input.source, dest);
        }
    }
    std::atomic_size_t index{};
    std::vector<std::future<void>> tasks;
    for (size_t n = 0; n < std::min<size_t>(workers, files.size()); ++n)
        tasks.emplace_back(std::async(std::launch::async, [&] {
            for (;;)
            {
                auto i = index.fetch_add(1);
                if (i >= files.size() || WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
                    return;
                auto &[source, dest] = files[i];
                if (!(GetFileAttributesW(source.c_str()) & FILE_ATTRIBUTE_READONLY) &&
                    CreateHardLinkW(dest.c_str(), source.c_str(), nullptr))
                    continue;
                if (!CopyFileExW(source.c_str(), dest.c_str(), CopyProgress, op.cancel.value, nullptr,
                                 COPY_FILE_FAIL_IF_EXISTS))
                    throw std::system_error(GetLastError(), std::system_category());
                auto attrs = GetFileAttributesW(dest.c_str());
                if (attrs & FILE_ATTRIBUTE_READONLY)
                    SetFileAttributesW(dest.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
            }
        }));
    for (auto &t : tasks)
        t.get();
}
