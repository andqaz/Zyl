// Повторно использует карточки WinUI между центром операций и всплывающей панелью.
// Обновляет элементы по ID, чтобы сохранять фокус кнопок управления.
#pragma once
#include "Activity.h"
#include "WinUI.h"
#include <map>

namespace transfer
{
/// Коллекция карточек одного окна. Используется только из UI-потока.
struct OperationCards
{
    controls::Grid panel{nullptr};
    controls::StackPanel stack{nullptr};
    std::wstring focus;
    hstring markup;
    std::function<void(const Snapshot &)> retry;
    std::map<std::wstring, controls::Grid> cards;
    /// Обновляет список без перезапуска задач. В баннере нажатие открывает центр.
    void Draw(const std::vector<Snapshot> &rows, const Options &options, bool banner = false);
};
} // namespace transfer
