// Проверяет возврат из команд реального окна WinUI до завершения работы ядра.
// Подключается только в тестовой сборке Shell::Connect, входные данные задаёт сценарий.
{
    wchar_t path[32768]{};
    if (!GetEnvironmentVariableW(L"ZYL_ASYNC_TEST", path, ARRAYSIZE(path)))
        return;
    fs::path base(path);
    if (GetEnvironmentVariableW(L"ZYL_ENDURANCE", nullptr, 0))
    {
#include "winui_endurance.inc"
    }
    else
    {
        ui::DispatcherTimer probe;
        probe.Interval(std::chrono::milliseconds(30));
        probe.Tick([this, base, stage = 0, beats = 0](auto const &sender, auto const &) mutable {
            if (loading || !visible)
                return;
            if (stage == 0)
            {
                for (size_t i = 0; i < visible->rows.size(); ++i)
                    if (visible->rows[i].name == L"Example.zip")
                    {
                        list.SelectedIndex(static_cast<int>(i));
                        stage = -1;
                        Enter();
                        return;
                    }
                ExitProcess(45);
            }
            if (stage == -1)
            {
                if (activeTransfers || archive != base / L"Example.zip" || visible->rows.size() != 96 ||
                    fs::exists(base / L"Example"))
                    ExitProcess(46);
                stage = -2;
                Browse(base);
                return;
            }
            if (stage == -2)
            {
                stage = 1;
                options.format = 0;
                options.packThreads = 1;
                options.extractThreads = 1;
                Create({(base / L"Input").wstring()});
                auto panel = item<controls::Border>(L"Composer").Child().as<controls::Grid>();
                panel.FindName(L"Target").as<controls::TextBox>().Text((base / L"Result.zip").wstring());
                SaveDraft();
                if (activeTransfers != 1 || composer || packing || busy)
                    ExitProcess(41);
                auto extract = std::make_shared<Operation>();
                extract->options = options;
                extract->source = base / L"Example.zip";
                extract->output = base / L"Output" / L"Example.zip";
                Guard([&] { StartTransfer(extract); });
                if (activeTransfers != 2 || packing || busy)
                    ExitProcess(42);
                Guard([&] { Browse(base / L"Other"); });
                stage = 2;
                return;
            }
            if (stage != 2)
                return;
            if (directory.filename() != L"Other")
                ExitProcess(43);
            if (activeTransfers)
            {
                ++beats;
                if (beats == 2 && GetEnvironmentVariableW(L"ZYL_ASYNC_CLOSE", nullptr, 0))
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                return;
            }
            sender.template as<ui::DispatcherTimer>().Stop();
            if (beats < 2 || !fs::exists(base / L"Result.zip"))
                ExitProcess(44);
            SetWindowTextW(hwnd, L"Zyl async OK");
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        });
        probe.Start();
    }
}
