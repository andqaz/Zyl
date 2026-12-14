// Разбирает действия уведомлений Windows до создания окна. Кнопки передают
// идентификатор операции, никогда не содержат путь или пароль.
#pragma once
#include <string>

namespace transfer
{
/// Отправляет действие открытому центру. При необходимости возвращает идентификатор для запуска нового окна.
bool ForwardAction(std::wstring &target);
/// Открывает центр для Portable при активации баннера.
void LaunchCenter(const std::wstring &id);
/// Создаёт ссылку на карточку или отмену в локальном MSIX.
std::wstring Uri(const std::wstring &id, bool cancel);
/// Проверяет регистрацию схемы локального MSIX.
bool Routed();
} // namespace transfer
