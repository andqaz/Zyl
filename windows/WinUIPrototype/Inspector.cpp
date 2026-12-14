// Панель сведений и панель навигации. Значки типов извлекаются из Shell
// по расширению, обращений к файлам внутри архива для этого не требуется.
#include "../../shared/formats.h"
#include "Locale.h"
#include "Shell.h"
#include <commctrl.h>
#include <commoncontrols.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")

namespace
{
using Toggle = controls::Primitives::ToggleButton;
ui::Visibility Show(bool on)
{
    return on ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}
std::wstring Number(size_t n)
{
    auto s = std::to_wstring(n);
    for (int i = int(s.size()) - 3; i > 0; i -= 3)
        s.insert(i, 1, L'\x202f');
    return s;
}

// Для панели сведений берём исходный значок 256×256. В списке Jumbo у старых
// типов файлов иногда находится маленькая картинка с прозрачными полями.
HICON DetailsIcon(const wchar_t *sample, DWORD attributes)
{
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(sample, attributes, &info, sizeof(info), SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES))
        return nullptr;

    for (int size : {SHIL_JUMBO, SHIL_EXTRALARGE})
    {
        winrt::com_ptr<IImageList2> images;
        if (FAILED(SHGetImageList(size, IID_PPV_ARGS(images.put()))))
            continue;
        int width{}, height{};
        if (size == SHIL_JUMBO && SUCCEEDED(images->GetOriginalSize(info.iIcon, ILGOS_ALWAYS, &width, &height)) &&
            std::max(width, height) < 120)
            continue;
        HICON icon{};
        if (SUCCEEDED(images->GetIcon(info.iIcon, ILD_TRANSPARENT, &icon)) && icon)
            return icon;
    }
    return nullptr;
}
} // namespace

ui::Media::ImageSource Shell::Icon(const Entry &entry, bool large)
{
    const auto extension = entry.folder ? L"/" : fs::path(entry.name).extension().wstring();
    const auto format = entry.folder ? nullptr : zylFormatForPath(entry.name.c_str());
    // У .tar.gz и .gz разная графика. Выбираем кадр по фактическому DPI окна.
    const auto iconSize = MulDiv(large ? 120 : 20, GetDpiForWindow(hwnd), 96);
    auto key = std::to_wstring(iconSize) + L":" + (format ? std::wstring(format->asset) : extension);
    if (large)
        key = L"detail:" + key;
    if (auto it = icons.find(key); it != icons.end())
        return it->second;
    // Крупные изображения могут занимать сотни КиБ каждое. Кэшируем только
    // значки списка и последний большой значок для панели сведений.
    if (large)
        std::erase_if(icons, [](const auto &pair) { return pair.first.starts_with(L"detail:"); });
    else if (icons.size() >= 128)
        icons.clear();
    SHFILEINFOW info{};
    if (format)
    {
        const auto path = options.home / L"Assets" / (std::wstring(format->asset) + L".ico");
        info.hIcon =
            static_cast<HICON>(LoadImageW(nullptr, path.c_str(), IMAGE_ICON, iconSize, iconSize, LR_LOADFROMFILE));
    }
    const auto sample = entry.folder ? std::wstring(L"folder") : L"sample" + extension;
    const DWORD attributes = entry.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (large && !info.hIcon)
        info.hIcon = DetailsIcon(sample.c_str(), attributes);
    if (!info.hIcon &&
        !SHGetFileInfoW(sample.c_str(), attributes, &info, sizeof(info),
                        SHGFI_ICON | SHGFI_USEFILEATTRIBUTES | (large ? SHGFI_LARGEICON : SHGFI_SMALLICON)))
        return nullptr;
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::com_ptr<IWICBitmap> bitmap;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()));
    if (SUCCEEDED(hr))
        hr = factory->CreateBitmapFromHICON(info.hIcon, bitmap.put());
    DestroyIcon(info.hIcon);
    if (FAILED(hr))
        return nullptr;
    UINT width{}, height{};
    bitmap->GetSize(&width, &height);
    ui::Media::Imaging::WriteableBitmap icon(width, height);
    auto pixels = icon.PixelBuffer();
    winrt::com_ptr<IWICBitmapSource> source;
    if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, bitmap.get(), source.put())) ||
        FAILED(source->CopyPixels(nullptr, 4 * width, pixels.Capacity(), pixels.data())))
        return nullptr;
    icon.Invalidate();
    return icons.emplace(key, icon).first->second;
}

