// Изолирует дочерние процессы и рабочие каталоги для чтения и обновления записей.
#pragma once
#include "Desktop.h"

fs::path Workspace(const fs::path &base);

std::string ReadBytes(const fs::path &);

/// Запускает декодер с паролем через stdin. При конечном limit ограничивает
/// запись stdout в output и прерывает задание при превышении объёма.
void Command(const fs::path &exe, const std::vector<std::wstring> &args, const fs::path &cwd, const std::wstring &input,
             const fs::path &output, HANDLE ownerJob = nullptr, uint64_t limit = UINT64_MAX, std::stop_token stop = {});
