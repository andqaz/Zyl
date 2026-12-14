// Проверяет одинаковый набор действий IExplorerCommand и IContextMenu.
// Использует временные объекты файловой системы без регистрации расширения.
#define ZYL_STORE_BUILD
#define ZYL_WINUI
#include "../Shell/ExplorerCommand.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;

namespace
{
void Check(const std::vector<fs::path> &paths, UINT expected)
{
    std::vector<PCIDLIST_ABSOLUTE> ids;
    for (const auto &path : paths)
    {
        PIDLIST_ABSOLUTE id{};
        assert(SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr)));
        ids.push_back(id);
    }
    ComPtr<IShellItemArray> selection;
    assert(SUCCEEDED(SHCreateShellItemArrayFromIDLists(static_cast<UINT>(ids.size()), ids.data(), &selection)));
    for (auto id : ids)
        CoTaskMemFree(const_cast<PIDLIST_ABSOLUTE>(id));

    ComPtr<IExplorerCommand> commands[] = {Make<CreateCommand>(), Make<ArchiveCommand>(), Make<ExtractCommand>(),
                                           Make<SfxCommand>()};
    std::vector<std::wstring> titles;
    for (auto &command : commands)
    {
        EXPCMDSTATE state{};
        assert(SUCCEEDED(command->GetState(selection.Get(), TRUE, &state)));
        assert(state == (titles.size() < expected ? ECS_ENABLED : ECS_HIDDEN));
        PWSTR text{};
        assert(SUCCEEDED(command->GetTitle(selection.Get(), &text)));
        titles.emplace_back(text);
        CoTaskMemFree(text);
    }
    assert(titles[0] != titles[1]);
    auto classic = Make<ClassicMenu>();
    ComPtr<IDataObject> data;
    assert(SUCCEEDED(selection->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data))));
    assert(SUCCEEDED(classic->Initialize(nullptr, data.Get(), nullptr)));
    auto menu = CreatePopupMenu();
    assert(classic->QueryContextMenu(menu, 0, 1, 20, CMF_NORMAL) == expected);
    const char *verbs[] = {"Zyl.Create", "Zyl.Archive", "Zyl.Extract", "Zyl.Sfx"};
    for (UINT i = 0; i < expected; ++i)
    {
        wchar_t label[128]{};
        assert(GetMenuStringW(menu, i, label, 128, MF_BYPOSITION) && label == titles[i]);
        char verb[64]{};
        assert(SUCCEEDED(classic->GetCommandString(i, GCS_VERBA, nullptr, verb, 64)));
        assert(!strcmp(verb, verbs[i]));
    }
    DestroyMenu(menu);
}
} // namespace

int main()
{
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    auto base = fs::current_path() / ("menu-test-" + std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(base));
    auto dir = base / L"folder.zip";
    fs::create_directory(dir);
    Check({dir}, 1);
    for (auto name : {L"file.txt", L"noextension", L"test.ZIP", L"test.7z", L"test.rar", L"test.iso"})
    {
        auto file = base / name;
        std::ofstream(file).close();
        Check({file}, file.extension() == L".ZIP" ? 4 : zylFormatForPath(file.c_str()) ? 3 : 1);
        Check({file, dir}, 1);
        fs::remove(file);
    }
    fs::remove(dir);
    fs::remove(base);
    CoUninitialize();
    puts("13 selections, both menu APIs OK");
}
