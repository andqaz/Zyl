// Подключает ContentDialog к синхронным командам редактирования.
// Цикл DispatcherQueue обслуживает ввод и перерисовку до полного закрытия запроса.
#include "Prompts.h"
#include "../Progress/UpdateInputs.h"
#include "CommandPage.h"
#include "Locale.h"

controls::TextBlock PromptText(std::wstring_view value)
{
    controls::TextBlock text;
    text.Text(hstring(value));
    text.TextWrapping(ui::TextWrapping::Wrap);
    text.MaxWidth(408);
    text.IsTextSelectionEnabled(true);
    return text;
}

controls::ContentDialogResult AskUser(const ui::FrameworkElement &root, std::wstring_view title, const Object &content,
                                      std::wstring_view accept, std::wstring_view alternate, bool primaryDefault)
{
    if (root.FindName(L"TaskBody"))
        return CommandPage(root).Ask(title, content, accept, alternate, primaryDefault);
    controls::ContentDialog dialog;
    dialog.XamlRoot(root.XamlRoot());
    dialog.RequestedTheme(root.ActualTheme());
    dialog.Title(winrt::box_value(hstring(title)));
    dialog.PrimaryButtonText(hstring(accept));
    dialog.SecondaryButtonText(hstring(alternate));
    dialog.CloseButtonText(accept.empty() ? Tr(L"Закрыть") : Tr(L"Отмена"));
    dialog.DefaultButton(primaryDefault ? controls::ContentDialogButton::Primary
                                        : controls::ContentDialogButton::Close);
    dialog.Content(content);
    auto queue = root.DispatcherQueue();
    auto result = controls::ContentDialogResult::None;
    auto token = dialog.Closed([&](auto &&, controls::ContentDialogClosedEventArgs const &e) {
        result = e.Result();
        queue.EnqueueEventLoopExit();
    });
    auto operation = dialog.ShowAsync();
    queue.RunEventLoop(winrt::Microsoft::UI::Dispatching::DispatcherRunOptions::QuitOnlyLocalLoop, nullptr);
    dialog.Closed(token);
    return result;
}

bool ConfirmAction(const ui::FrameworkElement &root, std::wstring_view title, std::wstring_view message,
                   std::wstring_view action)
{
    return AskUser(root, title, PromptText(message), action) == controls::ContentDialogResult::Primary;
}

bool AskSecret(const ui::FrameworkElement &root, const Options &options, std::wstring &secret)
{
    controls::PasswordBox box;
    box.Header(winrt::box_value(hstring(options.text(L"PasswordHint"))));
    box.PasswordRevealMode(controls::PasswordRevealMode::Peek);
    box.Loaded(
        [](Object const &sender, auto &&) { sender.as<controls::PasswordBox>().Focus(ui::FocusState::Programmatic); });
    if (AskUser(root, options.text(L"Pass"), box, options.text(L"Unlock"), {}, true) !=
            controls::ContentDialogResult::Primary ||
        box.Password().empty())
        return false;
    secret = box.Password();
    box.Password(L"");
    return true;
}

std::wstring AskName(const ui::FrameworkElement &root, const Options &options, const std::wstring &name,
                     std::wstring title)
{
    controls::TextBox box;
    box.Text(name);
    box.Header(winrt::box_value(hstring(options.text(L"Name"))));
    box.Loaded([](Object const &sender, auto &&) {
        auto input = sender.as<controls::TextBox>();
        input.Focus(ui::FocusState::Programmatic);
        input.SelectAll();
    });
    bool creating = !title.empty();
    if (!creating)
        title = options.text(L"RenameEntry");
    if (AskUser(root, title, box, creating ? Tr(L"Создать") : title, {}, true) != controls::ContentDialogResult::Primary)
        return {};
    std::wstring value = box.Text().c_str();
    try
    {
        if (value.find_first_of(L"/\\") == value.npos)
            return MemberPath(value);
    }
    catch (const std::runtime_error &)
    {
        throw std::invalid_argument(Utf8(options.text(L"Invalid")));
    }
    throw std::invalid_argument(Utf8(options.text(L"Invalid")));
}
