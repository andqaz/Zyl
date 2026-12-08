// Изолирует дочерние процессы и рабочие каталоги для чтения и обновления записей.
#pragma once
#include "Desktop.h"

fs::path Workspace(const fs::path &base);

std::string ReadBytes(const fs::path &);

void Command(const fs::path &exe, const std::vector<std::wstring> &args, const fs::path &cwd, const std::wstring &input,
             const fs::path &output, HANDLE ownerJob = nullptr);
