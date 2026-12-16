// Положение всплывающей панели WinUI. Сохраняет угол рабочего стола,
// учитывает масштаб монитора и системное отключение анимации.
#pragma once
#include "WinUI.h"

namespace transfer
{
/// Управляет перемещением одного окна без изменения фокуса основного приложения.
class StackPlacement
{
    HWND hwnd{};
    fs::path settings;
    int corner{1};
    POINT pressed{}, start{}, end{};
    bool dragging{};
    ULONGLONG began{};
    ui::DispatcherTimer animation;
    void Snap(bool animate, HMONITOR monitor = nullptr);
    void Frame();
    void Choose(int index, HMONITOR monitor = nullptr);

  public:
    /// Подключает перетаскивание заголовка и команды выбора угла из XAML.
    void Bind(HWND window, const controls::Grid &panel, const fs::path &profile);
    /// Обновляет размеры по содержимому, сохраняя выбранный угол.
    void Layout(const controls::Grid &panel);
    /// Останавливает анимацию при закрытии панели.
    void Stop();
};
} // namespace transfer
