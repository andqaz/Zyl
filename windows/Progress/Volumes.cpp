// Публикация томов из окна прогресса. Переносит первый том последним
// и возвращает части в рабочий каталог при отмене или конфликте.
#include "Volumes.h"
#ifdef ZYL_WINUI
#include "../WinUIPrototype/ProtectedOutput.h"
#endif
#include <algorithm>
#include <system_error>

namespace volumes {
fs::path PublishSet(const fs::path &source, const fs::path &target, Operation &op, bool fallback)
{
    for (const auto &file : fs::directory_iterator(target.parent_path())) {
        auto base = Base(file.path());
        if (!base.empty() && !_wcsicmp(base.c_str(), target.c_str()))
            throw std::runtime_error(Utf8(op.options.text(L"VolumeExists")));
    }
    std::vector<std::pair<fs::path, fs::path>> parts;
    for (const auto &file : fs::directory_iterator(source.parent_path())) {
        if (Base(file.path()) == source)
            parts.emplace_back(file.path(), target.wstring() + file.path().extension().wstring());
    }
    auto first = fs::path(target.wstring() + L".001");
    auto it = std::find_if(parts.begin(), parts.end(), [&](const auto &p){ return p.second == first; });
    if (it == parts.end()) throw std::runtime_error("Missing .001");
    std::iter_swap(it, parts.end()-1);
#ifdef ZYL_WINUI
    if (fallback) {
        protected_output::Publish(op, parts);
        return first;
    }
#endif
    for (auto current = parts.begin(); current != parts.end(); ++current) {
        bool cancelled = WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0;
        if (!cancelled && MoveFileExW(current->first.c_str(), current->second.c_str(), 0)) continue;
        auto error = GetLastError();
        while (current != parts.begin()) {
            --current;
            if (!MoveFileExW(current->second.c_str(), current->first.c_str(), 0))
                throw std::system_error(GetLastError(), std::system_category());
        }
        if (cancelled) return {};
        throw std::system_error(error, std::system_category());
    }
    return first;
}
}
