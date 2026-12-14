// Локальные планы для повтора из центра операций. DPAPI привязывает данные
// к пользователю Windows, а идентификатор карточки защищает от перестановки файлов.
#include "RetryPlan.h"
#include "../../shared/formats.h"
#include "../Desktop/ExtractSelection.h"
#include "../Progress/UpdateInputs.h"
#include <cmath>
#include <fstream>
#include <memory>
#include <shlobj.h>
#include <string_view>
#include <wincrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#pragma comment(lib, "crypt32.lib")

namespace transfer
{
namespace
{
using namespace winrt::Windows::Data::Json;
using winrt::hstring;
constexpr unsigned selectionAction = 5;
constexpr DWORD maxBytes = 16 << 20;

fs::path PlanPath(std::wstring_view id)
{
    if (id.size() != 36 || id.find_first_not_of(L"0123456789abcdef-") != id.npos)
        throw winrt::hresult_invalid_argument();
    static const fs::path folder = [] {
        PWSTR raw{};
        winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw));
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> cleanup(raw, CoTaskMemFree);
        return fs::path(raw) / L"Zyl" / L"Queue-v1";
    }();
    return folder / (std::wstring(id) + L".task");
}

std::string Protect(std::string_view bytes, std::wstring_view id, bool save)
{
    if (bytes.empty() || bytes.size() > maxBytes)
        throw winrt::hresult_invalid_argument();
    DATA_BLOB input{DWORD(bytes.size()), reinterpret_cast<BYTE *>(const_cast<char *>(bytes.data()))},
        entropy{DWORD(id.size() * sizeof(wchar_t)), reinterpret_cast<BYTE *>(const_cast<wchar_t *>(id.data()))},
        output{};
    winrt::check_bool(
        save ? CryptProtectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)
             : CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output));
    std::unique_ptr<void, decltype(&LocalFree)> cleanup(output.pbData, LocalFree);
    if (output.cbData > maxBytes)
        throw winrt::hresult_invalid_argument();
    return {reinterpret_cast<char *>(output.pbData), output.cbData};
}

fs::path Checked(const hstring &value)
{
    fs::path path(value.c_str());
    if (!path.is_absolute() || path.native().size() != value.size())
        throw winrt::hresult_invalid_argument();
    return path;
}

void LoadSelection(const JsonObject &data, Operation &job)
{
    auto members = data.GetNamedArray(L"members");
    if (!members.Size() || job.output.empty() || data.HasKey(L"inputs"))
        throw winrt::hresult_invalid_argument();
    auto stamp = data.GetNamedString(L"stamp");
    auto size = data.GetNamedString(L"size");
    auto ticks = std::stoll(stamp.c_str());
    job.archiveSize = std::stoull(size.c_str());
    if (stamp != std::to_wstring(ticks) || size != std::to_wstring(job.archiveSize))
        throw winrt::hresult_invalid_argument();
    job.archiveStamp = fs::file_time_type(fs::file_time_type::duration(ticks));
    job.folder = data.GetNamedString(L"folder");
    if (!job.folder.empty() && MemberPath(job.folder) + L"/" != job.folder)
        throw winrt::hresult_invalid_argument();
    for (auto value : members)
    {
        auto name = MemberPath(std::wstring(value.GetString()));
        if (!name.starts_with(job.folder))
            throw winrt::hresult_invalid_argument();
        job.selected.push_back(std::move(name));
    }
    job.extractSelection = RetrySelection;
}
} // namespace

