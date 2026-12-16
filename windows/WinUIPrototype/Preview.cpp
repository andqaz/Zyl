// Общий для боковой панели и окна механизм предпросмотра. Чтение записи
// ограничено PreviewMember, декодирование растров ограничено числом пикселей.
#include "../../shared/formats.h"
#include "../Desktop/MemberPreview.h"
#include "../Desktop/Process.h"
#include "Activity.h"
#include "EncodingPicker.h"
#include "Locale.h"
#include "Shell.h"
#include "TextEncoding.h"
#include <algorithm>
#include <limits>
#include <shlwapi.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")

namespace
{
ui::Media::ImageSource Decode(const fs::path &path, UINT maxEdge)
{
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::check_hresult(
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put())));
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::check_hresult(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                            WICDecodeMetadataCacheOnDemand, decoder.put()));
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::check_hresult(decoder->GetFrame(0, frame.put()));
    UINT w{}, h{};
    winrt::check_hresult(frame->GetSize(&w, &h));
    if (!w || !h || w > 16384 || h > 16384 || uint64_t(w) * h > (16ull << 20))
        throw std::runtime_error("Image too large");
    // Масштабируем до создания буфера XAML. Полный просмотр сохраняет исходные пиксели.
    auto input = frame.as<IWICBitmapSource>();
    const UINT edge = std::max(w, h);
    if (maxEdge && edge > maxEdge)
    {
        w = std::max(1u, UINT(uint64_t(w) * maxEdge / edge));
        h = std::max(1u, UINT(uint64_t(h) * maxEdge / edge));
        winrt::com_ptr<IWICBitmapScaler> scaler;
        winrt::check_hresult(factory->CreateBitmapScaler(scaler.put()));
        winrt::check_hresult(scaler->Initialize(input.get(), w, h, WICBitmapInterpolationModeFant));
        input = scaler.as<IWICBitmapSource>();
    }
    winrt::com_ptr<IWICBitmapSource> source;
    winrt::check_hresult(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, input.get(), source.put()));
    ui::Media::Imaging::WriteableBitmap image(w, h);
    auto buffer = image.PixelBuffer();
    winrt::check_hresult(source->CopyPixels(nullptr, w * 4, buffer.Capacity(), buffer.data()));
    image.Invalidate();
    return image;
}
} // namespace

void ShowFilePreview(HWND owner, const Options &, const fs::path &file, bool image)
{
    auto shell = static_cast<Shell *>(GetPropW(owner, L"ZylShell"));
    if (shell)
        shell->ShowDocument(file, image);
}

void Shell::ShowDocument(const fs::path &file, bool image)
{
    if (image)
    {
        constexpr int previewWidth = 226;
        auto bitmap = Decode(file, inlinePreview ? MulDiv(previewWidth, GetDpiForWindow(hwnd), 96) : 0);
        if (!inlinePreview)
            Dialog(file.filename().wstring(), L"", true);
        auto visual = inlinePreview ? item<controls::Image>(L"Badge")
                                    : popup.Content().as<controls::Grid>().FindName(L"Picture").as<controls::Image>();
        visual.Source(bitmap);
        visual.Visibility(ui::Visibility::Visible);
        if (inlinePreview)
        {
            visual.Width(previewWidth);
            visual.Height(198);
        }
        return;
    }
    auto bytes = ReadBytes(file);
    const auto detected = DetectTextPage(bytes);
    const bool side = inlinePreview;
    auto text = DecodeText(bytes, detected);
    if (!side)
        Dialog(file.filename().wstring(), L"", true);
    auto panel = side ? root : popup.Content().as<controls::Grid>();
    auto display =
        [box = side ? item<controls::TextBox>(L"PreviewText") : controls::TextBox{nullptr},
         message = side ? controls::TextBlock{nullptr}
                        : panel.FindName(L"Message").as<controls::TextBlock>()](const winrt::param::hstring &value) {
            if (box)
            {
                box.Text(value);
                box.Select(0, 0);
            }
            else
                message.Text(value);
        };
    display(text);
    auto host = panel.FindName(L"TextEncoding").as<controls::Border>();
    // Временная копия записи удаляется сразу после возврата из ShowDocument.
    auto picker = EncodingPicker(options, true, PageName(detected), 0,
                                 [bytes = std::move(bytes), detected, display](unsigned page) {
                                     try
                                     {
                                         display(DecodeText(bytes, page ? page : detected));
                                     }
                                     catch (const std::runtime_error &)
                                     {
                                         display(Tr(L"Предпросмотр недоступен"));
                                     }
                                 });
    if (side)
    {
        picker.MaxWidth(std::numeric_limits<double>::infinity());
        picker.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
        auto title = item<controls::TextBlock>(L"TextTitle");
        title.Text(file.filename().wstring());
        ui::Automation::AutomationProperties::SetName(item<controls::TextBox>(L"PreviewText"), title.Text());
        item<controls::ScrollViewer>(L"InspectorDetails").Visibility(ui::Visibility::Collapsed);
        item<controls::Grid>(L"TextPanel").Visibility(ui::Visibility::Visible);
    }
    host.Child(picker);
    host.Visibility(ui::Visibility::Visible);
}

