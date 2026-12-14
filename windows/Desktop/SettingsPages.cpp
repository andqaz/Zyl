// Страницы нативного диалога настроек используют общие контролы профиля.
// Переключение меняет только видимость: значения всех страниц читаются при нажатии OK.
#include "Desktop.h"
#include "ReleaseUpdate.h"
#include "../Updater/UpdateRequest.h"
#include <fstream>
#include <commctrl.h>

namespace {
constexpr struct Page {
    const wchar_t *label;
    int controls[7];
} pages[] = {
    {L"Appearance", {408, ID_THEME, 409, ID_LANG}},
    {L"PackTab", {402, ID_FORMAT, 403, ID_LEVEL, 404, ID_PACKJ}},
    {L"ExtractDefaults", {ID_SMART, 406, ID_UNPACKJ, 411, ID_CONFLICT_POLICY}},
    {L"ExplorerTab", {410, ID_MENU_BROWSE, ID_MENU_EXTRACT, ID_MENU_CREATE, ID_ASSOC}},
    {L"UpdatesTab", {ID_AUTO_UPDATE, ID_UPDATE_STATE, ID_UPDATE_SYMBOL, ID_UPDATE_HINT}}
};
// Стандартная подложка SysTabControl32 остаётся светлой даже для owner-draw вкладок.
// Рисуем полосу целиком, оставляя контролу хит-тест, клавиатуру и UI Automation.
LRESULT CALLBACK PaintStrip(HWND tabs, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    HWND dialog = GetParent(tabs);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(tabs, PaintStrip, id);
    if (msg == WM_ERASEBKGND) return TRUE;
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT) return DefSubclassProc(tabs, msg, wp, lp);
    PAINTSTRUCT paint{};
    HDC dc = msg == WM_PAINT ? BeginPaint(tabs, &paint) : (HDC)wp;
    RECT area{};
    GetClientRect(tabs, &area);
    int saved = SaveDC(dc);
    auto bg = GetPropW(dialog, L"ZylHC") ? GetSysColor(COLOR_WINDOW) :
              GetPropW(dialog, L"ZylDark") ? RGB(32,33,35) : RGB(249,249,249);
    SetDCBrushColor(dc, bg);
    FillRect(dc, &area, (HBRUSH)GetStockObject(DC_BRUSH));
    SelectObject(dc, (HFONT)SendMessageW(tabs, WM_GETFONT, 0, 0));
    for (int i = 0; i < TabCtrl_GetItemCount(tabs); ++i) {
        DRAWITEMSTRUCT item{};
        item.itemID = i;
        item.hwndItem = tabs;
        item.hDC = dc;
        if (TabCtrl_GetItemRect(tabs, i, &item.rcItem)) DrawSettingsTab(dialog, item);
    }
    RestoreDC(dc, saved);
    if (msg == WM_PAINT) EndPaint(tabs, &paint);
    return 0;
}

}

void SelectSettingsPage(HWND dialog)
{
    const int selected = TabCtrl_GetCurSel(GetDlgItem(dialog, ID_SETTINGS_TABS));
    for (int i = 0; i < int(std::size(pages)); ++i)
        for (auto id : pages[i].controls)
            if (id) ShowWindow(GetDlgItem(dialog, id), i == selected ? SW_SHOWNA : SW_HIDE);
}

void RefreshSettingsUpdate(HWND dialog, const Options &options)
{
    std::ifstream stream(zylupdate::InstallRoot(options.home) / L"update-state/status");
    std::string phase;
    stream >> phase;
    const std::wstring_view version = CachedVersionLabel(options.home);
    const bool available = version == L"AboutStatusAvailable";
    const bool current = version == L"AboutStatusCurrent";
    std::wstring label = options.text(available ? L"AboutStatusAvailable" :
                                      current ? L"UpdateState_current" : L"AboutStatusUnknown");
    if (phase == "checking" || phase == "downloading" || phase == "ready" || phase == "failed")
        label = options.text((L"UpdateState_" + Wide(phase)).c_str());
    const wchar_t *symbol = available ? L"↻" : phase == "failed" ? L"!" :
                            phase == "checking" ? L"…" : current ? L"✓" : L"";
    if (WindowText(GetDlgItem(dialog, ID_UPDATE_STATE)) != label)
        SetDlgItemTextW(dialog, ID_UPDATE_STATE, label.c_str());
    if (WindowText(GetDlgItem(dialog, ID_UPDATE_SYMBOL)) != symbol)
        SetDlgItemTextW(dialog, ID_UPDATE_SYMBOL, symbol);
}

void InitSettingsPages(HWND dialog, const Options &options)
{
    HWND tabs = GetDlgItem(dialog, ID_SETTINGS_TABS);
    SetWindowSubclass(tabs, PaintStrip, 1, 0);
    for (int i = 0; i < int(std::size(pages)); ++i) {
#ifdef ZYL_STORE_BUILD
        if (pages[i].controls[0] == ID_AUTO_UPDATE || pages[i].controls[1] == ID_MENU_BROWSE) continue;
#endif
        auto label = options.text(pages[i].label);
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = label.data();
        TabCtrl_InsertItem(tabs, i, &item);
    }
    HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                0, 0, 0, 0, dialog, nullptr, GetModuleHandleW(nullptr), nullptr);
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = dialog;
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    auto hint = options.text(L"WorkersHint");
    tool.lpszText = hint.data();
    for (int id : {ID_PACKJ, ID_UNPACKJ}) {
        tool.uId = reinterpret_cast<UINT_PTR>(GetDlgItem(dialog, id));
        SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    SelectSettingsPage(dialog);
}

void DrawSettingsTab(HWND dialog, const DRAWITEMSTRUCT &item)
{
    HWND tabs = item.hwndItem;
    wchar_t label[80]{};
    TCITEMW tab{};
    tab.mask = TCIF_TEXT;
    tab.pszText = label;
    tab.cchTextMax = int(std::size(label));
    if (!TabCtrl_GetItem(tabs, item.itemID, &tab)) return;
    const bool dark = GetPropW(dialog, L"ZylDark") != nullptr;
    const bool hc = GetPropW(dialog, L"ZylHC") != nullptr;
    const bool selected = TabCtrl_GetCurSel(tabs) == int(item.itemID);
    auto dc = item.hDC;
    int saved = SaveDC(dc);
    auto bounds = item.rcItem;
    SetDCBrushColor(dc, hc ? GetSysColor(COLOR_WINDOW) : dark ? RGB(32,33,35) : RGB(249,249,249));
    FillRect(dc, &bounds, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, hc ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(244,246,247) : RGB(28,30,32));
    DrawTextW(dc, label, -1, &bounds, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    if (GetFocus() == tabs && selected && !(SendMessageW(tabs, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        DrawFocusRect(dc, &bounds);
    if (selected) {
        bounds.top = bounds.bottom - MulDiv(2, GetDpiForWindow(tabs), 96);
        SetDCBrushColor(dc, hc ? GetSysColor(COLOR_HIGHLIGHT) : (COLORREF)(ULONG_PTR)GetPropW(dialog, L"ZylAccent"));
        FillRect(dc, &bounds, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    RestoreDC(dc, saved);
}
