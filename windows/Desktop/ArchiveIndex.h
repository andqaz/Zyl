// Индексирует родительские пути архива. Позиции в исходном каталоге
// сохраняют порядок дубликатов и исходные имена для команд извлечения.
#pragma once
#include "Desktop.h"
#include <map>

#include <stop_token>

/// Строки ссылаются на неизменяемый каталог. Только виртуальные папки принадлежат выдаче.
class ArchiveRows {
    friend class ArchiveIndex;
    std::vector<Entry> directories;
    // Число строк ограничено INT_MAX. Неотрицательные индексы адресуют исходный
    // каталог, отрицательные — виртуальные папки в порядке их добавления.
    const Entry *base{};
    std::vector<int32_t> order;
    const Entry &resolve(int32_t slot) const {
        return slot >= 0 ? base[slot] : directories[static_cast<size_t>(~slot)];
    }
public:
    ArchiveRows() = default;
    ArchiveRows(ArchiveRows &&) noexcept = default;
    ArchiveRows &operator=(ArchiveRows &&) noexcept = default;

    /// Число видимых записей.
    size_t size() const { return order.size(); }
    /// Признак пустой выдачи.
    bool empty() const { return order.empty(); }
    /// Запись для проверенного индекса ListView.
    const Entry &operator[](size_t pos) const { return resolve(order[pos]); }
    /// Проверяет индекс команды и выбрасывает out_of_range для устаревшей позиции.
    const Entry &at(size_t pos) const { return resolve(order.at(pos)); }
};

/// Рабочий поток сохраняет порядок файлов последней открытой папки.
/// Имена и данные файлов принадлежат неизменяемому каталогу.
struct FolderOrder {
    std::wstring path;
    std::vector<int32_t> files;
    int column = -1;
    bool descending = false;
};

/// Группирует позиции файлов по родительскому пути.
class ArchiveIndex {
    struct Directory {
        // Для последовательных записей достаточно диапазона. При первом разрыве
        // переходим на явные позиции, сохраняя порядок и повторяющиеся имена.
        size_t first{}, count{};
        std::vector<uint32_t> positions;
        void append(size_t index);
        unsigned modifiedDay{};
    };
    std::map<std::wstring, Directory> folders;

public:
    /// Строит индекс для конкретной версии каталога, включая пустые папки.
    explicit ArchiveIndex(const std::vector<Entry> &entries, std::stop_token stop = {});
    ArchiveIndex() = default;

    /// Проверяет путь из истории, включая неявные родительские папки.
    bool containsFolder(const std::wstring &prefix) const
    {
        auto it = folders.lower_bound(prefix);
        return prefix.empty() || (it != folders.end() && it->first.starts_with(prefix));
    }

    /// Возвращает детей папки или совпадения в её поддереве при поиске.
    ArchiveRows rows(const std::vector<Entry> &entries, const std::wstring &folder,
                     const std::wstring &query, int column, bool descending,
                     std::stop_token stop = {}, FolderOrder *cache = nullptr) const;
};
