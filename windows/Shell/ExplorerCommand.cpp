// Команды Проводника Windows 11. Оболочка получает только подпись и путь, а упаковка работает в отдельном процессе.
#include <memory>
#include <shlwapi.h>
#include <shobjidl.h>
#include <string>
#include <windows.h>
#include <wrl.h>
using namespace Microsoft::WRL;
extern "C" IMAGE_DOS_HEADER __ImageBase;

static HRESULT DesktopPath(std::wstring &path)
{
    wchar_t buffer[32768];
    DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), buffer, ARRAYSIZE(buffer));
    if (!length || length == ARRAYSIZE(buffer))
        return E_FAIL;
    path.assign(buffer, length);
    path.resize(path.find_last_of(L'\\') + 1);
    path += L"Zyl.Desktop.exe";
    return S_OK;
}

// Обе команды используют общие правила выбора и безопасного запуска нативного процесса.
template <class Command, bool Extract>
class ShellCommand : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand>
{
    static bool IsArchive(IShellItemArray *items)
    {
        ComPtr<IShellItem> item;
        if (!items || FAILED(items->GetItemAt(0, &item)))
            return false;
        PWSTR name = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)))
            return false;
        auto ext = PathFindExtensionW(name);
        bool archive = !_wcsicmp(ext, L".zip") || !_wcsicmp(ext, L".7z");
        CoTaskMemFree(name);
        if (!archive)
            return false;
        SFGAOF attributes{};
        return SUCCEEDED(item->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &attributes)) &&
               (!(attributes & SFGAO_FOLDER) || (attributes & SFGAO_STREAM));
    }

    static const wchar_t *VerbKey(bool archive)
    {
        if (Extract)
            return L"Software\\Classes\\SystemFileAssociations\\.zip\\shell\\Zyl.Extract";
        return archive ? L"Software\\Classes\\SystemFileAssociations\\.zip\\shell\\Zyl.Browse"
                       : L"Software\\Classes\\Directory\\shell\\Zyl.Create";
    }

  public:
    IFACEMETHODIMP GetTitle(IShellItemArray *items, PWSTR *title) override
    {
        wchar_t label[256]{};
        DWORD size = sizeof(label);
        bool browse = IsArchive(items);
        auto key = VerbKey(browse);
        auto result = RegGetValueW(HKEY_CURRENT_USER, key, nullptr, RRF_RT_REG_SZ, nullptr, label, &size);
        return SHStrDupW(result == ERROR_SUCCESS ? label
                         : Extract               ? L"Extract with Zyl"
                         : browse                ? L"View in Zyl"
                                                 : L"Create archive in Zyl",
                         title);
    }

    IFACEMETHODIMP GetIcon(IShellItemArray *, PWSTR *icon) override
    {
        std::wstring path;
        HRESULT hr = DesktopPath(path);
        return FAILED(hr) ? hr : SHStrDupW(path.c_str(), icon);
    }

    IFACEMETHODIMP GetToolTip(IShellItemArray *, PWSTR *tip) override
    {
        *tip = nullptr;
        return E_NOTIMPL;
    }

    IFACEMETHODIMP GetCanonicalName(GUID *id) override
    {
        *id = __uuidof(Command);
        return S_OK;
    }

    IFACEMETHODIMP GetState(IShellItemArray *items, BOOL, EXPCMDSTATE *state) override
    {
        DWORD count = 0;
        *state = items && SUCCEEDED(items->GetCount(&count)) && count == 1 ? ECS_ENABLED : ECS_HIDDEN;
        if (*state == ECS_ENABLED)
        {
            auto key = VerbKey(IsArchive(items));
            if ((Extract && !IsArchive(items)) || RegGetValueW(HKEY_CURRENT_USER, key, nullptr, RRF_RT_REG_SZ, nullptr,
                                                               nullptr, nullptr) != ERROR_SUCCESS)
                *state = ECS_HIDDEN;
        }
        return S_OK;
    }

    IFACEMETHODIMP Invoke(IShellItemArray *items, IBindCtx *) override
    {
        if (!items)
            return E_INVALIDARG;
        ComPtr<IShellItem> item;
        HRESULT hr = items->GetItemAt(0, &item);
        if (FAILED(hr))
            return hr;
        PWSTR raw = nullptr;
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &raw);
        if (FAILED(hr))
            return hr;

        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> selected(raw, CoTaskMemFree);
        std::wstring exe;
        if (FAILED(hr = DesktopPath(exe)))
            return hr;
        // Символ кавычки не допускается в имени файла Windows. Командная оболочка не запускается.
        bool browse = IsArchive(items);
        if (Extract || !browse)
            exe.replace(exe.find_last_of(L'\\') + 1, std::wstring::npos, L"Zyl.Progress.exe");
        std::wstring args = Extract ? L"extract \"" : browse ? L"browse \"" : L"create \"";
        args += raw;
        if (args.back() == L'\\')
            args += L'\\';
        args += L'"';
        std::wstring command = L"\"" + exe + L"\" " + args;
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                            &child))
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        return S_OK;
    }

    IFACEMETHODIMP GetFlags(EXPCMDFLAGS *flags) override
    {
        *flags = ECF_DEFAULT;
        return S_OK;
    }

    IFACEMETHODIMP EnumSubCommands(IEnumExplorerCommand **commands) override
    {
        *commands = nullptr;
        return E_NOTIMPL;
    }
};

class __declspec(uuid("f76750ad-3358-4b05-966b-c609d77f38cd")) ArchiveCommand final
    : public ShellCommand<ArchiveCommand, false>
{
};
class __declspec(uuid("f270b181-90e4-4fe9-9411-b32ac22813c6")) ExtractCommand final
    : public ShellCommand<ExtractCommand, true>
{
};
CoCreatableClass(ArchiveCommand);
CoCreatableClass(ExtractCommand);

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void **object)
{
    return Module<InProc>::GetModule().GetClassObject(clsid, iid, object);
}

STDAPI DllCanUnloadNow()
{
    return Module<InProc>::GetModule().GetObjectCount() == 0 ? S_OK : S_FALSE;
}
