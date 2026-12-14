// Системные диалоги выбора файла и папки, запуск прогресса и создание архива с паролем.
#include "../Progress/ButtonSize.h"
#include "../Updater/UpdateRequest.h"
#include "../../shared/formats.h"
#include "Desktop.h"
#include "ArchiveDrop.h"
#include "ArchiveTools.h"
#include "../Progress/PasswordVisibility.h"
#include "../Progress/RedirectChild.h"
#include <winrt/base.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <uxtheme.h>

std::wstring WindowText(HWND w)
{
    // Временное представление хранится до завершения текущего вызова.
    std::wstring s(GetWindowTextLengthW(w) + 1, L'\0');
    s.resize(GetWindowTextW(w, s.data(), static_cast<int>(s.size())));
    return s;
}

fs::path Pick(HWND w, bool folder, bool archives)
{
    // Системный диалог возвращает объекты пространства имён оболочки.
    winrt::com_ptr<IFileOpenDialog> picker;
    winrt::check_hresult(
        CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.put())));
    // К действующим опциям добавляется режим выбора файла или папки.
    DWORD flags;
    winrt::check_hresult(picker->GetOptions(&flags));
    picker->SetOptions(flags | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0));
    // Обе поддерживаемые маски входят в один фильтр диалога.
    std::wstring patterns;
    for (const auto &type : zylFormats) {
        if (!patterns.empty()) patterns += L";";
        patterns += L"*." + std::wstring(type.ext);
    }
    patterns += L";*.zip.001;*.7z.001";
    COMDLG_FILTERSPEC spec[] = {{L"Zyl", patterns.c_str()}, {L"*.*", L"*.*"}};
    if (archives)
        picker->SetFileTypes(2, spec);
    // Отмена пользователем обрабатывается отдельно от отказа COM.
    auto hr = picker->Show(w);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(hr);
    // Файловый путь запрашивается у выбранного Shell-объекта.
    winrt::com_ptr<IShellItem> item;
    winrt::check_hresult(picker->GetResult(item.put()));
    // Строка принадлежит вызывающей стороне до CoTaskMemFree.
    PWSTR raw;
    winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    // Копия пути сохраняется после освобождения памяти COM.
    fs::path result = raw;
    CoTaskMemFree(raw);
    return result;
}

void StartProgress(HWND, const Options &o, const wchar_t *mode, const fs::path &source, const fs::path &output,
                   const std::wstring &password)
{
    // Операция запускается в отдельном нативном процессе прогресса.
    auto exe = zylupdate::InstallRoot(o.home) / L"Zyl.Progress.exe";
    // Пути должны сохраниться при разборе аргументов Windows.
    auto quoted = [](const fs::path &p) {
        // Временное представление хранится до завершения текущего вызова.
        auto s = p.wstring();
        if (s.ends_with(L"\\"))
            s += L"\\";
        return L"\"" + s + L"\"";
    };
    // Строка, которую CreateProcessW имеет право изменять.
    std::wstring command = quoted(exe) + L" " + mode + L" " + quoted(source);
    if (!output.empty())
        command += L" " + quoted(output);
    // Перенаправление стандартных потоков задаётся до запуска дочернего процесса.
    STARTUPINFOW si{sizeof(si)};
    // После успешного запуска вызывающий код получает два отдельных дескриптора: процесса и первичного потока.
    PROCESS_INFORMATION pi{};
    // Отдельный канал передаёт секрет, служебный вывод можно отбросить.
    Handle rd, wr, sink;
    if (!password.empty())
    {
        command += L" --password";
        // Признак наследования определяет, какой конец канала может получить дочерний процесс.
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        winrt::check_bool(CreatePipe(&rd.value, &wr.value, &sa, 0));
        winrt::check_bool(SetHandleInformation(wr.value, HANDLE_FLAG_INHERIT, 0));
        sink.value =
            CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = rd.value;
        si.hStdError = si.hStdOutput = sink.value;
    }
    if (password.empty())
        winrt::check_bool(
            CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, o.home.c_str(), &si, &pi));
    else
        winrt::check_bool(StartRedirected(exe.c_str(), command.data(), 0, o.home.c_str(), si, pi));
    // RAII освобождает оба дескриптора запуска.
    Handle child(pi.hProcess), thread(pi.hThread);
    rd.reset();
    if (!password.empty())
    {
        // Кодировщик получает пароль через UTF-8 stdin.
        auto bytes = Utf8(password) + "\n";
        // Выходное поле числа байтов для WriteFile.
        DWORD n;
        winrt::check_bool(WriteFile(wr.value, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr));
        SecureZeroMemory(bytes.data(), bytes.size());
    }
}
struct CreateState
{
    // Локализация и параметры разделяются с окном-владельцем.
    const Options &o;
    // Выбранный объект станет исходником создаваемого архива.
    const std::vector<std::wstring> &paths;
    std::shared_ptr<Operation> operation;
};

