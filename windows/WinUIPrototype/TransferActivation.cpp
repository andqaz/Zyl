// Связывает системный протокол локального MSIX с рабочим процессом Zyl.
// При активации из Windows не открывает каталог и не запускает повторную упаковку.
#include "TransferActivation.h"
#include "Activity.h"
#include <appmodel.h>
#include <memory>
#include <shellapi.h>

namespace transfer
{
namespace
{
// У локальной проверки и Store разные протоколы, даже при одновременной установке.
std::wstring_view Scheme()
{
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH]{};
    UINT32 length = ARRAYSIZE(family);
    if (GetCurrentPackageFamilyName(&length, family) == ERROR_SUCCESS &&
        std::wstring_view(family).starts_with(L"55161andkz.Zyl_"))
        return L"zyl-transfer://";
    return L"zyl-local-transfer://";
}
constexpr std::wstring_view show = L"details/", abortTask = L"cancel/";

} // namespace
bool Routed()
{
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH]{};
    UINT32 length = ARRAYSIZE(family);
    if (GetCurrentPackageFamilyName(&length, family) != ERROR_SUCCESS ||
        (!std::wstring_view(family).starts_with(L"Zyl.WinUI.Local_") &&
         !std::wstring_view(family).starts_with(L"55161andkz.Zyl_")))
        return false;
    return true;
}
std::wstring Uri(const std::wstring &id, bool stop)
{
    return std::wstring(Scheme()) + std::wstring(stop ? abortTask : show) + id;
}
void LaunchCenter(const std::wstring &id)
{
    if (FocusCenter(id))
        return;
    wchar_t exe[32768]{};
    if (!GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe)))
        return;
    auto arg = Uri(id, false);
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe, arg.c_str(), nullptr, SW_SHOWNORMAL)) <= 32)
        OutputDebugStringW(L"Zyl: cannot open operation center");
}
bool ForwardAction(std::wstring &target)
{
    int count{};
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args)
        return false;
    std::unique_ptr<void, decltype(&LocalFree)> cleanup(args, LocalFree);
    if (count < 2)
        return false;
    std::wstring_view uri = args[1];
    const auto scheme = Scheme();
    if (!uri.starts_with(scheme.substr(0, scheme.size() - 2)))
        return false;
    if (count != 2 || !uri.starts_with(scheme))
        return true;
    uri.remove_prefix(scheme.size());
    bool stop = uri.starts_with(abortTask);
    if (!stop && !uri.starts_with(show))
        return true;
    uri.remove_prefix((stop ? abortTask : show).size());
    if (uri.size() != 36 || uri.find_first_not_of(L"0123456789abcdef-") != uri.npos)
        return true;
    if (stop)
    {
        Control(uri, Request::Cancel);
        return true;
    }
    if (FocusCenter(uri))
        return true;
    for (auto &row : Activities())
        if (uri == row.id)
        {
            target = uri;
            return false;
        }
    return true;
}
} // namespace transfer
