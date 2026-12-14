// Хранение параметров повторяемых операций отдельно от общего журнала WinUI.
// Ключом служит GUID карточки. Секреты и решения о замене не сохраняются.
#pragma once
#include "../Progress/Operation.h"
#include <string_view>

namespace transfer
{
/// Сохраняет зашифрованный план. Сбой хранилища не должен прерывать основную операцию.
void SavePlan(std::wstring_view id, const Operation &job) noexcept;
/// Проверяет наличие плана перед показом кнопки повтора.
bool HasPlan(std::wstring_view id) noexcept;
/// Читает параметры в новую операцию с текущим профилем. Возвращает необходимость ввода пароля.
/// Повреждённый план или неизвестная версия вызывают исключение до запуска ядра.
bool LoadPlan(std::wstring_view id, Operation &job);
/// Удаляет параметры при завершении, отмене или удалении карточки.
void ForgetPlan(std::wstring_view id) noexcept;
} // namespace transfer
