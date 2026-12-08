// Описывает исходные файлы для обновления без полной распаковки архива.
#pragma once
#include "Operation.h"
#include <map>
struct UpdateInput
{
    // Исходный путь на диске до подготовки рабочей папки.
    fs::path source;
    // Пустая папка является полноценным входным элементом.
    bool directory;
    // Ожидаемый объём обычного файла в байтах.
    uintmax_t size;
    // Снимок времени изменения учитывается при подготовке файлов к упаковке.
    fs::file_time_type modified;
};
using UpdateInputs = std::map<std::wstring, UpdateInput>;

/// Проверяет относительное имя, используемое внутри архива и рабочей папки.
std::wstring MemberPath(std::wstring name);

/// Перечисляет входы, исключая повторения, ссылки и сам редактируемый архив.
UpdateInputs PlanInputs(const Operation &op, const fs::path &excluded = {});

/// Собирает одну добавляемую ветвь под заданным архивным именем.
UpdateInputs BatchInputs(const Operation &, const PendingChange &);

/// Создаёт дерево имён; данные на одном томе доступны кодировщику через жёсткие ссылки.
void PrepareInputs(const Operation &op, const UpdateInputs &inputs, const fs::path &root, unsigned workers);
