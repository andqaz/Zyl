// Имена и публикация томов из рабочего каталога окна прогресса Windows.
// Перенос без замены защищает ранее созданные архивы при совпадении имён.
#pragma once
#include "Operation.h"

namespace volumes {
/// Возвращает имя ZIP или 7z без номера части, для обычного файла — пустой путь.
inline fs::path Base(const fs::path &path)
{
    auto number = path.extension().wstring();
    if (number.size() < 4 || number.find_first_not_of(L"0123456789", 1) != number.npos ||
        (number.size() > 4 && number[1] == L'0') || number == L".000") return {};
    auto base = path.parent_path() / path.stem();
    auto ext = base.extension().wstring();
    return !_wcsicmp(ext.c_str(), L".zip") || !_wcsicmp(ext.c_str(), L".7z") ? base : fs::path{};
}

/// Возвращает первый том после переноса всех частей. Отмена возвращает пустой путь.
/// При конфликте откатывает перенос и сообщает ошибку вызывающему окну.
fs::path PublishSet(const fs::path &source, const fs::path &target, Operation &op, bool fallback = false);
}
