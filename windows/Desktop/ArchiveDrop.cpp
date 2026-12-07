// Использует стандартный формат Проводника CF_HDROP. Исходные файлы при переносе остаются на месте.
#include "ArchiveDrop.h"
#include <shobjidl.h>
#include <shlguid.h>
#include <wrl.h>
#include <winrt/base.h>
using namespace Microsoft::WRL;

std::vector<std::wstring> ReadDrop(HDROP drop)
{
    std::vector<std::wstring> result;
    UINT count = DragQueryFileW(drop, UINT(-1), nullptr, 0);
    result.reserve(count);
    for (UINT i = 0; i < count; ++i)
    {
        UINT n = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring path(n + 1, 0);
        path.resize(DragQueryFileW(drop, i, path.data(), n + 1));
        if (!path.empty())
            result.push_back(std::move(path));
    }
    return result;
}
class ArchiveDrop final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDropTarget>
{
    HWND window;
    DropFolder hover;
    DropPaths accept;
    bool supported = false;
    ComPtr<IDropTargetHelper> helper;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};

  public:
    ArchiveDrop(HWND w, DropFolder h, DropPaths a) : window(w), hover(std::move(h)), accept(std::move(a))
    {
        CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper));
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
    {
        supported = data->QueryGetData(&format) == S_OK;
        *effect = supported && hover(pt, true) ? (*effect & DROPEFFECT_COPY) : DROPEFFECT_NONE;
        POINT p{pt.x, pt.y};
        if (helper)
            helper->DragEnter(window, data, &p, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD *effect) override
    {
        *effect = supported && hover(pt, true) ? (*effect & DROPEFFECT_COPY) : DROPEFFECT_NONE;
        POINT p{pt.x, pt.y};
        if (helper)
            helper->DragOver(&p, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        hover({}, false);
        supported = false;
        if (helper)
            helper->DragLeave();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
    {
        auto allowed = *effect & DROPEFFECT_COPY;
        *effect = DROPEFFECT_NONE;
        STGMEDIUM medium{};
        if (allowed && supported && hover(pt, true) && SUCCEEDED(data->GetData(&format, &medium)))
        {
            try
            {
                auto paths = ReadDrop((HDROP)medium.hGlobal);
                if (!paths.empty())
                {
                    accept(std::move(paths));
                    *effect = DROPEFFECT_COPY;
                }
            }
            catch (const std::exception &ex)
            {
                MessageBoxW(window, Wide(ex.what()).c_str(), L"Zyl", MB_ICONERROR);
            }
            ReleaseStgMedium(&medium);
        }
        if (helper)
        {
            POINT p{pt.x, pt.y};
            helper->Drop(data, &p, *effect);
        }
        hover({}, false);
        supported = false;
        return S_OK;
    }
};

void RegisterArchiveDrop(HWND w, DropFolder hover, DropPaths accept)
{
    auto target = Make<ArchiveDrop>(w, std::move(hover), std::move(accept));
    winrt::check_hresult(RegisterDragDrop(w, target.Get()));
}

std::vector<std::wstring> PickInputs(HWND w)
{
    winrt::com_ptr<IFileOpenDialog> picker;
    winrt::check_hresult(
        CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.put())));
    DWORD flags;
    winrt::check_hresult(picker->GetOptions(&flags));
    winrt::check_hresult(picker->SetOptions(flags | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST));
    auto hr = picker->Show(w);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(hr);
    winrt::com_ptr<IShellItemArray> items;
    winrt::check_hresult(picker->GetResults(items.put()));
    DWORD n;
    winrt::check_hresult(items->GetCount(&n));
    std::vector<std::wstring> result;
    for (DWORD i = 0; i < n; ++i)
    {
        winrt::com_ptr<IShellItem> item;
        winrt::check_hresult(items->GetItemAt(i, item.put()));
        PWSTR path = nullptr;
        winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
        result.emplace_back(path);
        CoTaskMemFree(path);
    }
    return result;
}