void Shell::Preview(bool side)
{
    int index = list.SelectedIndex();
    if (!visible || loading || reading || size_t(index) >= visible->rows.size() || popup)
        return;
    auto e = visible->rows[index];
    if (e.folder)
        return;
    if (Disk())
    {
        auto path = directory / e.name;
        if (zylFormatForPath(path.c_str()))
        {
            if (!side)
                OpenNew(path);
            return;
        }
        inlinePreview = side;
        try
        {
            bool image = PathMatchSpecW(path.c_str(), L"*.bmp;*.png;*.jpg;*.jpeg;*.gif;*.tif;*.tiff;*.ico");
            if (fs::file_size(path) > (image ? 32ull : 2ull) * 1024 * 1024)
                throw std::length_error("Preview");
            ShowDocument(path, image);
        }
        catch (...)
        {
            if (side)
                item<controls::TextBlock>(L"FileInfo").Text(Tr(L"Предпросмотр недоступен"));
            else
                Dialog(Tr(L"Предпросмотр"), Tr(L"Предпросмотр недоступен"));
        }
        inlinePreview = false;
        return;
    }
    if (!side && catalog && std::count_if(catalog->entries.begin(), catalog->entries.end(), [&](const Entry &other) {
                                return other.name == e.name;
                            }) != 1)
    {
        Dialog(Tr(L"Предпросмотр"), options.text(L"Invalid"));
        return;
    }
    if (e.encrypted && session.password.empty() && (side || !Password()))
        return;
    if (!side && zylFormatForPath(e.name.c_str()) && !CanLeave())
        return;
    previewStop = std::stop_source{};
    reading = true;
    inlinePreview = side;
    try
    {
        PreviewMember(hwnd, options, session, e, unsigned(parents.size()), [this](const fs::path &file) {
            auto tmp = Workspace(fs::temp_directory_path());
            scratch.push_back(tmp);
            fs::copy_file(file, tmp / file.filename());
            auto chain = parents;
            chain.push_back(archive);
            Open(tmp / file.filename(), {}, 0, std::move(chain));
        }, previewStop.get_token());
    }
    catch (...)
    {
        if (!previewStop.stop_requested())
        {
            if (e.encrypted)
                session.password.clear();
            if (side)
                item<controls::TextBlock>(L"FileInfo").Text(Tr(L"Предпросмотр недоступен"));
            else
                Dialog(Tr(L"Предпросмотр"), Tr(L"Не удалось открыть этот файл. Проверьте его формат и размер."));
        }
    }
    reading = false;
    inlinePreview = false;
    if (previewStop.stop_requested())
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
}

Shell::~Shell()
{
    releaseMemory.Stop();
    if (centerTimer)
    {
        centerTimer.Stop();
        RemovePropW(hwnd, L"ZylCenter");
        transfer::CenterRequest(hwnd, true);
    }
    if (updateTimer)
        updateTimer.Stop();
    worker.request_stop();
    if (worker.joinable())
        worker.join();
    opening.reset();
    archiveLocks.clear();
    ClearEdits();
    pending.clear();
    for (const auto &path : editInputs)
        scratch.push_back(path);
    for (const auto &p : scratch)
    {
        std::error_code ec;
        fs::remove_all(p, ec);
    }
}