// Высота ComboBox зависит от DPI и системного шрифта. Рамку пароля
// привязываем к фактическому полю, а строку ввода центрируем внутри рамки.
static void AlignPasswordField(HWND dialog)
{
    HWND combo = GetDlgItem(dialog, ID_FORMAT);
    RECT format{}, frame{};
    GetWindowRect(combo, &format);
    GetWindowRect(GetDlgItem(dialog, ID_PASSWORD_FRAME), &frame);
    MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT *>(&format), 2);
    MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT *>(&frame), 2);
    const int height = format.bottom - format.top;
    const int width = format.right - format.left;
    MoveWindow(GetDlgItem(dialog, ID_PASSWORD_FRAME), format.left, frame.top, width, height, TRUE);
    passwordVisibility::Layout(dialog, {format.left, frame.top, format.right, frame.top + height});
}

static void UpdateFormatControls(HWND dialog)
{
    auto row = SendDlgItemMessageW(dialog, ID_FORMAT, CB_GETCURSEL, 0, 0);
    auto index = SendDlgItemMessageW(dialog, ID_FORMAT, CB_GETITEMDATA, row, 0);
    if (index < 0 || size_t(index) >= ZYL_FORMAT_COUNT) return;
    std::wstring_view ext = zylFormats[index].ext;
    InvalidateRect(GetDlgItem(dialog, ID_FORMAT_ICON), nullptr, TRUE);
    const bool zipOr7z = ext == L"zip" || ext == L"7z";
    for (int id : {ID_VOLUME, ID_VOLUME_LABEL, ID_REVEAL, ID_SECRET})
        EnableWindow(GetDlgItem(dialog, id), zipOr7z);
    if (!zipOr7z) {
        SendDlgItemMessageW(dialog, ID_VOLUME, CB_SETCURSEL, 0, 0);
        SetDlgItemTextW(dialog, ID_SECRET, L"");
    }
    EnableWindow(GetDlgItem(dialog, ID_LEVEL), ext != L"tar" && ext != L"iso" && ext != L"dmg");
}

