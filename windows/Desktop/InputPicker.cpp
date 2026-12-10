// Системный выбор исходных файлов и каталогов. Для смешанного выделения команда
// подтверждения читает текущие элементы оболочки, сохраняя навигацию по папкам.
#include "ArchiveDrop.h"
#include <shobjidl.h>
#include <shlguid.h>
#include <wrl.h>
#include <winrt/base.h>

namespace {
constexpr DWORD acceptSelection = 1000;
class PickerEvents final : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
    IFileDialogEvents, IFileDialogControlEvents> {
public:
    winrt::com_ptr<IShellItemArray> selected;
    HRESULT STDMETHODCALLTYPE OnButtonClicked(IFileDialogCustomize *controls, DWORD id) override {
        if (id != acceptSelection) return S_OK;
        winrt::com_ptr<IFileOpenDialog> dialog;
        HRESULT result = controls->QueryInterface(IID_PPV_ARGS(dialog.put()));
        if (FAILED(result)) return result;
        selected = nullptr;
        // IFileOpenDialog фильтрует смешанный выбор по типу элемента.
        // Активное представление Проводника возвращает всё видимое выделение.
        winrt::com_ptr<IServiceProvider> services;
        winrt::com_ptr<IShellBrowser> browser;
        winrt::com_ptr<IShellView> view;
        winrt::com_ptr<IFolderView2> folder;
        result = dialog->QueryInterface(IID_PPV_ARGS(services.put()));
        if (SUCCEEDED(result))
            result = services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(browser.put()));
        if (SUCCEEDED(result)) result = browser->QueryActiveShellView(view.put());
        if (SUCCEEDED(result)) result = view->QueryInterface(IID_PPV_ARGS(folder.put()));
        if (SUCCEEDED(result)) result = folder->GetSelection(FALSE, selected.put());
        if (FAILED(result)) return result;
        DWORD count = 0;
        if (FAILED(result) || !selected || FAILED(selected->GetCount(&count)) || !count) return S_OK;
        return dialog->Close(S_OK);
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog *, IShellItem *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog *, IShellItem *, FDE_SHAREVIOLATION_RESPONSE *r) override { *r=FDESVR_DEFAULT; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog *, IShellItem *, FDE_OVERWRITE_RESPONSE *r) override { *r=FDEOR_DEFAULT; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnItemSelected(IFileDialogCustomize *, DWORD, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnCheckButtonToggled(IFileDialogCustomize *, DWORD, BOOL) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnControlActivating(IFileDialogCustomize *, DWORD) override { return S_OK; }
};
}

std::vector<std::wstring> PickInputs(HWND w, const wchar_t *selectionLabel)
{
    // Стандартный диалог позволяет выбрать несколько входных файлов.
    winrt::com_ptr<IFileOpenDialog> picker;
    winrt::check_hresult(
        CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.put())));
    // К исходным параметрам диалога добавляется режим выбора.
    DWORD flags;
    winrt::check_hresult(picker->GetOptions(&flags));
    winrt::check_hresult(picker->SetOptions(flags | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST));
    // Отмена диалога отличается от ошибки.
    auto events = Microsoft::WRL::Make<PickerEvents>();
    DWORD cookie{};
    if (selectionLabel) {
        auto controls = picker.as<IFileDialogCustomize>();
        winrt::check_hresult(controls->AddPushButton(acceptSelection, selectionLabel));
        winrt::check_hresult(controls->MakeProminent(acceptSelection));
        winrt::check_hresult(picker->Advise(events.Get(), &cookie));
    }
    auto hr = picker->Show(w);
    if (selectionLabel) picker->Unadvise(cookie);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(hr);
    // Системный массив удерживает все выбранные объекты.
    auto items = events->selected;
    if (!items) winrt::check_hresult(picker->GetResults(items.put()));
    // Число выбранных объектов задаёт границу обхода.
    DWORD n;
    winrt::check_hresult(items->GetCount(&n));
    // Полные пути передаются просмотрщику одним набором.
    std::vector<std::wstring> result;
    // Индекс соответствует порядку элементов, предоставленному оболочкой.
    for (DWORD i = 0; i < n; ++i)
    {
        // Объект оболочки нужен для запроса файлового пути.
        winrt::com_ptr<IShellItem> item;
        winrt::check_hresult(items->GetItemAt(i, item.put()));
        // Имя объекта файловой системы для передачи обработчику добавления.
        PWSTR path = nullptr;
        winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
        result.emplace_back(path);
        CoTaskMemFree(path);
    }
    return result;
}
