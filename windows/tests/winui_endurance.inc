// Нагрузочный режим тестовой оболочки WinUI. Каждые пять заданий проходят через
// настоящую очередь Shell, а winui_endurance.py сверяет деревья после закрытия.
ui::DispatcherTimer schedule;
schedule.Interval(std::chrono::milliseconds(50));
schedule.Tick([this, base, step = 0, group = std::vector<std::shared_ptr<Operation>>{}]
              (auto const &sender, auto const &) mutable {
    if (loading || !visible || activeTransfers)
        return;
    for (const auto &op : group)
        if (!op->error.empty() || op->published.empty() || !fs::exists(op->published))
            ExitProcess(51);
    group.clear();
    if (step == 40)
    {
        sender.template as<ui::DispatcherTimer>().Stop();
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return;
    }
    const bool compress = step % 2 == 0;
    const auto round = std::to_wstring(step / 2);
    for (const auto *ext : {L"zip", L"7z", L"tar", L"tar.gz", L"tar.zst"})
    {
        auto op = std::make_shared<Operation>();
        op->options = options;
        op->options.smart = false;
        op->options.level = 1;
        op->options.packThreads = op->options.extractThreads = 2;
        const auto archivePath = base / L"Packed" / (L"set-" + round + L"." + ext);
        op->source = compress ? base / L"Original" : archivePath;
        op->output = compress ? archivePath : base / L"Output" / (round + L"-" + ext) / archivePath.filename();
        op->create = compress;
        group.push_back(op);
        StartTransfer(op);
    }
    ++step;
});
schedule.Start();
