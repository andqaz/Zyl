// Настройки Проводника сохраняются в том же профиле, который читает окно прогресса.
#include "Desktop.h"
#include <dwmapi.h>
#include <fstream>
#include <winrt/Windows.Data.Json.h>
#include <shellapi.h>
#include <winrt/base.h>

static void Write(const fs::path &target, const std::string &data)
{
    // Уникальное имя отделяет параллельные попытки записи настроек.
    GUID guid;
    winrt::check_hresult(CoCreateGuid(&guid));
    // GUID переводится в строку для временного пути.
    wchar_t name[40];
    StringFromGUID2(guid, name, 40);
    // Новая конфигурация создаётся рядом с целевой для замены на одном томе.
    auto tmp = target.parent_path() / name;
    fs::create_directories(target.parent_path());
    try
    {
        // Файл закрывается до публикации настроек.
        std::ofstream out;
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.open(tmp, std::ios::binary);
        out << data;
        out.close();
        winrt::check_bool(MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING));
    }
    catch (...)
    {
        fs::remove(tmp);
        throw;
    }
}

// Мастер меняет только три параметра меню, сохраняя язык и профиль сжатия.
void SetSetupMenu(Options &o, bool enabled, bool save)
{
    o.browseMenu = o.extractMenu = o.createMenu = enabled;
    ApplyExplorerMenu(o);
    if (!save) return;
    using namespace winrt::Windows::Data::Json;
    JsonObject settings;
    std::ifstream file(o.profile / L"preferences.json", std::ios::binary);
    if (file) {
        std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        file.close();
        settings = JsonObject::Parse(Wide(bytes));
    }
    for (auto key : {L"BrowseMenu", L"CreateMenu", L"ExtractMenu"})
        settings.SetNamedValue(key, JsonValue::CreateBooleanValue(enabled));
    Write(o.profile / L"preferences.json", Utf8(settings.Stringify().c_str()));
}

