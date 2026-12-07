// Описывает исходные файлы для обновления без полной распаковки архива.
#pragma once
#include "Operation.h"
#include <map>
struct UpdateInput
{
    fs::path source;
    bool directory;
    uintmax_t size;
    fs::file_time_type modified;
};
using UpdateInputs = std::map<std::wstring, UpdateInput>;

/// Проверяет относительное имя, используемое внутри архива и рабочей папки.
std::wstring MemberPath(std::wstring name);

/// Перечисляет входы, исключая повторения, ссылки и сам редактируемый архив.
UpdateInputs PlanInputs(const Operation &op);

/// Создаёт дерево имён; данные на одном томе доступны кодировщику через жёсткие ссылки.
void PrepareInputs(const Operation &op, const UpdateInputs &inputs, const fs::path &root, unsigned workers);
