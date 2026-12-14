// Связывает стандартные списки WinUI с независимым выбором кодировки имён и содержимого.
#include "EncodingPicker.h"
#include "Locale.h"
#include "Shell.h"

namespace
{
constexpr struct
{
    unsigned page;
    const wchar_t *label;
} pages[] = {{0, L""},
             {65001, L"UTF-8"},
             {1251, L"Windows-1251"},
             {866, L"DOS 866"},
             {20866, L"KOI8-R"},
             {1252, L"Windows-1252"},
             {437, L"DOS 437"},
             {850, L"DOS 850"},
             {1250, L"Windows-1250"},
             {1253, L"Windows-1253"},
             {1254, L"Windows-1254"},
             {1255, L"Windows-1255"},
             {1256, L"Windows-1256"},
             {28592, L"ISO-8859-2"},
             {28595, L"ISO-8859-5"},
             {932, L"Shift-JIS"},
             {936, L"GBK"},
             {949, L"CP949"},
             {950, L"Big5"},
             {1200, L"UTF-16 LE"},
             {1201, L"UTF-16 BE"},
             {54936, L"GB18030"},
             {51932, L"EUC-JP"}};
} // namespace
std::wstring PageName(unsigned page)
{
    for (auto [code, label] : pages)
        if (code == page)
            return label;
    return L"CP" + std::to_wstring(page);
}

controls::ComboBox EncodingPicker(const Options &options, bool text, const std::wstring &automatic, unsigned current,
                                  std::function<void(unsigned)> changed)
{
    controls::ComboBox box;
    const std::wstring title = text ? options.text(L"Encoding") : Tr(L"Кодировка ZIP");
    ui::Automation::AutomationProperties::SetName(box, title);
    controls::ToolTipService::SetToolTip(box, winrt::box_value(hstring(title)));
    box.FontSize(12);
    box.MaxWidth(text ? 236 : 200);
    auto label = options.text(L"AutoEncoding");
    if (!automatic.empty())
        label += L" (" + automatic + L")";
    for (auto [page, name] : pages)
    {
        if (!text && page == 1200)
            break;
        box.Items().Append(winrt::box_value(hstring(page ? std::wstring(name) : label)));
        if (page == current)
            box.SelectedIndex(box.Items().Size() - 1);
    }
    box.SelectionChanged([changed = std::move(changed)](Object const &sender, auto &&) {
        auto i = sender.as<controls::ComboBox>().SelectedIndex();
        if (size_t(i) < std::size(pages))
            changed(pages[i].page);
    });
    return box;
}

void Shell::BindZipEncoding()
{
    auto host = item<controls::Border>(L"ZipEncoding");
    const bool zip = !Disk() && (!session.autoEncoding.empty() || !_wcsicmp(archive.extension().c_str(), L".zip"));
    host.Visibility(zip ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!zip)
        return;
    // При переходах по истории сохраняем один список вместе с его шаблоном WinUI.
    const hstring key(Wide(options.language) + L"|" + session.autoEncoding);
    if (auto box = host.Child().try_as<controls::ComboBox>())
    {
        const auto index = box.SelectedIndex();
        if (size_t(index) < std::size(pages) && pages[index].page == session.codePage &&
            winrt::unbox_value<hstring>(box.Tag()) == key)
            return;
    }
    auto picker = EncodingPicker(options, false, session.autoEncoding, session.codePage, [this](unsigned page) {
        if (page == session.codePage)
            return;
        // Сохраняем старый выбор до успешной загрузки нового каталога.
        BindZipEncoding();
        if (!loading && !packing && pending.empty() && edits.empty() && CanLeave())
            Open(archive, session.password, page, parents, folder);
    });
    picker.Tag(winrt::box_value(key));
    host.Child(picker);
}
