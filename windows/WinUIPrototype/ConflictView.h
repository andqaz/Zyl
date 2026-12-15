// Временно заменяет содержимое текущего представления при совпадении имён.
// Рабочий поток продолжает публикацию только после ответа или отмены.
#pragma once
#include "../Progress/ExtractMerge.h"
#include "CommandPage.h"
#include "Prompts.h"
#include <future>

template <class Surface> class ConflictView
{
    Surface &dialog;
    const Options &options;
    Object content{nullptr}, title{nullptr};
    std::wstring pause;
    std::function<void(ConflictAction)> reply;

  public:
    /// Использует тот же диалог, чтобы не открывать второй модальный слой.
    ConflictView(Surface &host, const Options &settings) : dialog(host), options(settings)
    {
    }
    /// Завершает ожидающий запрос. Ask оставляет существующий файл без изменений.
    void Answer(ConflictAction action)
    {
        if (!reply)
            return;
        auto send = std::exchange(reply, {});
        send(action);
        if constexpr (std::is_same_v<Surface, CommandPage>)
            dialog.FooterOption(nullptr);
        dialog.Content(content);
        dialog.Title(title);
        dialog.PrimaryButtonText(pause);
    }
    /// Вызывается рабочим потоком. Ссылка на запрос действительна до получения ответа.
    void Resolve(ConflictPrompt &prompt, winrt::Microsoft::UI::Dispatching::DispatcherQueue queue, HANDLE cancel)
    {
        std::promise<void> done;
        auto ready = done.get_future();
        if (!queue.TryEnqueue([this, &prompt, &done, cancel] {
                if (WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
                {
                    done.set_value();
                    return;
                }
                try
                {
                    content = dialog.Content();
                    title = dialog.Title();
                    pause = dialog.PrimaryButtonText();
                    controls::StackPanel panel;
                    panel.Spacing(8);
                    panel.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
                    auto path = PromptText(prompt.destination.wstring());
                    path.HorizontalAlignment(ui::HorizontalAlignment::Left);
                    path.MaxLines(4);
                    path.TextTrimming(ui::TextTrimming::CharacterEllipsis);
                    panel.Children().Append(path);
                    controls::CheckBox all;
                    all.Content(winrt::box_value(hstring(options.text(L"ConflictAll"))));
                    if constexpr (std::is_same_v<Surface, CommandPage>)
                        dialog.FooterOption(all);
                    else
                        panel.Children().Append(all);
                    auto add = [&](const wchar_t *key, ConflictAction action) {
                        controls::Button button;
                        button.Content(winrt::box_value(hstring(options.text(key))));
                        button.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
                        button.Click([this, action](auto &&, auto &&) { Answer(action); });
                        panel.Children().Append(button);
                    };
                    if (prompt.canReplace)
                        add(L"ConflictReplace", ConflictAction::Replace);
                    add(L"ConflictBoth", ConflictAction::KeepBoth);
                    add(L"ConflictSkip", ConflictAction::Skip);
                    dialog.Title(winrt::box_value(hstring(options.text(L"ConflictCaption"))));
                    dialog.PrimaryButtonText(L"");
                    dialog.Content(panel);
                    reply = [all, &prompt, &done](ConflictAction action) {
                        prompt.choice = action;
                        prompt.applyAll = all.IsChecked().Value();
                        done.set_value();
                    };
                }
                catch (...)
                {
                    done.set_exception(std::current_exception());
                }
            }))
            return;
        ready.get();
    }
};