void Shell::Inspect()
{
    UpdateActions();
    auto count = list.SelectedItems().Size();
    auto i = list.SelectedIndex();
    bool selected = visible && size_t(i) < visible->rows.size() && count;
    bool single = selected && count == 1;
    bool file = single && !visible->rows[i].folder;
    item<controls::Button>(L"Preview").IsEnabled(file);
    item<controls::Button>(L"Copy").IsEnabled(single);
    item<controls::AppBarButton>(L"Extract")
        .Label(Disk()     ? Tr(L"Извлечь…")
               : selected ? Tr(L"Извлечь выбранное")
                          : Tr(L"Извлечь всё"));
    if (!visible)
        return;
    auto status = Tr(L"Элементов: ") + Number(visible->rows.size());
    if (count)
        status += Tr(L"      Выбрано: ") + Number(count);
    item<controls::TextBlock>(L"Count").Text(status);
    if (item<controls::Grid>(L"Inspector").Visibility() != ui::Visibility::Visible)
        return;
    item<Toggle>(L"ViewTab").IsEnabled(file);
    if (!file)
        previewTab = false;
    auto badge = item<controls::Image>(L"Badge");
    auto name = item<controls::TextBlock>(L"FileName");
    auto info = item<controls::TextBlock>(L"FileInfo");
    auto action = item<controls::Button>(L"ShowPreview");
    item<controls::Button>(L"RevealArchive").Visibility(Show(!Disk() && !single));
    action.Visibility(Show(single));
    action.Content(winrt::box_value(hstring(file ? Tr(L"Открыть просмотр") : Tr(L"Открыть папку"))));
    item<Toggle>(L"InfoTab").IsChecked(!previewTab);
    item<Toggle>(L"ViewTab").IsChecked(previewTab);
    badge.Tag(nullptr);
    badge.Visibility(ui::Visibility::Visible);
    badge.Width(120);
    badge.Height(120);
    item<controls::Grid>(L"TextPanel").Visibility(ui::Visibility::Collapsed);
    item<controls::ScrollViewer>(L"InspectorDetails").Visibility(ui::Visibility::Visible);
    item<controls::TextBox>(L"PreviewText").Text(L"");
    auto encoding = item<controls::Border>(L"TextEncoding");
    encoding.Child(nullptr);
    info.Text(L"");
    info.Visibility(Show(previewTab && file));
    item<controls::StackPanel>(L"Fields").Visibility(Show(!previewTab || !file));
    auto field = [this](int index, const auto &key, const auto &value) {
        const wchar_t *keys[] = {L"Key1", L"Key2", L"Key3"};
        const wchar_t *values[] = {L"Value1", L"Value2", L"Value3"};
        item<controls::TextBlock>(keys[index]).Text(key);
        item<controls::TextBlock>(values[index]).Text(value);
    };
    if (!single)
    {
        if (Disk())
        {
            auto leaf = directory.filename().wstring();
            badge.Source(Icon(Entry{leaf, 0, true, false}, true));
            name.Text(count ? Tr(L"Выбрано: ") + Number(count) : leaf.empty() ? directory.wstring() : leaf);
            field(0, Tr(L"Тип"), Tr(L"Папка"));
            field(1, Tr(L"Элементов: "), Number(visible->data->entries.size()));
            field(2, Tr(L"Расположение"), directory.wstring());
            return;
        }
        Entry entry{archive.filename().wstring(), session.size, false, false};
        badge.Source(Icon(entry, true));
        name.Text(count ? Tr(L"Выбрано: ") + Number(count) : entry.name);
        field(0, Tr(L"Размер архива"), LocalSize(session.size));
        field(1, Tr(L"Записей в архиве"), Number(visible->data->entries.size()));
        field(2, Tr(L"Расположение"), (parents.empty() ? archive : parents.front()).parent_path().wstring());
        return;
    }
    const auto &entry = visible->rows[i];
    name.Text(fs::path(entry.name).filename().wstring());
    if (previewTab)
        badge.Source(Icon(entry, true));
    else
        FileImage(badge, entry, true);
    if (file)
        field(0, Tr(L"Размер"), LocalSize(entry.size));
    else
        field(0, Tr(L"Тип"), Tr(L"Папка"));
    wchar_t date[32] = L"—";
    if (auto d = entry.modifiedDay)
        swprintf_s(date, L"%02u.%02u.%04u", d % 100, (d / 100) % 100, d / 10000);
    field(1, Tr(L"Дата изменения"), date);
    field(2, Disk() ? Tr(L"Расположение") : Tr(L"Путь в архиве"),
          Disk() ? (directory / entry.name).wstring()
          : file ? entry.name
                 : visible->prefix + entry.name);
    if (previewTab && file && !loading && !reading)
    {
        if (zylFormatForPath(entry.name.c_str()) || entry.encrypted)
            info.Text(Tr(L"Для просмотра откройте файл."));
        else
            Preview(true);
        if (info.Text().empty())
            info.Visibility(ui::Visibility::Collapsed);
    }
}
