// Привязывает данные одной операции к Transfer.xaml. Имя файла поступает
// из рабочего потока, остальные элементы обновляются только в потоке WinUI.
#pragma once
#include "../Desktop/Process.h"
#include "Locale.h"
#include "WinUI.h"
#include <mutex>

namespace
{
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

std::wstring Duration(int64_t seconds)
{
    wchar_t value[48]{};
    if (seconds >= 3600)
        swprintf_s(value, L"%lld:%02lld:%02lld", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else
        swprintf_s(value, L"%02lld:%02lld", seconds / 60, seconds % 60);
    return value;
}

} // namespace
struct TransferView
{
    controls::Grid panel;
    Clock::time_point start = Clock::now(), nextPaint{}, closeAt{};
    int percent{};
    bool closing{}, cancelling{};
    std::mutex lock;
    std::wstring filename;
    ULONGLONG nextFile{};

    explicit TransferView(const Operation &job)
        : panel(ui::Markup::XamlReader::Load(hstring(LocalMarkup(Wide(ReadBytes(job.options.home / L"Transfer.xaml")))))
                    .as<controls::Grid>())
    {
        const auto &path = job.create && !job.output.empty() ? job.output : job.source;
        Text(L"ArchiveName", path.filename().wstring(), path.wstring());
        if (job.create && job.selected.empty() && !fs::is_directory(job.source))
            filename = job.source.wstring();
    }

    void Text(const wchar_t *id, const std::wstring &value, const std::wstring &tip = {})
    {
        auto block = panel.FindName(id).as<controls::TextBlock>();
        if (block.Text() != value)
            block.Text(value);
        if (!tip.empty())
            controls::ToolTipService::SetToolTip(block, winrt::box_value(hstring(tip)));
    }

    void File(std::wstring_view name)
    {
        std::lock_guard guard(lock);
        auto now = GetTickCount64();
        if (now < nextFile)
            return;
        nextFile = now + 90;
        filename = name;
    }

    void Paint(bool done = false)
    {
        auto now = Clock::now();
        if (!done && now < nextPaint)
            return;
        nextPaint = now + 100ms;
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        int value = done ? 100 : percent;
        panel.FindName(L"TotalProgress").as<controls::ProgressBar>().Value(value);
        Text(L"Percent", std::to_wstring(value) + L" %");
        Text(L"Elapsed", Duration(elapsed / 1000));
        if (done)
            Text(L"Remaining", L"00:00");
        else if (value > 0 && elapsed >= 500)
            Text(L"Remaining", Duration((elapsed * (100 - value) + value * 1000 - 1) / (value * 1000)));
        if (cancelling)
            return;
        if (done)
        {
            Text(L"Current", Tr(L"Завершение…"));
            return;
        }
        std::wstring file;
        {
            std::lock_guard guard(lock);
            file.swap(filename);
        }
        if (!file.empty())
            Text(L"Current", fs::path(file).filename().wstring(), file);
    }
};
