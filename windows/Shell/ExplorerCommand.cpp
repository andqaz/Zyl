// Команды Проводника Windows 11. Оболочка получает только подпись и путь, а упаковка работает в отдельном процессе.
#include "../../shared/formats.h"
#include <memory>
#include "SelectionLaunch.h"
#include <shlwapi.h>
#include <shobjidl.h>
#include <string>
#include <windows.h>
#include <wrl.h>
using namespace Microsoft::WRL;
// Символ компоновщика указывает на модуль расширения оболочки.
extern "C" IMAGE_DOS_HEADER __ImageBase;

static HRESULT SiblingPath(std::wstring &path, const wchar_t *relative)
{
    // Путь к модулю нужен для поиска исполняемого файла рядом с DLL.
    wchar_t buffer[32768];
    // Возвращённая длина позволяет отличить корректное имя модуля от усечённого пути.
    DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), buffer, ARRAYSIZE(buffer));
    if (!length || length == ARRAYSIZE(buffer))
        return E_FAIL;
    path.assign(buffer, length);
    path.resize(path.find_last_of(L'\\') + 1);
    path += relative;
    return S_OK;
}

// Сжатие и просмотр имеют разные идентификаторы даже для одного ZIP.
enum class Action { Archive, Extract, Create, Sfx };
template <class Command, Action action>
class ShellCommand : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand>
{
    static constexpr bool browse = action == Action::Archive;
    static constexpr bool Extract = action == Action::Extract;
    static constexpr bool Sfx = action == Action::Sfx;
    static bool IsArchive(IShellItemArray *items)
    {
        // Объект выбора Проводника остаётся в пространстве имён оболочки до запроса пути.
        DWORD count = 0;
        if (action == Action::Create || !items || FAILED(items->GetCount(&count)) || count != 1) return false;
        ComPtr<IShellItem> item;
        if (!items || FAILED(items->GetItemAt(0, &item)))
            return false;
        // Имя выделяется оболочкой и требует CoTaskMemFree.
        PWSTR name = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)))
            return false;
        bool archive = Sfx ? !_wcsicmp(PathFindExtensionW(name), L".zip") : zylFormatForPath(name) != nullptr;
        CoTaskMemFree(name);
        if (!archive)
            return false;
        // SFGAO определяет, является ли объект настоящей папкой.
        SFGAOF attributes{};
        return SUCCEEDED(item->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &attributes)) &&
               (!(attributes & SFGAO_FOLDER) || (attributes & SFGAO_STREAM));
    }

    static const wchar_t *VerbKey()
    {
        if (Sfx) return L"Software\\Classes\\SystemFileAssociations\\.zip\\shell\\Zyl.Sfx";
        if (Extract)
            return L"Software\\Classes\\SystemFileAssociations\\.zip\\shell\\Zyl.Extract";
        return browse ? L"Software\\Classes\\SystemFileAssociations\\.zip\\shell\\Zyl.Browse"
                       : L"Software\\Classes\\AllFilesystemObjects\\shell\\Zyl.Create";
    }

  public:
    IFACEMETHODIMP GetTitle(IShellItemArray *items, PWSTR *title) override
    {
#ifdef ZYL_STORE_BUILD
        switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_RUSSIAN:
            return SHStrDupW(Sfx ? L"Преобразовать ZIP в SFX…" : Extract ? L"Извлечь с Zyl" : browse ? L"Открыть в Zyl" : L"Сжать в Zyl", title);
        case LANG_KAZAK:
            return SHStrDupW(Sfx ? L"ZIP архивін SFX-ке түрлендіру…" : Extract ? L"Zyl арқылы шығару" : browse ? L"Zyl ішінде ашу" : L"Zyl арқылы сығу", title);
        default:
            return SHStrDupW(Sfx ? L"Convert ZIP to SFX…" : Extract ? L"Extract with Zyl" : browse ? L"View in Zyl" : L"Compress with Zyl", title);
        }
#else
        // Локализованная подпись зарегистрирована для текущего пользователя.
        wchar_t label[256]{};
        // Длина буфера для чтения строки реестра измеряется в байтах.
        DWORD size = sizeof(label);
        // Для архива оболочка предлагает просмотр или извлечение.
        // Отдельная ветка соответствует конкретной команде.
        auto key = VerbKey();
        // Код реестра позволяет проверить наличие регистрации команды.
        auto result = RegGetValueW(HKEY_CURRENT_USER, key, nullptr, RRF_RT_REG_SZ, nullptr, label, &size);
        return SHStrDupW(result == ERROR_SUCCESS ? label
                         : Sfx                   ? L"Convert ZIP to SFX…"
                         : Extract               ? L"Extract with Zyl"
                         : browse                ? L"View in Zyl"
                                                 : L"Compress with Zyl",
                         title);
