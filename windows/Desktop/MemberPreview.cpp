// Нативный просмотр одной записи архива. Текст доступен для выделения,
// растровое изображение декодируется через Windows Imaging Component.
#include "MemberPreview.h"
#include "Process.h"
#include <algorithm>
#include <fstream>
#include <commctrl.h>
#include <wincodec.h>
#include <winrt/base.h>
#pragma comment(lib, "windowscodecs.lib")

namespace {
struct Preview {
    const Options &options;
    std::wstring title, text;
    std::vector<BYTE> pixels;
    UINT width{}, height{};
};

std::wstring DecodeText(const std::string &bytes, const Options &o)
{
    const auto invalid = [&] { return std::runtime_error(Utf8(o.text(L"PreviewUnavailable"))); };
    std::wstring text;
    if (bytes.starts_with("\xff\xfe") || bytes.starts_with("\xfe\xff")) {
        if (bytes.size() % 2) throw invalid();
        const bool little = BYTE(bytes[0]) == 0xff;
        for (size_t i = 2; i < bytes.size(); i += 2)
            text.push_back(wchar_t(BYTE(bytes[i + !little]) | (BYTE(bytes[i + little]) << 8)));
    } else {
        auto input = std::string_view(bytes);
        if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
        if (input.empty()) return {};
        auto convert = [&](UINT page) {
            const int size = int(input.size());
            text.resize(size);
            const int count = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, input.data(), size, text.data(), size);
            text.resize(count);
            return count > 0;
        };
        if (!convert(CP_UTF8) && !convert(1251)) throw invalid();
    }
    // Стандартный многострочный Edit ожидает CRLF. Двоичные данные
    // нельзя молча обрезать по нулевому байту.
    std::wstring result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        if (c == L'\r' || c == L'\n') {
            if (c == L'\r' && i + 1 < text.size() && text[i+1] == L'\n') ++i;
            result += L"\r\n";
        } else {
            if (c < 32 && c != L'\t' && c != L'\f') throw invalid();
            result.push_back(c);
        }
    }
    return result;
}

// Некоторые ICO содержат PNG даже для миниатюр 16×16, которые штатный
// декодер ICO отвергает. Для такого кадра ограничиваем поток границами PNG.
winrt::com_ptr<IWICStream> IconPng(IWICImagingFactory *factory, const fs::path &file)
{
    if (_wcsicmp(file.extension().c_str(), L".ico")) return {};
    std::ifstream input(file, std::ios::binary);
    char header[22], signature[8];
    if (!input.read(header, sizeof(header)) || memcmp(header, "\0\0\1\0", 4) ||
        (!header[4] && !header[5])) return {};
    uint32_t length, offset;
    memcpy(&length, header+14, 4);
    memcpy(&offset, header+18, 4);
    if (offset < sizeof(header) || length < sizeof(signature) ||
        uint64_t(offset) + length > fs::file_size(file)) return {};
    if (!input.seekg(offset).read(signature, sizeof(signature)) ||
        memcmp(signature, "\x89PNG\r\n\x1a\n", sizeof(signature))) return {};
    winrt::com_ptr<IWICStream> source, region;
    winrt::check_hresult(factory->CreateStream(source.put()));
    winrt::check_hresult(source->InitializeFromFilename(file.c_str(), GENERIC_READ));
    winrt::check_hresult(factory->CreateStream(region.put()));
    ULARGE_INTEGER start{}, size{};
    start.QuadPart = offset;
    size.QuadPart = length;
    winrt::check_hresult(region->InitializeFromIStreamRegion(source.get(), start, size));
    return region;
}

void DecodeImage(Preview &p, const fs::path &file)
{
    constexpr UINT maxSide = 16384;
    constexpr uint64_t maxPixels = 16ull << 20;
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(factory.put())));
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    auto png = IconPng(factory.get(), file);
    if (png)
        winrt::check_hresult(factory->CreateDecoderFromStream(png.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()));
    else
        winrt::check_hresult(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                             WICDecodeMetadataCacheOnDemand, decoder.put()));
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::check_hresult(decoder->GetFrame(0, frame.put()));
    winrt::check_hresult(frame->GetSize(&p.width, &p.height));
    if (!p.width || !p.height || p.width > maxSide || p.height > maxSide ||
        uint64_t(p.width) * p.height > maxPixels)
        throw std::runtime_error(Utf8(p.options.text(L"PreviewPixels")));

    winrt::com_ptr<IWICBitmapSource> source;
    winrt::check_hresult(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.get(), source.put()));
    p.pixels.resize(size_t(p.width) * p.height * 4);
    winrt::check_hresult(source->CopyPixels(nullptr, p.width * 4, UINT(p.pixels.size()), p.pixels.data()));
    // Предварительно умноженные каналы накладываются на фон один раз.
    const auto bg = IsDark(p.options) ? 33 : 249;
    for (size_t i = 0; i < p.pixels.size(); i += 4) {
        const int extra = (255 - p.pixels[i+3]) * bg / 255;
        for (int k = 0; k < 3; ++k) p.pixels[i+k] = BYTE(p.pixels[i+k] + extra);
    }
    p.title += L"   " + std::to_wstring(p.width) + L" × " + std::to_wstring(p.height);
}

