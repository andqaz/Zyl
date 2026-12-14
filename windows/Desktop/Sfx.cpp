// Передаёт выбранные пути мастеру SFX через отдельный канал UTF-8,
// не ограничивая размер выделения длиной командной строки Windows.
#include "Desktop.h"
#include "../Progress/RedirectChild.h"
#include <winrt/base.h>

void StartSfx(const Options &options, const std::vector<std::wstring> &paths, bool fromArchive, unsigned codePage, const std::wstring &password, bool beside)
{
    const auto exe = options.home / L"Zyl.Sfx.exe";
    std::wstring command = L"\"" + exe.wstring() + (beside ? L"\" --archive-beside " : fromArchive ? L"\" --archive " : L"\" --create ") + Wide(options.language) +
                           L" " + std::to_wstring(options.theme);
    if (fromArchive) command += L" " + std::to_wstring(codePage);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle input, writer;
    winrt::check_bool(CreatePipe(&input.value, &writer.value, &sa, 0));
    winrt::check_bool(SetHandleInformation(writer.value, HANDLE_FLAG_INHERIT, 0));
    Handle sink(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    winrt::check_bool(sink.value != INVALID_HANDLE_VALUE);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = input.value;
    si.hStdOutput = si.hStdError = sink.value;
    PROCESS_INFORMATION pi{};
    winrt::check_bool(StartRedirected(exe.c_str(), command.data(), 0, options.home.c_str(), si, pi));
    Handle process(pi.hProcess), thread(pi.hThread);
    input.reset();
    auto writeLine = [&](const std::wstring &value) {
        auto line = Utf8(value) + "\n";
        DWORD count{};
        winrt::check_bool(WriteFile(writer.value, line.data(), static_cast<DWORD>(line.size()), &count, nullptr));
        if (count != line.size()) throw std::runtime_error("Incomplete SFX input");
    };
    if (fromArchive) writeLine(password);
    for (const auto &path : paths) writeLine(path);
}