static INT_PTR CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto *o = reinterpret_cast<Options *>(GetWindowLongPtrW(w, DWLP_USER));
    try
    {
        if (msg == WM_INITDIALOG)
        {
            o = reinterpret_cast<Options *>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            SetWindowTextW(w, o->text(L"Settings").c_str());
            for (auto [id, key] : {std::pair{401, L"PackDefaults"},
                                   {402, L"Format"},
                                   {403, L"Level"},
                                   {404, L"Workers"},
                                   {405, L"ExtractDefaults"},
                                   {411, L"FileConflict"},
                                   {406, L"Workers"},
                                   {407, L"Appearance"},
                                   {408, L"Theme"},
                                   {410, L"ExplorerMenu"},
                                   {ID_MENU_BROWSE, L"BrowseVerb"},
                                   {ID_MENU_EXTRACT, L"ExtractVerb"},
                                   {ID_MENU_CREATE, L"CreateVerb"},
                                   {409, L"Language"},
                                   {ID_SMART, L"SmartRoot"},
                                   {ID_ASSOC, L"Defaults"},
                                   {IDCANCEL, L"Cancel"}})
                SetDlgItemTextW(w, id, o->text(key).c_str());
            // Один путь заполнения поддерживает соответствие сохранённых индексов вариантам интерфейса.
            auto items = [&](int id, const std::vector<std::wstring> &names, int sel) {
                for (auto &n : names)
                    SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, (LPARAM)n.c_str());
                SendDlgItemMessageW(w, id, CB_SETCURSEL, sel, 0);
            };
            CheckDlgButton(w, ID_MENU_BROWSE, o->browseMenu);
            CheckDlgButton(w, ID_MENU_EXTRACT, o->extractMenu);
            CheckDlgButton(w, ID_MENU_CREATE, o->createMenu);
            items(ID_FORMAT, {L"ZIP", L"7z"}, o->format);
            items(ID_LEVEL, {o->text(L"Fast"), o->text(L"Normal"), o->text(L"Maximum")}, o->level);
            // Нулевой индекс зарезервирован для автоматического выбора.
            std::vector<std::wstring> threads{o->text(L"Auto")};
            // Положительные значения представляют явный лимит работников.
            for (int i = 1; i <= 8; i++)
                threads.push_back(std::to_wstring(i));
            items(ID_CONFLICT_POLICY,
                  {o->text(L"ConflictAsk"), o->text(L"ConflictReplace"), o->text(L"ConflictSkip"),
                   o->text(L"ConflictBoth")},
                  static_cast<int>(o->conflict));
            items(ID_PACKJ, threads, o->packThreads);
            items(ID_UNPACKJ, threads, o->extractThreads);
            CheckDlgButton(w, ID_SMART, o->smart ? BST_CHECKED : BST_UNCHECKED);
            items(ID_LANG, {L"Русский", L"Қазақша", L"English"}, o->language == "ru" ? 0 : o->language == "kk" ? 1 : 2);
            items(ID_THEME, {o->text(L"SystemTheme"), o->text(L"Light"), o->text(L"Dark")}, o->theme);
            // За основу заголовков берём текущий системный шрифт диалога.
            auto font = (HFONT)SendMessageW(w, WM_GETFONT, 0, 0);
            // Меняется начертание, сохраняя семейство и исходные метрики.
            LOGFONTW lf{};
            if (GetObjectW(font, sizeof(lf), &lf))
            {
                lf.lfWeight = FW_SEMIBOLD;
                // Шрифт заголовка должен жить всё время использования контролами.
                if (auto heading = CreateFontIndirectW(&lf))
                {
                    SetPropW(w, L"ZylHeading", heading);
                    for (int id : {401, 405, 407, 410})
                        SendDlgItemMessageW(w, id, WM_SETFONT, (WPARAM)heading, TRUE);
                }
            }
            ApplyTheme(w, *o);
            return TRUE;
        }
        if (msg == WM_NCDESTROY)
        {
            DeleteObject(RemovePropW(w, L"ZylHeading"));
            return FALSE;
        }
        if (o && (msg == WM_SETTINGCHANGE || msg == WM_DWMCOLORIZATIONCOLORCHANGED ||
                  (msg == WM_COMMAND && LOWORD(wp) == ID_THEME && HIWORD(wp) == CBN_SELCHANGE)))
        {
            // Предпросмотр темы работает со снимком до подтверждения настроек.
            auto preview = *o;
            preview.theme = (int)SendDlgItemMessageW(w, ID_THEME, CB_GETCURSEL, 0, 0);
            ApplyTheme(w, preview);
            return TRUE;
        }
        // Общий обработчик возвращает кисть для текущего контрола.
        if (auto color = Palette(w, msg, wp, lp))
            return color;
        if (msg == WM_COMMAND)
        {
            // Идентификатор отличает действие пользователя от уведомления другого элемента.
            auto id = LOWORD(wp);
            if (id == ID_ASSOC)
            {
                ShellExecuteW(w, L"open", L"ms-settings:defaultapps?registeredAppUser=Zyl", nullptr, nullptr, SW_SHOW);
                return TRUE;
            }
            if (id == IDOK)
            {
                // Сохранение читает фактически выбранный индекс списка.
                auto n = [&](int control) {
                    return std::to_string(SendDlgItemMessageW(w, control, CB_GETCURSEL, 0, 0));
                };
                // Снимок прежних настроек нужен при ошибке применения изменений.
                auto previous = *o;
                // Кандидат собирается из всех контролов до записи на диск.
                auto updated = *o;
                updated.browseMenu = IsDlgButtonChecked(w, ID_MENU_BROWSE) == BST_CHECKED;
                updated.extractMenu = IsDlgButtonChecked(w, ID_MENU_EXTRACT) == BST_CHECKED;
                updated.createMenu = IsDlgButtonChecked(w, ID_MENU_CREATE) == BST_CHECKED;
                // Регистрация требуется только при изменении состава команд.
                bool changeMenu = updated.extractMenu != o->extractMenu || updated.browseMenu != o->browseMenu ||
                                  updated.createMenu != o->createMenu;
                if (changeMenu)
                    ApplyExplorerMenu(updated);
                try
                {
                    Write(o->profile / L"preferences.json",
                          "{\"Theme\":" + n(ID_THEME) + ",\"Format\":" + n(ID_FORMAT) + ",\"Level\":" + n(ID_LEVEL) +
                              ",\"FileConflict\":" + n(ID_CONFLICT_POLICY) + ",\"PackThreads\":" + n(ID_PACKJ) +
                              ",\"ExtractThreads\":" + n(ID_UNPACKJ) +
                              ",\"BrowseMenu\":" + (updated.browseMenu ? "true" : "false") +
                              ",\"ExtractMenu\":" + (updated.extractMenu ? "true" : "false") +
                              ",\"CreateMenu\":" + (updated.createMenu ? "true" : "false") +
                              ",\"SmartRoot\":" + (IsDlgButtonChecked(w, ID_SMART) ? "true" : "false") + "}");
                }
                catch (...)
                {
                    if (changeMenu)
                        ApplyExplorerMenu(previous);
                    throw;
                }
                // Порядок кодов совпадает с порядком видимых названий языков.
                const char *languages[] = {"ru", "kk", "en"};
                Write(o->profile / L"language", languages[SendDlgItemMessageW(w, ID_LANG, CB_GETCURSEL, 0, 0)]);
                *o = LoadOptions();
            }
            if (id == IDOK || id == IDCANCEL)
            {
                EndDialog(w, id);
                return TRUE;
            }
        }
    }
    catch (const winrt::hresult_error &e)
    {
        MessageBoxW(w, e.message().c_str(), L"Zyl", MB_ICONERROR);
    }
    catch (const std::exception &e)
    {
        MessageBoxW(w, Wide(e.what()).c_str(), L"Zyl", MB_ICONERROR);
    }
    return FALSE;
}

void Settings(HWND owner, Options &o)
{
    DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_SETTINGS), owner, Proc, (LPARAM)&o);
}
