// Штатные запросы WinUI для команд, которым нужен ответ до изменения архива.
#pragma once
#include "WinUI.h"

/// Показывает ContentDialog в текущем XamlRoot. Пустые подписи убирают соответствующие действия.
controls::ContentDialogResult AskUser(const ui::FrameworkElement &root, std::wstring_view title, const Object &content,
                                      std::wstring_view accept = {}, std::wstring_view alternate = {},
                                      bool primaryDefault = false);
/// Возвращает подтверждение с безопасной отменой по умолчанию.
bool ConfirmAction(const ui::FrameworkElement &root, std::wstring_view title, std::wstring_view message,
                   std::wstring_view action);
/// Запрашивает непустой пароль, при отмене сохраняет старое значение.
bool AskSecret(const ui::FrameworkElement &root, const Options &options, std::wstring &secret);
/// Проверяет новое имя как один компонент архивного пути. Отмена возвращает пустую строку.
std::wstring AskName(const ui::FrameworkElement &root, const Options &options, const std::wstring &name,
                     std::wstring title = {});
/// Отображает сообщение с возможностью копировать текст и прокручивать длинные пути.
controls::TextBlock PromptText(std::wstring_view value);