void PaintImage(HWND w, const Preview &p, const DRAWITEMSTRUCT &d)
{
    auto dc = d.hDC;
    const auto color = GetPropW(w, L"ZylHC") ? GetSysColor(COLOR_WINDOW) :
                       GetPropW(w, L"ZylDark") ? RGB(32,33,35) : RGB(249,249,249);
    const auto saved = SaveDC(dc);
    SetDCBrushColor(dc, color);
    FillRect(dc, &d.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
    if (!p.pixels.empty()) {
        const int cx = d.rcItem.right, cy = d.rcItem.bottom;
        const double scale = std::min({1.0, double(cx)/p.width, double(cy)/p.height});
        int width = std::max(1, int(p.width * scale)), height = std::max(1, int(p.height * scale));
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), LONG(p.width), -LONG(p.height), 1, 32, BI_RGB};
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchDIBits(dc, (cx-width)/2, (cy-height)/2, width, height, 0, 0, p.width, p.height,
                      p.pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    }
    RestoreDC(dc, saved);
}

// Ввод направлен стандартному Edit или Static. Остальные клавиши, в том
// числе выделение, прокрутку и копирование, обрабатывает сам контрол.
LRESULT CALLBACK PreviewKeys(HWND control, UINT msg, WPARAM key, LPARAM data, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_KEYDOWN && (key == VK_SPACE || key == VK_ESCAPE)) {
        if (!(data & (1L << 30))) PostMessageW(GetParent(control), WM_CLOSE, 0, 0);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(control, PreviewKeys, id);
    return DefSubclassProc(control, msg, key, data);
}

INT_PTR CALLBACK PreviewProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    auto p = reinterpret_cast<Preview *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        p = reinterpret_cast<Preview *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        SetWindowTextW(w, p->title.c_str());
        ShowWindow(GetDlgItem(w, p->pixels.empty() ? ID_PREVIEW_IMAGE : ID_PREVIEW_TEXT), SW_HIDE);
        ApplyTheme(w, p->options);
        HWND content = GetDlgItem(w, p->pixels.empty() ? ID_PREVIEW_TEXT : ID_PREVIEW_IMAGE);
        SetWindowSubclass(content, PreviewKeys, 1, 0);
        SetFocus(content);
        if (p->pixels.empty()) {
            auto edit = GetDlgItem(w, ID_PREVIEW_TEXT);
            SetWindowTextW(edit, p->text.c_str());
            SendMessageW(edit, EM_SETSEL, 0, 0);
        }
        return FALSE;
    }
    if (!p) return FALSE;
    if (msg == WM_SIZE && wp != SIZE_MINIMIZED) {
        const int pad = MulDiv(10, GetDpiForWindow(w), 96);
        MoveWindow(GetDlgItem(w, p->pixels.empty() ? ID_PREVIEW_TEXT : ID_PREVIEW_IMAGE),
                   pad, pad, std::max(1, LOWORD(lp)-2*pad), std::max(1, HIWORD(lp)-2*pad), TRUE);
        return TRUE;
    }
    if (msg == WM_DRAWITEM && wp == ID_PREVIEW_IMAGE) {
        PaintImage(w, *p, *reinterpret_cast<DRAWITEMSTRUCT *>(lp));
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDOK))) {
        EndDialog(w, 0);
        return TRUE;
    }
    return Palette(w, msg, wp, lp);
}
}

void ShowFilePreview(HWND owner, const Options &o, const fs::path &file, bool image)
{
    Preview preview{o, file.filename().wstring()};
    if (image) {
        try {
            DecodeImage(preview, file);
        } catch (const winrt::hresult_error &) {
            throw std::runtime_error(Utf8(o.text(L"PreviewUnavailable")));
        }
    } else {
        preview.text = DecodeText(ReadBytes(file), o);
    }
    preview.title += L" — Zyl";
    if (DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_PREVIEW_DIALOG), owner, PreviewProc, (LPARAM)&preview) == -1)
        throw std::system_error(GetLastError(), std::system_category());
}
