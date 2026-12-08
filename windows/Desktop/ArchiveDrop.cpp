// Использует стандартный формат Проводника CF_HDROP. Исходные файлы при переносе остаются на месте.
#include "ArchiveDrop.h"
#include <shobjidl.h>
#include <shlguid.h>
#include <wrl.h>
#include <winrt/base.h>
using namespace Microsoft::WRL;

bool IsDroppedArchive(const std::wstring &name)
{
    const auto ext = fs::path(name).extension().wstring();
    return (!_wcsicmp(ext.c_str(), L".zip") || !_wcsicmp(ext.c_str(), L".7z")) &&
           !(GetFileAttributesW(name.c_str()) & FILE_ATTRIBUTE_DIRECTORY);
}

std::vector<std::wstring> ReadDrop(HDROP drop)
{
    // Полные пути передаются просмотрщику одним набором.
    std::vector<std::wstring> result;
    // При запросе длины завершающий нуль в результат не входит.
    UINT count = DragQueryFileW(drop, UINT(-1), nullptr, 0);
    result.reserve(count);
    // Индекс соответствует порядку элементов, предоставленному оболочкой.
    for (UINT i = 0; i < count; ++i)
    {
        // При запросе длины завершающий нуль в результат не входит.
        UINT n = DragQueryFileW(drop, i, nullptr, 0);
        // Имя объекта файловой системы для передачи обработчику добавления.
        std::wstring path(n + 1, 0);
        path.resize(DragQueryFileW(drop, i, path.data(), n + 1));
        if (!path.empty())
            result.push_back(std::move(path));
    }
    return result;
}
class ArchiveDrop final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDropTarget>
{
    // Окно назначения для координат и уведомлений OLE.
    HWND window;
    // Наводка определяет целевую виртуальную папку до сброса.
    DropFolder hover;
    // Получает готовый набор путей после завершения выбора.
    DropPaths accept;
    // Состояние формата сохраняется от DragEnter до Drop или DragLeave.
    bool supported = false;
    // Тип набора определяем один раз при входе, без повторного чтения CF_HDROP на каждом движении.
    bool archivesOnly = false;
    // Системный помощник рисует изображение перетаскиваемого объекта.
    ComPtr<IDropTargetHelper> helper;
    // CF_HDROP описывает реальные пути файловой системы.
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};

  public:
    ArchiveDrop(HWND w, DropFolder h, DropPaths a) : window(w), hover(std::move(h)), accept(std::move(a))
    {
        CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper));
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
    {
        STGMEDIUM payload{};
        supported = SUCCEEDED(data->GetData(&format, &payload));
        archivesOnly = false;
        if (supported)
        {
            try
            {
                const auto paths = ReadDrop((HDROP)payload.hGlobal);
                archivesOnly = !paths.empty() && std::all_of(paths.begin(), paths.end(), IsDroppedArchive);
                supported = !paths.empty();
            }
            catch (...)
            {
                supported = false;
            }
            ReleaseStgMedium(&payload);
        }
        *effect = supported && hover(pt, true, archivesOnly) ? (*effect & DROPEFFECT_COPY) : DROPEFFECT_NONE;
        // OLE передаёт экранные координаты курсора.
        POINT p{pt.x, pt.y};
        if (helper)
            helper->DragEnter(window, data, &p, *effect);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD *effect) override
    {
        *effect = supported && hover(pt, true, archivesOnly) ? (*effect & DROPEFFECT_COPY) : DROPEFFECT_NONE;
        // OLE передаёт экранные координаты курсора.
        POINT p{pt.x, pt.y};
        if (helper)
            helper->DragOver(&p, *effect);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        hover({}, false, false);
        supported = false;
        if (helper)
            helper->DragLeave();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
    {
        // Архиватор принимает копирование без удаления исходных файлов.
        auto allowed = *effect & DROPEFFECT_COPY;
        *effect = DROPEFFECT_NONE;
        // Оболочка удерживает список путей до ReleaseStgMedium.
        STGMEDIUM medium{};
        if (allowed && supported && hover(pt, true, archivesOnly) && SUCCEEDED(data->GetData(&format, &medium)))
        {
            try
            {
                // Имена копируются до освобождения носителя OLE.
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
            // OLE передаёт экранные координаты курсора.
            POINT p{pt.x, pt.y};
            helper->Drop(data, &p, *effect);
        }
        hover({}, false, false);
        supported = false;
        return S_OK;
    }
};

void RegisterArchiveDrop(HWND w, DropFolder hover, DropPaths accept)
{
    // COM-объект цели регистрируется для конкретного окна.
    auto target = Make<ArchiveDrop>(w, std::move(hover), std::move(accept));
    winrt::check_hresult(RegisterDragDrop(w, target.Get()));
}

std::vector<std::wstring> PickInputs(HWND w)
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
    auto hr = picker->Show(w);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(hr);
    // Системный массив удерживает все выбранные объекты.
    winrt::com_ptr<IShellItemArray> items;
    winrt::check_hresult(picker->GetResults(items.put()));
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
