// Планирование пакетного изменения и модель каталога для сверки перед публикацией.
#pragma once
#include "UpdateInputs.h"
struct Record
{
    // Размер используется для сравнения с ожидаемым снимком.
    uintmax_t size = 0;
    // Папка и признаки шифрования сохраняются при разборе каталога.
    bool folder = false, encrypted = false;
    // Шестнадцатеричное представление суммы из листинга 7-Zip.
    std::string crc;
};
using CatalogMap = std::map<std::wstring, Record>;

/// Подготавливает входы и точное множество записей для одного вызова кодировщика.
void PlanBatch(const Operation &, const fs::path &, unsigned, bool, CatalogMap &,
               UpdateInputs &, std::vector<std::wstring> &);

/// Проверяет назначения и возвращает пары имён для одной операции переименования.
std::vector<std::wstring> PlanRenames(const Operation &, CatalogMap &);
