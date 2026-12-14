// Связывает фоновые запросы GitHub с окном Win32 и обычным сценарием закрытия архива.
#pragma once
#include "ReleaseUpdate.h"
#include <future>

struct UpdateWorkflow {
    std::future<ReleaseInfo> lookup;
    std::shared_ptr<UpdatePackage> ready;

    /// Начинает фоновую проверку при открытии главного окна, максимум раз в сутки.
    void StartAutomatic(const Options &options);
    /// Обрабатывает ручную проверку или готовый результат автоматической проверки.
    void Check(HWND owner, const Options &options, bool manual);
};
