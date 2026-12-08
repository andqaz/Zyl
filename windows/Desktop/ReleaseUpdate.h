/**
 * Метаданные стабильного релиза и проверенный установщик Windows x64.
 * Просмотрщик получает данные у GitHub в рабочем потоке и запускает установку
 * только после согласия пользователя и штатного закрытия окна архива.
 */
#pragma once
#include "Desktop.h"
#include <atomic>
#include <array>
#include <memory>

inline constexpr wchar_t ZylVersion[] = L"1.1.0";

struct ReleaseInfo {
    std::wstring version, asset, digest;
    uint64_t size{};
};

/// Запрашивает последний стабильный релиз. Пустая версия означает, что обновление не требуется.
ReleaseInfo FindRelease(std::wstring_view installed);
/// Проверяет ограничения и читает JSON. Непригодный для установки релиз вызывает исключение.
ReleaseInfo ParseRelease(const std::wstring &json, std::wstring_view installed);

struct UpdatePackage {
    fs::path file;
    Handle lock;
    ~UpdatePackage();
};

/// Скачивает установщик в отдельный каталог и сверяет размер и SHA-256 с метаданными GitHub.
std::shared_ptr<UpdatePackage> DownloadRelease(const ReleaseInfo &, const fs::path &profile,
                                              std::atomic_int &percent, const std::atomic_bool &cancel);
/// Запускает проверенный Inno Setup после завершения цикла сообщений просмотрщика.
void InstallRelease(UpdatePackage &package);
