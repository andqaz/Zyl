// Настройка запуска WinUI. Для библиотек хранится ключ, чтобы учитывать
// перенаправление папок Windows. Для своей папки сохраняется полный путь.
#include "StartupFolder.h"
#include "Locale.h"
#include "Places.h"
#include "Prompts.h"

namespace
{
constexpr wchar_t defaultKey[] = L"Documents";
constexpr wchar_t setting[] = L"StartupFolder";

std::wstring ReadChoice(const fs::path &profile)
{
    std::wstring value(32768, L'\0');
    auto size = GetPrivateProfileStringW(L"Zyl", setting, defaultKey, value.data(), static_cast<DWORD>(value.size()),
                                         (profile / L"winui.ini").c_str());
    value.resize(size);
    try
    {
        return wf::Uri::UnescapeComponent(value).c_str();
    }
    catch (const winrt::hresult_error &)
    {
        return defaultKey;
    }
}

bool SaveChoice(const ui::FrameworkElement &panel, const fs::path &profile, const std::wstring &value)
{
    // Старые INI могут быть в системной кодировке, поэтому сохраняем путь в ASCII.
    auto encoded = wf::Uri::EscapeComponent(value);
    if (encoded.size() < 32767 &&
        WritePrivateProfileStringW(L"Zyl", setting, encoded.c_str(), (profile / L"winui.ini").c_str()))
        return true;
    AskUser(panel, Tr(L"Не удалось сохранить настройки"), PromptText(value));
    return false;
}
} // namespace

fs::path StartupFolder(const fs::path &profile)
{
    auto key = ReadChoice(profile);
    auto folders = LibraryFolders();
    std::error_code ec;
    if (fs::path(key).is_absolute() && fs::is_directory(key, ec))
        return key;
    for (const auto &name : {key, std::wstring(defaultKey)})
        for (const auto &folder : folders)
            if (folder.libraryKey == name && fs::is_directory(folder.path, ec))
                return folder.path;
    for (const auto &folder : folders)
        if (fs::is_directory(folder.path, ec))
            return folder.path;
    return fs::current_path();
}

void BindStartupFolder(const controls::NavigationView &panel, HWND owner, const fs::path &profile)
{
    auto box = panel.FindName(L"Startup").as<controls::ComboBox>();
    auto path = panel.FindName(L"StartupPath").as<controls::TextBlock>();
    auto folders = LibraryFolders();
    auto key = ReadChoice(profile);
    int selected = -1;
    for (const auto &folder : folders)
    {
        if (folder.libraryKey == key || (selected < 0 && folder.libraryKey == defaultKey))
            selected = static_cast<int>(box.Items().Size());
        box.Items().Append(winrt::box_value(hstring(folder.name)));
    }
    if (fs::path(key).is_absolute())
    {
        selected = static_cast<int>(box.Items().Size());
        box.Items().Append(winrt::box_value(hstring(Tr(L"Своя папка"))));
        path.Text(key);
    }
    else if (selected >= 0)
        path.Text(folders[selected].path.wstring());
    box.SelectedIndex(selected);
    box.SelectionChanged([profile, path, folders, selected](const Object &sender, auto &&) mutable {
        auto choices = sender.as<controls::ComboBox>();
        int index = choices.SelectedIndex();
        if (index < 0 || index == selected)
            return;
        if (size_t(index) < folders.size())
        {
            if (!SaveChoice(path, profile, folders[index].libraryKey))
            {
                choices.SelectedIndex(selected);
                return;
            }
            path.Text(folders[index].path.wstring());
        }
        selected = index;
        if (size_t(index) < folders.size() && choices.Items().Size() > folders.size())
            choices.Items().RemoveAtEnd();
    });
    panel.FindName(L"ChooseStartup")
        .as<controls::Button>()
        .Click([box, path, owner, profile, count = int(folders.size())](auto &&, auto &&) {
            try
            {
                auto chosen = Pick(owner, true, false);
                if (chosen.empty() || !SaveChoice(path, profile, chosen.wstring()))
                    return;
                if (box.Items().Size() == uint32_t(count))
                    box.Items().Append(winrt::box_value(hstring(Tr(L"Своя папка"))));
                box.SelectedIndex(count);
                path.Text(chosen.wstring());
            }
            catch (const winrt::hresult_error &error)
            {
                AskUser(path, Tr(L"Ошибка"), PromptText(error.message()));
            }
        });
}
