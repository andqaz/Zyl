// Управляет одними и теми же кнопками окна при смене шага операции.
// Отключает события перед переходом к следующему запросу.
#include "CommandPage.h"
#include "Locale.h"

thread_local CommandPage *CommandPage::current = nullptr;
CommandPage::CommandPage(const ui::FrameworkElement &owner)
    : root(owner), heading(root.FindName(L"TaskHeading").as<controls::TextBlock>()),
      body(root.FindName(L"TaskBody").as<controls::ContentControl>()),
      primary(root.FindName(L"TaskPrimary").as<controls::Button>()),
      secondary(root.FindName(L"TaskSecondary").as<controls::Button>()),
      cancel(root.FindName(L"TaskCancel").as<controls::Button>())
{
    cancel.Content(winrt::box_value(hstring(Tr(L"Отмена"))));
    secondary.Visibility(ui::Visibility::Collapsed);
    primary.IsEnabled(true);
}
CommandPage::~CommandPage()
{
    if (active)
    {
        current = nullptr;
        primary.Click(first);
        secondary.Click(second);
        cancel.Click(last);
        root.KeyDown(key);
    }
    body.Content(nullptr);
}
void CommandPage::Cancel()
{
    if (current)
        current->onCancel();
}
void CommandPage::Bind(std::function<void()> accept, std::function<void()> other, std::function<void()> close,
                       bool primaryDefault)
{
    onCancel = close;
    first = primary.Click([accept](auto &&, auto &&) { accept(); });
    second = secondary.Click([other](auto &&, auto &&) { other(); });
    last = cancel.Click([close](auto &&, auto &&) { close(); });
    key = root.KeyDown([accept, close, primaryDefault](auto &&, const ui::Input::KeyRoutedEventArgs &e) {
        using Key = winrt::Windows::System::VirtualKey;
        if (e.Key() == Key::Escape)
        {
            e.Handled(true);
            close();
        }
        else if (primaryDefault && e.Key() == Key::Enter)
        {
            e.Handled(true);
            accept();
        }
    });
    current = this;
    active = true;
}
controls::ContentDialogResult CommandPage::Ask(std::wstring_view title, const Object &content, std::wstring_view accept,
                                               std::wstring_view alternate, bool primaryDefault)
{
    heading.Text(hstring(title));
    PrimaryButtonText(accept);
    secondary.Content(winrt::box_value(hstring(alternate)));
    secondary.Visibility(alternate.empty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (accept.empty())
        cancel.Content(winrt::box_value(hstring(Tr(L"Закрыть"))));
    auto queue = root.DispatcherQueue();
    using Result = controls::ContentDialogResult;
    auto result = Result::None;
    bool answered = false;
    auto finish = [&](Result value) {
        if (answered)
            return;
        answered = true;
        result = value;
        queue.EnqueueEventLoopExit();
    };
    Bind([&] { finish(Result::Primary); }, [&] { finish(Result::Secondary); }, [&] { finish(Result::None); },
         primaryDefault);
    Content(content);
    queue.RunEventLoop(winrt::Microsoft::UI::Dispatching::DispatcherRunOptions::QuitOnlyLocalLoop, nullptr);
    return result;
}
void CommandPage::Title(const Object &value)
{
    heading.Text(winrt::unbox_value<hstring>(value));
}
Object CommandPage::Title() const
{
    return winrt::box_value(heading.Text());
}
void CommandPage::Content(const Object &value)
{
    if (auto text = value.try_as<controls::TextBlock>())
        text.MaxWidth(INFINITY);
    body.Content(value);
}
Object CommandPage::Content() const
{
    return body.Content();
}
void CommandPage::FooterOption(const Object &value)
{
    root.FindName(L"TaskOption").as<controls::ContentPresenter>().Content(value);
}
void CommandPage::PrimaryButtonText(std::wstring_view text)
{
    primary.Visibility(text.empty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    primary.Content(winrt::box_value(hstring(text)));
}
hstring CommandPage::PrimaryButtonText() const
{
    return winrt::unbox_value<hstring>(primary.Content());
}
void CommandPage::IsPrimaryButtonEnabled(bool enabled)
{
    primary.IsEnabled(enabled);
}
