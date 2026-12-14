// Связывает процессы сжатия и распаковки с единственной панелью уведомлений сеанса.
#pragma once
#include "../Progress/Options.h"
#include "WinUI.h"

namespace transfer
{
/// Возвращает true при запуске или наличии панели. Иначе используется системный баннер.
bool OfferStack();
/// Проверяет, что панель готова показывать карточки вместо системных баннеров.
bool StackVisible();
/// Открывает окно без активации и закрывает его после завершения группы.
void ShowStack(ui::Window const &window, const Options &options);
} // namespace transfer