void SavePlan(std::wstring_view id, const Operation &job) noexcept
{
    try
    {
        if (job.change != Operation::Change::None || !job.source.is_absolute() ||
            (job.extractSelection ? job.selected.empty() || !job.output.is_absolute()
                                  : !_wcsicmp(job.output.extension().c_str(), L".exe")))
            return;
        auto path = PlanPath(id);
        JsonObject data;
        auto number = [&](auto key, unsigned value) { data.SetNamedValue(key, JsonValue::CreateNumberValue(value)); };
        number(L"version", 1);
        number(L"action", job.extractSelection ? selectionAction
                          : job.convert        ? 4
                          : job.create         ? 1
                          : job.test           ? 2
                          : job.repair         ? 3
                                               : 0);
        number(L"secret", !job.password.empty());
        if (job.convert)
            number(L"unpackThreads", job.options.extractThreads);
        number(L"format", job.options.format);
        number(L"level", job.options.level);
        number(L"volume", job.volumeMiB);
        number(L"page", job.codePage);
        number(L"smart", job.options.smart);
        number(L"exact", job.destinationMode != Operation::Destination::Automatic);
        number(L"threads", job.create ? job.options.packThreads : job.options.extractThreads);
        data.SetNamedValue(L"source", JsonValue::CreateStringValue(job.source.native()));
        data.SetNamedValue(L"output", JsonValue::CreateStringValue(job.output.native()));
        JsonArray paths;
        for (auto &path : job.selected)
            paths.Append(JsonValue::CreateStringValue(path));
        if (job.extractSelection)
        {
            // JSON-числа теряют младшие разряды времени файла Windows.
            data.SetNamedValue(
                L"stamp", JsonValue::CreateStringValue(std::to_wstring(job.archiveStamp.time_since_epoch().count())));
            data.SetNamedValue(L"size", JsonValue::CreateStringValue(std::to_wstring(job.archiveSize)));
            data.SetNamedValue(L"folder", JsonValue::CreateStringValue(job.folder));
            data.SetNamedValue(L"members", paths);
        }
        else
            data.SetNamedValue(L"inputs", paths);
        auto bytes = Protect(winrt::to_string(data.Stringify()), id, true);
        fs::create_directories(path.parent_path());
        auto raw = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE)
            winrt::throw_last_error();
        winrt::handle file(raw);
        DWORD n{};
        if (!WriteFile(file.get(), bytes.data(), DWORD(bytes.size()), &n, nullptr) || n != bytes.size())
        {
            file.attach(nullptr);
            ForgetPlan(id);
            OutputDebugStringW(L"Zyl: incomplete retry plan");
        }
    }
    catch (...)
    {
        OutputDebugStringW(L"Zyl: cannot save retry plan");
    }
}

bool LoadPlan(std::wstring_view id, Operation &job)
{
    auto path = PlanPath(id);
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    auto length = stream.tellg();
    if (length <= 0 || length > std::streamoff(maxBytes))
        throw winrt::hresult_invalid_argument();
    std::string bytes(static_cast<size_t>(length), 0);
    if (!stream.seekg(0).read(bytes.data(), length))
        throw winrt::hresult_invalid_argument();
    auto data = JsonObject::Parse(winrt::to_hstring(Protect(bytes, id, false)));
    auto number = [&](auto key, unsigned limit) {
        double n = data.GetNamedNumber(key);
        if (!std::isfinite(n) || n < 0 || n > limit || n != std::floor(n))
            throw winrt::hresult_invalid_argument();
        return unsigned(n);
    };
    if (number(L"version", 1) != 1)
        throw winrt::hresult_invalid_argument();
    auto action = number(L"action", selectionAction);
    job.convert = action == 4;
    if (job.convert && data.HasKey(L"unpackThreads"))
        job.options.extractThreads = number(L"unpackThreads", 8);
    job.create = action == 1 || job.convert;
    job.test = action == 2;
    job.repair = action == 3;
    job.source = Checked(data.GetNamedString(L"source"));
    auto output = data.GetNamedString(L"output");
    if (!output.empty())
        job.output = Checked(output);
    if (action == selectionAction)
        LoadSelection(data, job);
    else
        for (auto value : data.GetNamedArray(L"inputs"))
            job.selected.push_back(Checked(value.GetString()).wstring());
    job.options.format = number(L"format", ZYL_FORMAT_COUNT - 1);
    job.options.level = number(L"level", 2);
    job.volumeMiB = number(L"volume", 4095);
    job.codePage = number(L"page", 65535);
    job.options.smart = number(L"smart", 1) != 0;
    (job.create ? job.options.packThreads : job.options.extractThreads) = number(L"threads", 8);
    // Согласие на перезапись относится только к исходному запуску.
    job.options.conflict = ConflictAction::Ask;
    if (number(L"exact", 1))
        job.destinationMode = Operation::Destination::Exact;
    return number(L"secret", 1) != 0;
}

bool HasPlan(std::wstring_view id) noexcept
{
    try
    {
        return fs::is_regular_file(PlanPath(id));
    }
    catch (...)
    {
        OutputDebugStringW(L"Zyl: retry plan unavailable");
        return false;
    }
}
void ForgetPlan(std::wstring_view id) noexcept
{
    try
    {
        auto path = PlanPath(id);
        if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND &&
            GetLastError() != ERROR_PATH_NOT_FOUND)
            OutputDebugStringW(L"Zyl: cannot remove retry plan");
    }
    catch (...)
    {
        OutputDebugStringW(L"Zyl: invalid retry plan path");
    }
}
} // namespace transfer
