// Контракт встроенного просмотра. Архивы открывает вызывающее окно,
// текст и растровые изображения остаются внутри процесса Zyl.
#pragma once
#include "Desktop.h"
#include <functional>
#include <stop_token>

/// Извлекает ровно одну запись в отдельный каталог и удаляет её после закрытия.
/// browse вызывается синхронно. Ошибки чтения передаются обработчику паролей.
void PreviewMember(HWND owner, const Options &options, const Session &session, const Entry &entry,
                   unsigned depth, const std::function<void(const fs::path &)> &browse, std::stop_token stop = {});

/// Показывает проверенную копию в модальном окне без запуска ассоциированных приложений.
void ShowFilePreview(HWND owner, const Options &options, const fs::path &file, bool image);
