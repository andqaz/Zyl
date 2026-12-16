// Собирает изменения в один запрос обновления 7-Zip. Нетронутые записи
// остаются вне списка, поэтому кодировщик переносит их из исходного архива.
#include "BatchUpdate.h"
#include <set>

void PlanBatch(const Operation &op, const fs::path &root, unsigned workers, bool encrypted,
               CatalogMap &expected, UpdateInputs &inputs, std::vector<std::wstring> &names)
{
    std::set<std::wstring> filters;
    for (const auto &change : op.batch)
    {
        if (!change.renameTo.empty()) continue;
        auto member = MemberPath(change.member);
        if (change.source.empty())
        {
            bool found = expected.erase(member) != 0;
            auto prefix = member + L"/";
            for (auto it = expected.lower_bound(prefix); it != expected.end() && it->first.starts_with(prefix);)
            {
                found = true;
                it = expected.erase(it);
            }
            if (!found)
                throw std::runtime_error(Utf8(member));
            filters.insert(member);
            auto parent = fs::path(member).parent_path();
            fs::create_directories(root / parent);
            // При -spd звёздочка является невозможным буквальным именем Windows.
            // Она переключает сканер диска на перечисление папки: отсутствие
            // удаляемого файла тогда штатно попадает в состояние q (только в архиве).
            filters.insert((parent / L"*").generic_wstring());
            continue;
        }
        for (auto &[name, item] : BatchInputs(op, change))
        {
            auto current = expected.find(name);
            if (current != expected.end())
            {
                if (current->second.folder && item.directory)
                    continue;
                if (!change.replace || current->second.folder || item.directory)
                    throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + name));
            }
            auto prefix = name + L"/";
            auto child = expected.lower_bound(prefix);
            if (child != expected.end() && child->first.starts_with(prefix))
            {
                if (item.directory) continue; // В архиве папка представлена только дочерними записями.
                throw std::runtime_error(Utf8(name));
            }
            for (auto pos = name.find(L'/'); pos != name.npos; pos = name.find(L'/', pos + 1))
            {
                auto parent = expected.find(name.substr(0, pos));
                if (parent != expected.end() && !parent->second.folder)
                    throw std::runtime_error(Utf8(name));
            }
            filters.insert(name);
            if (!inputs.emplace(name, item).second)
                throw std::runtime_error(Utf8(name));
            expected[name] = {item.size, item.directory, encrypted && !item.directory, {}};
        }
    }
    if (filters.empty())
        throw std::runtime_error(Utf8(op.options.text(L"NoChange")));
    names.assign(filters.begin(), filters.end());
    PrepareInputs(op, inputs, root, workers);
}

// Переносим метаданные всего поддерева в ожидаемом каталоге; соседние имена с тем же префиксом сохраняются.
std::vector<std::wstring> PlanRenames(const Operation &op, CatalogMap &expected)
{
    std::vector<std::wstring> arguments;
    for (const auto &item : op.batch) {
        if (item.renameTo.empty()) continue;
        auto from = MemberPath(item.member), to = MemberPath(item.renameTo);
        if (from == to || to.starts_with(from + L"/") || from.starts_with(to + L"/"))
            throw std::runtime_error(Utf8(op.options.text(L"Invalid")));
        for (auto slash = to.find(L'/'); slash != to.npos; slash = to.find(L'/', slash + 1))
        {
            auto parent = expected.find(to.substr(0, slash));
            if (parent != expected.end() && !parent->second.folder)
                throw std::runtime_error(Utf8(op.options.text(L"Invalid")));
        }
        auto child = expected.lower_bound(to + L"/");
        if (expected.contains(to) || (child != expected.end() && child->first.starts_with(to + L"/")))
            throw std::runtime_error(Utf8(op.options.text(L"Exists") + L": " + to));
        CatalogMap moved;
        auto take = [&](auto it) {
            auto target = to + it->first.substr(from.size());
            moved.emplace(std::move(target), std::move(it->second));
            return expected.erase(it);
        };
        if (auto it = expected.find(from); it != expected.end()) take(it);
        const auto prefix = from + L"/";
        for (auto it = expected.lower_bound(prefix); it != expected.end() && it->first.starts_with(prefix);)
            it = take(it);
        if (moved.empty()) throw std::runtime_error(Utf8(from));
        expected.merge(moved);
        arguments.insert(arguments.end(), {from, to});
    }
    return arguments;
}
