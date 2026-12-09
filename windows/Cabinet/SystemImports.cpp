// Отложенные зависимости нативного CLI нужны только обработчикам CAB и 7-Zip.
// Разрешаем их из системного каталога при первом вызове соответствующего API.
#include <windows.h>
#include <delayimp.h>
#include <system_error>

static FARPROC WINAPI LoadSystemDependency(unsigned event,
                                           PDelayLoadInfo info) {
  if (event != dliNotePreLoadLibrary)
    return nullptr;
  HMODULE module =
      LoadLibraryExA(info->szDll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!module)
    throw std::system_error(GetLastError(), std::system_category(),
                            info->szDll);
  return reinterpret_cast<FARPROC>(module);
}

extern "C" const PfnDliHook __pfnDliNotifyHook2 = LoadSystemDependency;
