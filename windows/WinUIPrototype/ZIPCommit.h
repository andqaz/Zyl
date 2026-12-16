// Последний шаг обновления проверенного ZIP из WinUI. Резервное имя
// принадлежит уникальному каталогу операции на том же томе, что и архив.
#pragma once
#include <windows.h>
#include <filesystem>

namespace zipcommit
{
// Код исходной ошибки и запрет очистки каталога, если в нём может быть оригинал.
struct Result
{
    DWORD error;
    bool preserve;
};

// Возвращает исходное имя после частичной замены. Не перезаписывает файл,
// который мог появиться по этому пути за время операции.
inline Result Restore(const std::filesystem::path &source, const std::filesystem::path &backup, DWORD error)
{
    if (GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND)
        return {error, false};
    if (MoveFileW(backup.c_str(), source.c_str()))
        return {error, false};
    return {error, true};
}

// Заменяет исходник с сохранением старого файла до подтверждения успеха.
// При preserve вызывающий код должен показать путь и оставить каталог на диске.
inline Result Commit(const std::filesystem::path &source, const std::filesystem::path &candidate,
                     const std::filesystem::path &backup)
{
    if (ReplaceFileW(source.c_str(), candidate.c_str(), backup.c_str(), 0, nullptr, nullptr))
        return {ERROR_SUCCESS, false};
    return Restore(source, backup, GetLastError());
}
}