#endif
    }


    IFACEMETHODIMP GetIcon(IShellItemArray *, PWSTR *icon) override
    {
        // Путь строится от установленного модуля.
        std::wstring path;
        // Код результата COM сохраняет различие между отказом и успешным ответом S_FALSE.
        HRESULT hr = SiblingPath(path, L"Assets\\Zyl.ico");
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
        if (!state) return E_POINTER;
        *state = ECS_HIDDEN;
        DWORD count{};
        if (!items || FAILED(items->GetCount(&count)) || !count) return S_OK;
        if (action != Action::Create && !IsArchive(items)) return S_OK;
#ifndef ZYL_STORE_BUILD
        if (RegGetValueW(HKEY_CURRENT_USER, VerbKey(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            return S_OK;
#endif
        *state = ECS_ENABLED;
        return S_OK;
    }


    IFACEMETHODIMP Invoke(IShellItemArray *items, IBindCtx *) override
    {
        if (!items)
            return E_INVALIDARG;
        // Объект выбора Проводника остаётся в пространстве имён оболочки до запроса пути.
        ComPtr<IShellItem> item;
        // Код результата COM сохраняет различие между отказом и успешным ответом S_FALSE.
        DWORD count;
        HRESULT hr = items->GetCount(&count);
        if (FAILED(hr) || !count || (action != Action::Create && !IsArchive(items))) return E_INVALIDARG;
        if (count > 1) {
            std::wstring exe;
            if (FAILED(hr = SiblingPath(exe, L"Zyl.Desktop.exe"))) return hr;
#ifndef ZYL_WINUI
            exe.replace(exe.find_last_of(L'\\') + 1, std::wstring::npos, L"Zyl.Progress.exe");
#endif
            return LaunchSelection(items, exe);
        }
        hr = items->GetItemAt(0, &item);
        if (FAILED(hr))
            return hr;
        // Полный путь выделен Shell API.
        PWSTR raw = nullptr;
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &raw);
        if (FAILED(hr))
            return hr;

        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> selected(raw, CoTaskMemFree);
        // Просмотрщик ищется рядом с расширением оболочки.
        std::wstring exe;
        if (FAILED(hr = SiblingPath(exe, L"Zyl.Desktop.exe")))
            return hr;
        // Символ кавычки не допускается в имени файла Windows. Командная оболочка не запускается.
#ifndef ZYL_WINUI
        if (Extract || !browse)
            exe.replace(exe.find_last_of(L'\\') + 1, std::wstring::npos, L"Zyl.Progress.exe");
#endif
        // Выбор команды определяет режим запуска Zyl.
        std::wstring args = Sfx ? L"sfx \"" : Extract ? L"extract \"" : browse ? L"browse \"" : L"create \"";
        args += raw;
        if (args.back() == L'\\')
            args += L'\\';
        args += L'"';
        // Изменяемый буфер нужен CreateProcessW для разбора аргументов.
        std::wstring command = L"\"" + exe + L"\" " + args;
        // Перенаправление стандартных потоков задаётся до запуска дочернего процесса.
        STARTUPINFOW startup{sizeof(startup)};
        // После успешного запуска вызывающий код получает два отдельных дескриптора: процесса и первичного потока.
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

#ifdef ZYL_STORE_BUILD
#define ZYL_CREATE_CLSID "bfb72b6e-1724-4a98-bc4a-7964cd2df726"
#define ZYL_ARCHIVE_CLSID "b9bb7f8a-7d71-49a4-9454-d253612b0382"
#define ZYL_EXTRACT_CLSID "cf81ddb3-cb7f-4bcd-887c-fa5889468cf7"
#define ZYL_SFX_CLSID "ced7faeb-60ab-4370-9cda-a5c5dc2f6910"
#else
#define ZYL_CREATE_CLSID "2b56d595-0f2f-4f8a-81c0-5f268b6ffce3"
#define ZYL_ARCHIVE_CLSID "f76750ad-3358-4b05-966b-c609d77f38cd"
#define ZYL_EXTRACT_CLSID "f270b181-90e4-4fe9-9411-b32ac22813c6"
#define ZYL_SFX_CLSID "9a80d420-06c5-43be-a374-2e59ee169306"
#endif
class __declspec(uuid(ZYL_ARCHIVE_CLSID)) ArchiveCommand final
    : public ShellCommand<ArchiveCommand, Action::Archive>
{
};
class __declspec(uuid(ZYL_EXTRACT_CLSID)) ExtractCommand final
    : public ShellCommand<ExtractCommand, Action::Extract>
{
};
class __declspec(uuid(ZYL_CREATE_CLSID)) CreateCommand final
    : public ShellCommand<CreateCommand, Action::Create> {};
#ifndef ZYL_STORE_BUILD
// Регистрация HKCU классического установщика не должна перекрывать COM-класс пакета.
class __declspec(uuid("512ae58e-ef59-4bd1-8476-1b45bd5d930f")) RegistryCreateCommand final
    : public ShellCommand<RegistryCreateCommand, Action::Create> {};
CoCreatableClass(RegistryCreateCommand);
#endif
class __declspec(uuid(ZYL_SFX_CLSID)) SfxCommand final
    : public ShellCommand<SfxCommand, Action::Sfx> {};
#ifdef ZYL_STORE_BUILD
#include <strsafe.h>
#include "ClassicMenuAdapter.h"
class __declspec(uuid("e55a04d2-c50b-46cd-ae6e-dc74bd47df5b")) ClassicMenu final
    : public ClassicMenuAdapter<CreateCommand, ArchiveCommand, ExtractCommand, SfxCommand> {};
CoCreatableClass(ClassicMenu);
#endif
CoCreatableClass(SfxCommand);
CoCreatableClass(CreateCommand);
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