static INT_PTR CALLBACK CreateProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    // Диалог заимствует состояние у вызывающего кода на время обработки сообщений.
    auto *s = reinterpret_cast<CreateState *>(GetWindowLongPtrW(w, DWLP_USER));
    try
    {
        if (msg == WM_INITDIALOG)
        {
            s = reinterpret_cast<CreateState *>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            // Локализация и параметры разделяются с окном-владельцем.
            auto &o = s->o;
            SetWindowTextW(w, o.text(L"NewArchive").c_str());
            for (auto [id, key] : {std::pair{ID_PATH, L"SaveArchiveHint"},
                                   {402, L"Format"},
                                   {403, L"OptionalPassword"},
                                   {404, L"Level"},
                                   {ID_VOLUME_LABEL, L"VolumeSize"},
                                   {IDOK, L"ToolSave"},
                                   {IDCANCEL, L"Cancel"}})
                SetDlgItemTextW(w, id, o.text(key).c_str());
            for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
                const auto &type = zylFormats[i];
                if (!wcscmp(type.role,L"alias") || !wcscmp(type.role,L"view")) continue;
                auto row = SendDlgItemMessageW(w, ID_FORMAT, CB_ADDSTRING, 0, (LPARAM)type.ext);
                SendDlgItemMessageW(w, ID_FORMAT, CB_SETITEMDATA, row, i);
                if (&type == zylDefaultFormat(o.format)) SendDlgItemMessageW(w,ID_FORMAT,CB_SETCURSEL,row,0);
            }
            for (auto key : {L"Fast", L"Normal", L"Maximum"})
                SendDlgItemMessageW(w, ID_LEVEL, CB_ADDSTRING, 0, (LPARAM)o.text(key).c_str());
            SendDlgItemMessageW(w, ID_LEVEL, CB_SETCURSEL, o.level, 0);
            for (unsigned size : {0, 1, 10, 50, 100, 500, 700, 1024, 2048, 4095}) {
                auto label = size ? std::to_wstring(size) + L" " + o.text(L"VolumeUnit") : o.text(L"NoSplit");
                auto row = SendDlgItemMessageW(w, ID_VOLUME, CB_ADDSTRING, 0, (LPARAM)label.c_str());
                SendDlgItemMessageW(w, ID_VOLUME, CB_SETITEMDATA, row, size);
            }
            SendDlgItemMessageW(w, ID_VOLUME, CB_SETCURSEL, 0, 0);
            passwordVisibility::Set(w, s->o, false);
            UpdateFormatControls(w);
            ApplyTheme(w, o);
            LayoutDialogButtons(w, {IDOK, IDCANCEL});
            AlignPasswordField(w);

            return TRUE;
        }
        if (msg == WM_DPICHANGED) PostMessageW(w, WM_APP, 0, 0);
        if (msg == WM_APP) {
            ThemeCombo(GetDlgItem(w, ID_FORMAT));
            ThemeCombo(GetDlgItem(w, ID_LEVEL));
            ThemeCombo(GetDlgItem(w, ID_VOLUME));
            AlignPasswordField(w);
            return TRUE;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == ID_REVEAL && HIWORD(wp) == BN_CLICKED) {
            passwordVisibility::Set(w, s->o, SendDlgItemMessageW(w, ID_SECRET, EM_GETPASSWORDCHAR, 0, 0) != 0);
            return TRUE;
        }
        if (msg == WM_DRAWITEM && wp == ID_REVEAL) {
            bool dark = GetPropW(w, L"ZylDark") && !GetPropW(w, L"ZylHC");
            passwordVisibility::Draw(w, *reinterpret_cast<DRAWITEMSTRUCT *>(lp),
                dark ? RGB(47,47,47) : GetSysColor(COLOR_WINDOW),
                dark ? RGB(240,240,240) : GetSysColor(COLOR_WINDOWTEXT));
            return TRUE;
        }
        if (msg == WM_DRAWITEM && wp == ID_FORMAT_ICON) {
            const auto &item = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            auto bg = GetPropW(w,L"ZylHC") ? GetSysColor(COLOR_BTNFACE) :
                      GetPropW(w,L"ZylDark") ? RGB(32,33,35) : RGB(249,249,249);
            auto previous = SetDCBrushColor(item.hDC, bg);
            FillRect(item.hDC, &item.rcItem, (HBRUSH)GetStockObject(DC_BRUSH));
            SetDCBrushColor(item.hDC, previous);
            auto row = SendDlgItemMessageW(w, ID_FORMAT, CB_GETCURSEL, 0, 0);
            auto i = SendDlgItemMessageW(w, ID_FORMAT, CB_GETITEMDATA, row, 0);
            if (i >= 0 && size_t(i) < ZYL_FORMAT_COUNT) {
                int side = std::min(item.rcItem.right, item.rcItem.bottom);
                auto icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(zylFormats[i].icon),
                                               IMAGE_ICON, side, side, LR_SHARED);
                DrawIconEx(item.hDC, 0, 0, icon, side, side, 0, nullptr, DI_NORMAL);
            }
            return TRUE;
        }
        if (msg == WM_DRAWITEM && wp == ID_PASSWORD_FRAME) {
            DrawViewerField(w, *reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == ID_SECRET &&
            (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS))
            InvalidateRect(GetDlgItem(w, ID_PASSWORD_FRAME), nullptr, FALSE);
        if (msg == WM_COMMAND && LOWORD(wp) == ID_PASSWORD_FRAME) {
            SetFocus(GetDlgItem(w, ID_SECRET));
            return TRUE;
        }
        // Возвращаем общую кисть темы для контрола.
        if (auto color = Palette(w, msg, wp, lp))
            return color;
        if (msg == WM_COMMAND)
        {
            // Команда различает выбор файла, каталога и подтверждение.
            int id = LOWORD(wp);
            if (id == ID_FORMAT && HIWORD(wp) == CBN_SELCHANGE)
            {
                passwordVisibility::Set(w, s->o, false);
                UpdateFormatControls(w);
                return TRUE;
            }
            if (id == IDOK)
            {
                if (s->paths.empty()) return TRUE;
                const fs::path source = s->paths.front();
                // Конечное имя учитывает выбранный формат.
                const auto format = SendDlgItemMessageW(w, ID_FORMAT, CB_GETCURSEL, 0, 0);
                auto index = SendDlgItemMessageW(w, ID_FORMAT, CB_GETITEMDATA, format, 0);
                if (index < 0 || size_t(index) >= ZYL_FORMAT_COUNT) return TRUE;
                const auto &type = zylFormats[index];
                const bool single = !wcscmp(type.role,L"single");
                if (single && (s->paths.size() != 1 || !fs::is_regular_file(source))) {
                    MessageBoxW(w, s->o.text(L"SingleFileOnly").c_str(), L"Zyl", MB_OK);
                    return TRUE;
                }
                auto op = std::make_shared<Operation>();
                op->options = s->o;
                op->options.level = int(SendDlgItemMessageW(w, ID_LEVEL, CB_GETCURSEL, 0, 0));
                auto volume = SendDlgItemMessageW(w, ID_VOLUME, CB_GETCURSEL, 0, 0);
                if (volume == CB_ERR) return TRUE;
                op->volumeMiB = unsigned(SendDlgItemMessageW(w, ID_VOLUME, CB_GETITEMDATA, volume, 0));
                op->create = true;
                op->source = source;
                op->password = WindowText(GetDlgItem(w, ID_SECRET));
                if (s->paths.size() == 1) {
                    auto name = single || fs::is_directory(source) ? source.filename() : source.stem();
                    op->output = source.parent_path() / (name.wstring() + L"." + type.ext);
                } else {
                    auto parent = source.parent_path();
                    auto name = parent.filename().wstring();
                    op->output = parent / ((name.empty() ? L"Archive" : name) + std::wstring(L".") + type.ext);
                    op->selected = s->paths;
                }
                auto destination = PickArchiveDestination(w, s->o, op->output, type.ext, s->paths);
                if (destination.empty()) return TRUE;
                if (op->volumeMiB && (fs::exists(destination) || fs::exists(destination.wstring() + L".001"))) {
                    MessageBoxW(w, s->o.text(L"VolumeExists").c_str(), L"Zyl", MB_ICONWARNING);
                    return TRUE;
                }
                op->output = std::move(destination);
                op->destinationMode = fs::exists(op->output) ? Operation::Destination::Replace :
                                                              Operation::Destination::Exact;
                s->operation = std::move(op);
            }
            if (id == IDOK || id == IDCANCEL)
            {
                EndDialog(w, id);
                return TRUE;
            }
        }
    }
    catch (const std::exception &ex)
    {
        MessageBoxW(w, Wide(ex.what()).c_str(), L"Zyl", MB_ICONERROR);
    }
    return FALSE;
}

std::shared_ptr<Operation> ConfigureArchive(HWND owner, const Options &o, const std::vector<std::wstring> &paths)
{
    // Временное представление хранится до завершения текущего вызова.
    CreateState s{o, paths};
    DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_CREATE), owner, CreateProc, (LPARAM)&s);
    return s.operation;
}
