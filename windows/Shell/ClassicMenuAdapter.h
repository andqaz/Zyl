/**
 * Адаптер команд Zyl для файловых менеджеров с классическим меню Windows.
 * Получает выделение через IShellExtInit и передаёт его тем же командам,
 * которые обслуживают современное меню, включая групповое сжатие.
 */
#pragma once
#include "ClassicMenuBitmap.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>

// Порядок видимых команд определяет относительные идентификаторы IContextMenu.
template<class Create, class Archive, class Extract, class Sfx>
class ClassicMenuAdapter : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IShellExtInit, IContextMenu, IObjectWithSite>
{
    Microsoft::WRL::ComPtr<IShellItemArray> selection;
    Microsoft::WRL::ComPtr<IExplorerCommand> commands[4];
    UINT count = 0;
    HBITMAP menuBitmap = nullptr;

    Microsoft::WRL::ComPtr<IUnknown> site;

    // Explorer включает команды MSIX в «Показать дополнительные параметры».
    // В COM-суррогате окно владельца надёжнее имени процесса самой DLL.
    HWND MenuOwner() const
    {
        HWND owner = nullptr;
        if (!site || FAILED(IUnknown_GetWindow(site.Get(), &owner)) || !owner) {
            GUITHREADINFO gui{sizeof(gui)};
            if (!GetGUIThreadInfo(0, &gui)) return nullptr;
            owner = gui.hwndMenuOwner ? gui.hwndMenuOwner : gui.hwndActive;
        }
        return GetAncestor(owner, GA_ROOT);
    }

    static const char* verb(UINT offset)
    {
        static constexpr const char* names[] = {"Zyl.Create", "Zyl.Archive", "Zyl.Extract", "Zyl.Sfx"};
        return names[offset];
    }

    static const wchar_t* wideVerb(UINT offset)
    {
        static constexpr const wchar_t* names[] = {L"Zyl.Create", L"Zyl.Archive", L"Zyl.Extract", L"Zyl.Sfx"};
        return names[offset];
    }

public:
    ~ClassicMenuAdapter() { if (menuBitmap) DeleteObject(menuBitmap); }

    IFACEMETHODIMP SetSite(IUnknown* host) override
    {
        site = host;
        return S_OK;
    }

    IFACEMETHODIMP GetSite(REFIID iid, void** result) override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        return site ? site->QueryInterface(iid, result) : E_FAIL;
    }

    // Сбрасывает результаты предыдущего вызова даже при ошибке нового выделения.
    IFACEMETHODIMP Initialize(PCIDLIST_ABSOLUTE, IDataObject* data, HKEY) override
    {
        count = 0;
        selection.Reset();
        return data ? SHCreateShellItemArrayFromDataObject(data, IID_PPV_ARGS(&selection)) : E_INVALIDARG;
    }

    // Добавляет только доступные действия в диапазоне ID, выделенном оболочкой.
    IFACEMETHODIMP QueryContextMenu(HMENU menu, UINT index, UINT first, UINT last, UINT flags) override
    {
        count = 0;
        if (!selection || (flags & CMF_DEFAULTONLY) || first > last) return S_OK;
        HWND owner = MenuOwner();
        wchar_t host[64]{};
        GetClassNameW(owner, host, ARRAYSIZE(host));
        if (!wcscmp(host, L"CabinetWClass") || !wcscmp(host, L"ExploreWClass") ||
            !wcscmp(host, L"Progman") || !wcscmp(host, L"WorkerW") || !wcscmp(host, L"File Pilot") ||
            !wcscmp(host, L"TTOTAL_CMD"))
            return S_OK;
        commands[0] = Microsoft::WRL::Make<Create>();
        commands[1] = Microsoft::WRL::Make<Archive>();
        commands[2] = Microsoft::WRL::Make<Extract>();
        commands[3] = Microsoft::WRL::Make<Sfx>();
        for (auto& command : commands) {
            if (!command) return E_OUTOFMEMORY;
            EXPCMDSTATE state{};
            if (FAILED(command->GetState(selection.Get(), TRUE, &state)) || state != ECS_ENABLED) break;
            PWSTR label = nullptr;
            HRESULT hr = command->GetTitle(selection.Get(), &label);
            if (FAILED(hr)) return hr;
            if (!menuBitmap) {
                std::wstring path;
                if (SUCCEEDED(SiblingPath(path, L"Assets\\Zyl.png"))) menuBitmap = LoadClassicMenuBitmap(path.c_str());
            }
            MENUITEMINFOW item{sizeof(item)};
            item.fMask = MIIM_ID | MIIM_STRING | (menuBitmap ? MIIM_BITMAP : 0);
            item.wID = first + count;
            item.dwTypeData = label;
            item.hbmpItem = menuBitmap;
            BOOL added = InsertMenuItemW(menu, index + count, TRUE, &item);
            CoTaskMemFree(label);
            if (!added) return E_FAIL;
            if (count++ == last - first) break;
        }
        return MAKE_HRESULT(SEVERITY_SUCCESS, 0, count);
    }

    // Поддерживает вызов по смещению команды и по её каноническому имени.
    IFACEMETHODIMP InvokeCommand(CMINVOKECOMMANDINFO* info) override
    {
        if (!info || info->cbSize < sizeof(*info)) return E_INVALIDARG;
        UINT offset = LOWORD(reinterpret_cast<ULONG_PTR>(info->lpVerb));
        auto* wide = reinterpret_cast<CMINVOKECOMMANDINFOEX*>(info);
        if (info->cbSize >= sizeof(*wide) && (info->fMask & CMIC_MASK_UNICODE) && !IS_INTRESOURCE(wide->lpVerbW)) {
            for (offset = 0; offset < count; ++offset)
                if (!_wcsicmp(wide->lpVerbW, wideVerb(offset))) break;
        } else if (!IS_INTRESOURCE(info->lpVerb)) {
            for (offset = 0; offset < count; ++offset)
                if (!_stricmp(info->lpVerb, verb(offset))) break;
        }
        return offset < count ? commands[offset]->Invoke(selection.Get(), nullptr) : E_INVALIDARG;
    }

    // Возвращает стабильные имена для клиентов, вызывающих команды программно.
    IFACEMETHODIMP GetCommandString(UINT_PTR id, UINT type, UINT*, LPSTR out, UINT size) override
    {
        if (id >= count) return E_INVALIDARG;
        if (type == GCS_VALIDATEA || type == GCS_VALIDATEW) return S_OK;
        if (!out || !size) return E_INVALIDARG;
        if (type == GCS_VERBA) return StringCchCopyA(out, size, verb(static_cast<UINT>(id)));
        if (type == GCS_VERBW) return StringCchCopyW(reinterpret_cast<LPWSTR>(out), size,
                                                     wideVerb(static_cast<UINT>(id)));
        return E_NOTIMPL;
    }
};
