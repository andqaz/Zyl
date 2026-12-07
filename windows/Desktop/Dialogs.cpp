// Системные диалоги выбора файла и папки, запуск прогресса и создание архива с паролем.
#include "Desktop.h"
#include "../Progress/RedirectChild.h"
#include <winrt/base.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <uxtheme.h>

std::wstring WindowText(HWND w)
{
    std::wstring s(GetWindowTextLengthW(w) + 1, L'\0');
    s.resize(GetWindowTextW(w, s.data(), static_cast<int>(s.size())));
    return s;
}

fs::path Pick(HWND w, bool folder, bool archives)
{
    winrt::com_ptr<IFileOpenDialog> picker;
    winrt::check_hresult(
        CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.put())));
    DWORD flags;
    winrt::check_hresult(picker->GetOptions(&flags));
    picker->SetOptions(flags | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0));
    COMDLG_FILTERSPEC spec{L"ZIP / 7z", L"*.zip;*.7z"};
    if (archives)
        picker->SetFileTypes(1, &spec);
    auto hr = picker->Show(w);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    winrt::check_hresult(hr);
    winrt::com_ptr<IShellItem> item;
    winrt::check_hresult(picker->GetResult(item.put()));
    PWSTR raw;
    winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    fs::path result = raw;
    CoTaskMemFree(raw);
    return result;
}

void StartProgress(HWND, const Options &o, const wchar_t *mode, const fs::path &source, const fs::path &output,
                   const std::wstring &password)
{
    auto exe = o.home / L"Zyl.Progress.exe";
    auto quoted = [](const fs::path &p) {
        auto s = p.wstring();
        if (s.ends_with(L"\\"))
            s += L"\\";
        return L"\"" + s + L"\"";
    };
    std::wstring command = quoted(exe) + L" " + mode + L" " + quoted(source);
    if (!output.empty())
        command += L" " + quoted(output);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    Handle rd, wr, sink;
    if (!password.empty())
    {
        command += L" --password";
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
    Handle child(pi.hProcess), thread(pi.hThread);
    rd.reset();
    if (!password.empty())
    {
        auto bytes = Utf8(password) + "\n";
        DWORD n;
        winrt::check_bool(WriteFile(wr.value, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr));
        SecureZeroMemory(bytes.data(), bytes.size());
    }
}
struct CreateState
{
    const Options &o;
    fs::path source;
};

static INT_PTR CALLBACK CreateProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    auto *s = reinterpret_cast<CreateState *>(GetWindowLongPtrW(w, DWLP_USER));
    try
    {
        if (msg == WM_INITDIALOG)
        {
            s = reinterpret_cast<CreateState *>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            auto &o = s->o;
            SetWindowTextW(w, o.text(L"NewArchive").c_str());
            for (auto [id, key] : {std::pair{ID_FILE, L"PickFile"},
                                   {ID_PICKDIR, L"PickFolder"},
                                   {402, L"Format"},
                                   {403, L"OptionalPassword"},
                                   {IDOK, L"Create"},
                                   {IDCANCEL, L"Cancel"}})
                SetDlgItemTextW(w, id, o.text(key).c_str());
            for (auto item : {L"ZIP", L"7z"})
                SendDlgItemMessageW(w, ID_FORMAT, CB_ADDSTRING, 0, (LPARAM)item);
            SendDlgItemMessageW(w, ID_FORMAT, CB_SETCURSEL, o.format, 0);
            ApplyTheme(w, o);
            EnableWindow(GetDlgItem(w, IDOK), FALSE);
            return TRUE;
        }
        if (auto color = Palette(w, msg, wp, lp))
            return color;
        if (msg == WM_COMMAND)
        {
            int id = LOWORD(wp);
            if (id == ID_FILE || id == ID_PICKDIR)
            {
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
                auto name = fs::is_directory(s->source) ? s->source.filename() : s->source.stem();
                auto dest =
                    s->source.parent_path() /
                    (name.wstring() + (SendDlgItemMessageW(w, ID_FORMAT, CB_GETCURSEL, 0, 0) ? L".7z" : L".zip"));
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
    CreateState s{o};
    DialogBoxParamW(nullptr, MAKEINTRESOURCEW(ID_CREATE), owner, CreateProc, (LPARAM)&s);
}
