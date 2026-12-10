// Передаёт выделение Проводника одним заданием в Zyl.Progress. Безымянная
// секция памяти наследуется через запускатель и не ограничена длиной строки команд.
#pragma once
#include <shobjidl.h>
#include <winrt/base.h>
#include <string>
#include <vector>

/// Запускает упаковку всех путей из items. Ошибки Shell и запуска возвращаются как HRESULT.
inline HRESULT LaunchSelection(IShellItemArray *items, const std::wstring &exe) noexcept {
    try {
        DWORD count;
        winrt::check_hresult(items->GetCount(&count));
        std::wstring paths;
        for (DWORD i = 0; i < count; ++i) {
            winrt::com_ptr<IShellItem> item;
            winrt::check_hresult(items->GetItemAt(i, item.put()));
            PWSTR raw = nullptr;
            winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
            std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
            paths.append(path.get()).push_back(0);
        }
        if (paths.empty() || paths.size() > MAXDWORD / sizeof(wchar_t)) return E_INVALIDARG;
        DWORD bytes = static_cast<DWORD>(paths.size() * sizeof(wchar_t));
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        winrt::handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, bytes, nullptr));
        winrt::check_bool(bool(mapping));
        auto view = MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, bytes);
        winrt::check_bool(view != nullptr);
        memcpy(view, paths.data(), bytes);
        UnmapViewOfFile(view);

        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> storage(size);
        auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        winrt::check_bool(InitializeProcThreadAttributeList(list, 1, 0, &size));
        std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype(&DeleteProcThreadAttributeList)> attributes(list, DeleteProcThreadAttributeList);
        HANDLE handle = mapping.get();
        winrt::check_bool(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &handle, sizeof(handle), nullptr, nullptr));
        std::wstring command = L"\"" + exe + L"\" create-selection " +
            std::to_wstring(reinterpret_cast<uintptr_t>(handle)) + L" " + std::to_wstring(bytes);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = list;
        PROCESS_INFORMATION child{};
        winrt::check_bool(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &child));
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        return S_OK;
    } catch (...) { return winrt::to_hresult(); }
}
