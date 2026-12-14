// Значки приложений и миниатюры локальных файлов из кэша оболочки Windows.
// Пока Shell читает изображение в фоне, список показывает значок типа файла.
#include "Shell.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>

namespace
{
struct Pixels
{
    UINT width{}, height{};
    std::vector<BYTE> bytes;
};

// Только строки файлов переиспользуются при прокрутке. Места создаются до показа окна.
enum class ImageKind
{
    Thumbnail,
    Executable,
    Place
};

Pixels Thumbnail(const fs::path &path, int size, ImageKind kind)
{
    if (kind != ImageKind::Place)
    {
        auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes &
             (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)))
            return {};
    }
    winrt::com_ptr<IShellItemImageFactory> shell;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(shell.put()))))
        return {};
    HBITMAP bitmap{};
    if (FAILED(shell->GetImage({size, size}, kind == ImageKind::Thumbnail ? SIIGBF_THUMBNAILONLY : SIIGBF_ICONONLY,
                               &bitmap)))
        return {};
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::com_ptr<IWICBitmap> source;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()));
    if (SUCCEEDED(hr))
        hr = factory->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapUsePremultipliedAlpha, source.put());
    DeleteObject(bitmap);
    Pixels result;
    if (FAILED(hr) || FAILED(source->GetSize(&result.width, &result.height)) || !result.width || !result.height ||
        result.width > 1024 || result.height > 1024)
        return {};
    auto stride = result.width * 4;
    result.bytes.resize(stride * result.height);
    if (FAILED(source->CopyPixels(nullptr, stride, UINT(result.bytes.size()), result.bytes.data())))
        return {};
    // Shell возвращает как RGB без альфа-канала, так и BGRA с разными правилами
    // прозрачности. WinUI ожидает цвета, уже умноженные на альфа-канал.
    bool hasAlpha = false, straight = false;
    for (size_t i = 0; i < result.bytes.size(); i += 4)
    {
        auto pixel = result.bytes.data() + i;
        const auto alpha = pixel[3];
        hasAlpha |= alpha != 0;
        if (alpha && (pixel[0] > alpha || pixel[1] > alpha || pixel[2] > alpha))
        {
            straight = true;
            break;
        }
    }
    for (size_t i = 0; i < result.bytes.size(); i += 4)
    {
        auto pixel = result.bytes.data() + i;
        if (!hasAlpha)
            pixel[3] = 255;
        else if (straight || pixel[3] == 0)
            for (int c = 0; c < 3; ++c)
                pixel[c] = BYTE((pixel[c] * pixel[3] + 127) / 255);
    }
    return result;
}

winrt::fire_and_forget LoadImage(winrt::weak_ref<controls::Image> target, Object token, fs::path path, int size,
                                 ImageKind kind)
{
    try
    {
        winrt::apartment_context uiThread;
        if (kind != ImageKind::Place)
        {
            // Не запрашиваем картинки для строк, успевших выйти из области просмотра при прокрутке.
            co_await winrt::resume_after(std::chrono::milliseconds(45));
            co_await uiThread;
            {
                auto image = target.get();
                if (!image || !image.IsLoaded() || image.Tag() != token)
                    co_return;
            }
        }
        // Ограничиваем параллельную загрузку расширений Shell для всех миниатюр окна.
        struct ImagePool : winrt::thread_pool
        {
            ImagePool()
            {
                thread_limits(2, 0);
            }
        };
        static ImagePool pool;
        co_await pool;
        auto pixels = Thumbnail(path, size, kind);
        if (pixels.bytes.empty())
            co_return;
        co_await uiThread;
        auto image = target.get();
        // Виртуализация могла отдать эту строку другому файлу за время чтения.
        if (!image || image.Tag() != token)
            co_return;
        ui::Media::Imaging::WriteableBitmap bitmap(pixels.width, pixels.height);
        memcpy(bitmap.PixelBuffer().data(), pixels.bytes.data(), pixels.bytes.size());
        bitmap.Invalidate();
        image.Source(bitmap);
    }
    catch (const winrt::hresult_error &e)
    {
        OutputDebugStringW(e.message().c_str());
    }
    catch (const std::exception &e)
    {
        OutputDebugStringA(e.what());
    }
}
} // namespace

void Shell::FileImage(const controls::Image &target, const Entry &entry, bool large)
{
    target.Tag(nullptr);
    target.Source(Icon(entry, large));
    if (!Disk() || entry.folder)
        return;
    auto ext = PathFindExtensionW(entry.name.c_str());
    bool exe = !_wcsicmp(ext, L".exe");
    if (!exe &&
        !PathMatchSpecW(ext,
                        L".jpg;.jpeg;.jpe;.bmp;.png;.gif;.tif;.tiff;.ico;.webp;.heic;.heif;.avif;.jfif;.jxl;.dng;.svg"))
        return;
    auto path = directory / entry.name;
    auto token = winrt::box_value(hstring(path.wstring()));
    target.Tag(token);
    LoadImage(winrt::make_weak(target), token, std::move(path), large ? 256 : 48,
              exe ? ImageKind::Executable : ImageKind::Thumbnail);
}

void Shell::PlaceIcon(const controls::Image &target, const fs::path &path)
{
    auto token = winrt::box_value(hstring(path.wstring()));
    target.Tag(token);
    target.Source(Icon(Entry{L"", 0, true, false}, false));
    LoadImage(winrt::make_weak(target), token, path, 32, ImageKind::Place);
}
