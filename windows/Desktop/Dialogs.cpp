// Системные диалоги выбора файла и папки, запуск прогресса и создание архива с паролем.
#include "../../shared/formats.h"
#include "Desktop.h"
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
    COMDLG_FILTERSPEC spec{L"Zyl", patterns.c_str()};
    if (archives)
        picker->SetFileTypes(1, &spec);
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
    auto exe = o.home / L"Zyl.Progress.exe";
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
    fs::path source;
};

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
            for (auto [id, key] : {std::pair{ID_FILE, L"PickFile"},
                                   {ID_PICKDIR, L"PickFolder"},
                                   {402, L"Format"},
                                   {403, L"OptionalPassword"},
                                   {IDOK, L"Create"},
                                   {IDCANCEL, L"Cancel"}})
                SetDlgItemTextW(w, id, o.text(key).c_str());
            for (size_t i = 0; i < ZYL_FORMAT_COUNT; ++i) {
                const auto &type = zylFormats[i];
                if (!wcscmp(type.role,L"alias") || !wcscmp(type.role,L"view")) continue;
                auto row = SendDlgItemMessageW(w, ID_FORMAT, CB_ADDSTRING, 0, (LPARAM)type.ext);
                SendDlgItemMessageW(w, ID_FORMAT, CB_SETITEMDATA, row, i);
                if (&type == zylDefaultFormat(o.format)) SendDlgItemMessageW(w,ID_FORMAT,CB_SETCURSEL,row,0);
            }
            EnableWindow(GetDlgItem(w,116), o.format < 2);
            ApplyTheme(w, o);
            EnableWindow(GetDlgItem(w, IDOK), FALSE);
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
                const bool supportsPassword = SendDlgItemMessageW(w, ID_FORMAT, CB_GETCURSEL, 0, 0) < 2;
                if (!supportsPassword) SetDlgItemTextW(w, 116, L"");
                EnableWindow(GetDlgItem(w, 116), supportsPassword);
                return TRUE;
            }
            if (id == ID_FILE || id == ID_PICKDIR)
            {
                // Отмена выбора возвращает пустой путь.
                auto path = Pick(w, id == ID_PICKDIR, false);
                if (!path.empty())
                {
                    s->source = path;
                    SetDlgItemTextW(w, ID_PATH, path.c_str());
                    EnableWindow(GetDlgItem(w, IDOK), TRUE);
                }
                return TRUE;
            }
            if (id == IDOK)
            {
                // Предложенное имя зависит от того, выбран ли файл или папка.
                auto name = fs::is_directory(s->source) ? s->source.filename() : s->source.stem();
                // Конечное имя учитывает выбранный формат.
                const auto format = SendDlgItemMessageW(w, ID_FORMAT, CB_GETCURSEL, 0, 0);
                auto index = SendDlgItemMessageW(w, ID_FORMAT, CB_GETITEMDATA, format, 0);
                if (index < 0 || size_t(index) >= ZYL_FORMAT_COUNT) return TRUE;
                const auto &type = zylFormats[index];
                const bool single = !wcscmp(type.role,L"single");
                if (single && !fs::is_regular_file(s->source)) {
                    MessageBoxW(w, s->o.text(L"SingleFileOnly").c_str(), L"Zyl", MB_OK);
                    return TRUE;
                }
                if (single) name = s->source.filename();
                auto dest = s->source.parent_path() / (name.wstring() + L"." + type.ext);
                StartProgress(w, s->o, L"create", s->source, dest, WindowText(GetDlgItem(w, 116)));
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

void CreateArchive(HWND owner, const Options &o)
{
    // Временное представление хранится до завершения текущего вызова.
    CreateState s{o};
    DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_CREATE), owner, CreateProc, (LPARAM)&s);
}
