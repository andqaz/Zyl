// Отображает сведения о Zyl в нативном диалоге. Использует общий профиль оформления,
// системный контрол ссылки и значок из ресурсов приложения.
#include "../Progress/ButtonSize.h"
#include "../Progress/resource.h"
#include "ReleaseUpdate.h"
#include "../Updater/UpdateRequest.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <winrt/base.h>

namespace
{

// Адрес одинаков для всех локализаций и для активации ссылки с клавиатуры.
constexpr wchar_t github[] = L"https://github.com/andqaz/Zyl";

// Открывает описание на языке интерфейса, даже когда язык Windows отличается.
const wchar_t *ProjectPage(const Options &options)
{
    if (options.language == "kk")
        return L"https://andqaz.github.io/Zyl/kk.html";
    if (options.language == "en")
        return L"https://andqaz.github.io/Zyl/en.html";
    return L"https://andqaz.github.io/Zyl/";
}

// Окно читает локальный результат агента и соблюдает суточный интервал сетевых проверок.
void RefreshVersion(HWND dialog, const Options &options)
{
    auto caption = options.text(L"AboutVersion") + L" " + ZylVersion;
#ifdef ZYL_STORE_BUILD
    caption += L" (Microsoft Store)";
#else
    caption += L" (" + options.text(CachedVersionLabel(options.home)) + L")";
#endif
    if (WindowText(GetDlgItem(dialog, ID_ABOUT_VERSION)) != caption)
        SetDlgItemTextW(dialog, ID_ABOUT_VERSION, caption.c_str());
}

void LayoutAbout(HWND dialog)
{
    // Размер заголовка пересчитывается для монитора, на котором сейчас открыт диалог.
    auto dpi = GetDpiForWindow(dialog);
    // За основу берём шрифт диалога, чтобы сохранить системную гарнитуру и набор символов.
    LOGFONTW font{};
    if (GetObjectW((HFONT)SendMessageW(dialog, WM_GETFONT, 0, 0), sizeof(font), &font))
    {
        font.lfHeight = -MulDiv(23, dpi, 72);
        font.lfWeight = FW_BOLD;
        // Диалог владеет созданным шрифтом вплоть до следующего изменения DPI или закрытия.
        if (auto title = CreateFontIndirectW(&font))
        {
            SendDlgItemMessageW(dialog, ID_ABOUT_NAME, WM_SETFONT, (WPARAM)title, TRUE);
            DeleteObject(RemovePropW(dialog, L"ZylAboutFont"));
            SetPropW(dialog, L"ZylAboutFont", title);
        }
    }
    // SysLink сам измеряет подпись с учётом текущего шрифта.
    HWND link = GetDlgItem(dialog, ID_ABOUT_GITHUB);
    // bounds хранит положение ссылки, client задаёт ширину, относительно которой её центрируем.
    RECT bounds{}, client{};
    GetWindowRect(link, &bounds);
    MapWindowPoints(nullptr, dialog, (POINT *)&bounds, 2);
    GetClientRect(dialog, &client);
    // Размер текста сообщает сам контрол после применения темы.
    SIZE ideal{};
    SendMessageW(link, LM_GETIDEALSIZE, client.right, (LPARAM)&ideal);
    if (ideal.cx > 0)
        MoveWindow(link, (client.right - ideal.cx) / 2, bounds.top, ideal.cx, ideal.cy, TRUE);
}

INT_PTR CALLBACK AboutProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // DWLP_USER хранит заимствованный профиль до окончания модального вызова.
    auto options = (const Options *)GetWindowLongPtrW(w, DWLP_USER);
    if (msg == WM_INITDIALOG)
    {
        options = (const Options *)lp;
        SetWindowLongPtrW(w, DWLP_USER, lp);
        SetWindowTextW(w, options->text(L"About").c_str());
        SetDlgItemTextW(w, ID_ABOUT_INFO, options->text(L"AboutInfo").c_str());
        RefreshVersion(w, *options);
        if (zylupdate::Managed(options->home)) SetTimer(w, 1, 2000, nullptr);
        SetDlgItemTextW(w, ID_ABOUT_LICENSE, options->text(L"AboutLicense").c_str());
        ApplyTheme(w, *options);
        // Адрес помещаем и в разметку SysLink: так он доступен средствам автоматизации интерфейса.
        const auto links = std::wstring(L"<a href=\"") + ProjectPage(*options) + L"\">" +
                           options->text(L"ProjectWebsite") + L"</a>  ·  <a href=\"" + github + L"\">GitHub</a>";
        SetDlgItemTextW(w, ID_ABOUT_GITHUB, links.c_str());
        // Оба пункта SysLink используют палитру родительского диалога.
        LITEM link{};
        link.mask = LIF_ITEMINDEX | LIF_STATE;
        link.state = link.stateMask = LIS_DEFAULTCOLORS;
        for (link.iLink = 0; link.iLink < 2; ++link.iLink)
            SendDlgItemMessageW(w, ID_ABOUT_GITHUB, LM_SETITEM, 0, (LPARAM)&link);
        LayoutAbout(w);
        LayoutDialogButtons(w, {IDOK}, ButtonAlign::Center);
        SetFocus(GetDlgItem(w, IDOK));
        return FALSE;
    }
    if (!options)
        return FALSE;
    if (msg == WM_CTLCOLORSTATIC && (HWND)lp == GetDlgItem(w, ID_ABOUT_GITHUB) && !GetPropW(w, L"ZylHC"))
    {
        // Кисть принадлежит общей палитре окна и возвращается системе для заливки фона.
        auto brush = Palette(w, msg, wp, lp);
        // Базовый цвет ссылки следует системному акценту пользователя.
        COLORREF accent = (COLORREF)(ULONG_PTR)GetPropW(w, L"ZylAccent");
        // Коррекция яркости сохраняет оттенок акцента на светлом и тёмном фоне.
        auto tint = [dark = IsDark(*options)](int channel) { return dark ? (255 + channel) / 2 : channel * 3 / 4; };
        SetTextColor((HDC)wp, RGB(tint(GetRValue(accent)), tint(GetGValue(accent)), tint(GetBValue(accent))));
        return brush;
    }
    if (msg == WM_DRAWITEM && wp == ID_ABOUT_ICON)
    {
        // Контекст рисования действителен только во время обработки WM_DRAWITEM.
        auto &item = *(DRAWITEMSTRUCT *)lp;
        // Координаты заданы относительно области контрола.
        auto rect = item.rcItem;
        // Высота отведённой области задаёт сторону квадратного значка.
        auto side = rect.bottom - rect.top;
        // LR_SHARED оставляет владение значком у системы.
        auto icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_APPICON), IMAGE_ICON, side, side,
                                      LR_SHARED);
        DrawIconEx(item.hDC, (rect.right - side) / 2, rect.top, icon, side, side, 0, nullptr, DI_NORMAL);
        return TRUE;
    }
    if (msg == WM_NOTIFY)
    {
        // SysLink сообщает о щелчке и нажатии Enter через один канал уведомлений.
        auto &header = *(NMHDR *)lp;
        if (header.idFrom == ID_ABOUT_GITHUB && (header.code == NM_CLICK || header.code == NM_RETURN))
        {
            // Порядок ссылок соответствует разметке, адреса принадлежат приложению.
            const auto url = ((NMLINK *)lp)->item.iLink == 0 ? ProjectPage(*options) : github;
            if ((INT_PTR)ShellExecuteW(w, L"open", url, nullptr, nullptr, SW_SHOWNORMAL) <= 32)
                MessageBoxW(w, url, options->text(L"Error").c_str(), MB_ICONERROR);
            return TRUE;
        }
    }
    if (msg == WM_TIMER && wp == 1) {
        RefreshVersion(w, *options);
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)))
    {
        EndDialog(w, IDOK);
        return TRUE;
    }
    if (msg == WM_SETTINGCHANGE || msg == WM_DWMCOLORIZATIONCOLORCHANGED)
        ApplyTheme(w, *options);
    if (msg == WM_DPICHANGED)
        PostMessageW(w, WM_APP, 0, 0);
    if (msg == WM_APP)
        LayoutAbout(w);
    if (msg == WM_NCDESTROY)
        DeleteObject(RemovePropW(w, L"ZylAboutFont"));
    return Palette(w, msg, wp, lp);
}
} // namespace

void ShowAbout(HWND owner, const Options &options)
{
    if (DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_ABOUT_DIALOG), owner, AboutProc, (LPARAM)&options) == -1)
        winrt::throw_last_error();
}
