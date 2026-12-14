// Получает метаданные через WinHTTP и проверяет официальный установщик до передачи Inno Setup.
#include "ReleaseUpdate.h"
#include "../Updater/UpdateRequest.h"
#include "Process.h"
#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Security.Cryptography.Core.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>
#include <fstream>
#pragma comment(lib, "winhttp.lib")

namespace {
struct Internet {
    HINTERNET h;
    explicit Internet(HINTERNET value) : h(value) { if (!h) winrt::throw_last_error(); }
    ~Internet() { WinHttpCloseHandle(h); }
};

std::array<unsigned, 3> Version(std::wstring_view text)
{
    std::array<unsigned, 3> parts{};
    for (size_t i = 0; i < parts.size(); ++i) {
        auto end = text.find(L'.');
        if ((end == text.npos) != (i == 2)) throw std::runtime_error("Invalid release version");
        auto part = text.substr(0, end);
        if (part.empty() || part.size() > 6) throw std::runtime_error("Invalid version component");
        for (auto c : part) {
            if (c < L'0' || c > L'9') throw std::runtime_error("Invalid release tag");
            parts[i] = parts[i] * 10 + (c - L'0');
        }
        if (end != text.npos) text.remove_prefix(end + 1);
    }
    return parts;
}

void Get(const wchar_t *host, const std::wstring &path, uint64_t limit,
         const std::function<void(const uint8_t *, DWORD)> &consume)
{
    Internet session(WinHttpOpen(L"Zyl Windows updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    winrt::check_bool(WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 15000));
    Internet server(WinHttpConnect(session.h, host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    Internet request(WinHttpOpenRequest(server.h, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    winrt::check_bool(WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)));
    winrt::check_bool(WinHttpSendRequest(request.h, nullptr, 0, nullptr, 0, 0, 0));
    winrt::check_bool(WinHttpReceiveResponse(request.h, nullptr));
    DWORD status{}, length = sizeof(status);
    winrt::check_bool(WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                          nullptr, &status, &length, nullptr));
    if (status != 200) throw std::runtime_error("GitHub HTTP " + std::to_string(status));
    std::array<uint8_t, 65536> block;
    DWORD received{};
    uint64_t total = 0;
    for (;;) {
        winrt::check_bool(WinHttpReadData(request.h, block.data(), DWORD(block.size()), &received));
        if (!received) break;
        if ((total += received) > limit) throw std::runtime_error("Download exceeds expected size");
        consume(block.data(), received);
    }
}
}

bool IsNewerRelease(std::wstring_view candidate, std::wstring_view installed)
{
    return Version(candidate) > Version(installed);
}

const wchar_t *CachedVersionLabel(const fs::path &home)
{
    const auto state = zylupdate::InstallRoot(home) / L"update-state";
    std::wstring latest;
    const wchar_t *key = L"AboutStatusUnknown";
    if (std::wifstream(state / L"latest-version") >> latest)
    {
        try {
            key = IsNewerRelease(latest, ZylVersion) ? L"AboutStatusAvailable" : L"AboutStatusCurrent";
        } catch (const std::runtime_error &) {
            // Повреждённая или недописанная метка не подтверждает актуальность версии.
        }
    }
    else
    {
        std::string status;
        std::ifstream(state / L"status") >> status;
        if (status == "current" || status == "activated") key = L"AboutStatusCurrent";
        if (status == "ready" || status == "downloading") key = L"AboutStatusAvailable";
    }
    return key;
}

ReleaseInfo ParseRelease(const std::wstring &json, std::wstring_view installed)
{
    using namespace winrt::Windows::Data::Json;
    auto release = JsonObject::Parse(json);
    if (release.GetNamedBoolean(L"draft") || release.GetNamedBoolean(L"prerelease")) return {};
    std::wstring tag(release.GetNamedString(L"tag_name"));
    if (!tag.starts_with(L"v")) throw std::runtime_error("Invalid release tag");
    ReleaseInfo info;
    info.version = tag.substr(1);
    if (!IsNewerRelease(info.version, installed)) return {};
#ifdef _M_ARM64
    constexpr auto installer = L"-Windows-Setup-arm64.exe";
#else
    constexpr auto installer = L"-Windows-Setup-x64.exe";
#endif
    info.asset = L"Zyl-" + info.version + installer;
    for (auto value : release.GetNamedArray(L"assets")) {
        auto asset = value.GetObject();
        if (asset.GetNamedString(L"name") != info.asset) continue;
        std::wstring digest(asset.GetNamedString(L"digest"));
        if (!digest.starts_with(L"sha256:") || digest.size() != 71 ||
            digest.find_first_not_of(L"0123456789abcdef", 7) != digest.npos)
            throw std::runtime_error("Invalid SHA-256");
        info.digest = digest.substr(7);
        auto size = asset.GetNamedNumber(L"size");
        if (!(size >= 1 && size <= 128 * 1024 * 1024 && size == uint64_t(size)))
            throw std::runtime_error("Invalid installer size");
        info.size = uint64_t(size);
        return info;
    }
    throw std::runtime_error("Missing Windows installer");
}

ReleaseInfo FindRelease(std::wstring_view installed)
{
    std::string body;
    Get(L"api.github.com", L"/repos/andqaz/Zyl/releases/latest", 1024 * 1024,
        [&](auto data, auto n) { body.append(reinterpret_cast<const char *>(data), n); });
    return ParseRelease(Wide(body), installed);
}

UpdatePackage::~UpdatePackage()
{
    lock.reset();
    if (file.empty()) return;
    std::error_code ec;
    fs::remove(file, ec);
    fs::remove(file.parent_path(), ec);
}

std::shared_ptr<UpdatePackage> DownloadRelease(const ReleaseInfo &info, const fs::path &profile,
                                              std::atomic_int &percent, const std::atomic_bool &cancel)
{
    using namespace winrt::Windows::Security::Cryptography;
    const auto cache = profile / L"Updates";
    fs::create_directories(cache);
    auto package = std::make_shared<UpdatePackage>();
    package->file = Workspace(cache) / info.asset;
    std::ofstream output(package->file, std::ios::binary);
    output.exceptions(std::ios::badbit | std::ios::failbit);
    uint64_t bytes = 0;
    Get(L"github.com", L"/andqaz/Zyl/releases/download/v" + info.version + L"/" + info.asset, info.size,
        [&](auto data, DWORD count) {
            if (cancel) throw std::runtime_error("Cancelled");
            output.write(reinterpret_cast<const char *>(data), count);
            bytes += count;
            percent = int(bytes * 100 / info.size);
        });
    output.close();
    if (bytes != info.size) throw std::runtime_error("Incomplete installer");
    // Сверяем байты с диска под блокировкой: файл нельзя подменить между проверкой и запуском.
    package->lock.value = CreateFileW(package->file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (package->lock.value == INVALID_HANDLE_VALUE) winrt::throw_last_error();
    auto hash = Core::HashAlgorithmProvider::OpenAlgorithm(L"SHA256").CreateHash();
    std::array<uint8_t,65536> block;
    for (;;) {
        DWORD n{};
        winrt::check_bool(ReadFile(package->lock.value, block.data(), DWORD(block.size()), &n, nullptr));
        if (!n) break;
        hash.Append(CryptographicBuffer::CreateFromByteArray({block.data(), block.data() + n}));
    }
    auto digest = CryptographicBuffer::EncodeToHexString(hash.GetValueAndReset());
    if (_wcsicmp(digest.c_str(), info.digest.c_str())) throw std::runtime_error("SHA-256 mismatch");
    return package;
}

void InstallRelease(UpdatePackage &package)
{
    // Обычная процедура закрытия Zyl уже завершена. Остальные экземпляры обрабатывает мастер Inno.
    std::wstring args = L"\"" + package.file.wstring() + L"\" /SILENT /NORESTART /ZYLUPDATE=1";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION pi{};
    winrt::check_bool(CreateProcessW(package.file.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                     package.file.parent_path().c_str(), &startup, &pi));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
