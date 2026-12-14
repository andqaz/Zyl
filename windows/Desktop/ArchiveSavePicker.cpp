// Стандартный диалог сохранения нового архива. Связывает формат из параметров
// упаковки с фильтром оболочки и проверяет, что назначение не захватывает исходники.
#include "Desktop.h"
#include <shobjidl.h>
#include <winrt/base.h>

fs::path PickArchiveDestination(HWND owner, const Options &options, const fs::path &suggested,
                                const wchar_t *extension, const std::vector<std::wstring> &sources)
{
    winrt::com_ptr<IFileSaveDialog> dialog;
    winrt::check_hresult(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(dialog.put())));
    FILEOPENDIALOGOPTIONS flags{};
    winrt::check_hresult(dialog->GetOptions(&flags));
    winrt::check_hresult(dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT |
#ifdef ZYL_WINUI
                                            FOS_NOTESTFILECREATE |
#endif
                                            FOS_PATHMUSTEXIST | FOS_STRICTFILETYPES | FOS_NOCHANGEDIR));
    std::wstring pattern = L"*." + std::wstring(extension);
    COMDLG_FILTERSPEC filter{pattern.c_str(), pattern.c_str()};
    winrt::check_hresult(dialog->SetFileTypes(1, &filter));
    winrt::check_hresult(dialog->SetDefaultExtension(extension));
    winrt::check_hresult(dialog->SetFileName(suggested.filename().c_str()));
    winrt::com_ptr<IShellItem> folder;
    winrt::check_hresult(SHCreateItemFromParsingName(suggested.parent_path().c_str(), nullptr,
                                                     IID_PPV_ARGS(folder.put())));
    winrt::check_hresult(dialog->SetFolder(folder.get()));
    for (;;) {
        HRESULT result = dialog->Show(owner);
        if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
        winrt::check_hresult(result);
        winrt::com_ptr<IShellItem> item;
        winrt::check_hresult(dialog->GetResult(item.put()));
        PWSTR raw{};
        winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
        fs::path target(raw);
        CoTaskMemFree(raw);
        bool conflict = false;
        for (const auto &source : sources) {
            if (fs::exists(target) && fs::equivalent(source, target)) { conflict = true; break; }
            if (fs::is_directory(source)) {
                auto relative = fs::relative(target.parent_path(), source);
                if (!relative.empty() && !relative.is_absolute() && *relative.begin() != L"..") {
                    conflict = true;
                    break;
                }
            }
        }
        if (!conflict) return target;
#ifdef ZYL_WINUI
        throw std::runtime_error(Utf8(options.text(L"ArchiveDestinationConflict")));
#else
        MessageBoxW(owner, options.text(L"ArchiveDestinationConflict").c_str(), L"Zyl", MB_ICONINFORMATION);
#endif
    }
}
