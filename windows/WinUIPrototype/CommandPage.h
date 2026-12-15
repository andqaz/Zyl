// Привязывает содержимое к единственному окну команды Проводника.
// Обслуживает кнопки и клавиатуру до завершения операции или ответа пользователя.
#pragma once
#include "WinUI.h"
#include <functional>

class CommandPage
{
    ui::FrameworkElement root;
    controls::TextBlock heading;
    controls::ContentControl body;
    controls::Button primary, secondary, cancel;
    winrt::event_token first{}, second{}, last{}, key{};
    bool active{};
    static thread_local CommandPage *current;
    std::function<void()> onCancel;

  public:
    /// Подключает штатные элементы Command.xaml. Одновременно активна одна страница на поток.
    explicit CommandPage(const ui::FrameworkElement &owner);
    ~CommandPage();
    /// Перенаправляет закрытие окна в обработчик отмены текущей страницы.
    static void Cancel();
    /// Показывает вопрос и возвращает выбор, не создавая дополнительного окна.
    controls::ContentDialogResult Ask(std::wstring_view title, const Object &content, std::wstring_view accept,
                                      std::wstring_view alternate, bool primaryDefault);
    /// Подключает паузу и отмену на время фоновой операции.
    void Bind(std::function<void()> accept, std::function<void()> other, std::function<void()> close,
              bool primaryDefault);
    void Title(const Object &value);
    Object Title() const;
    void Content(const Object &value);
    Object Content() const;
    /// Размещает параметр слева от кнопок. nullptr освобождает место после ответа.
    void FooterOption(const Object &value);
    void PrimaryButtonText(std::wstring_view text);
    hstring PrimaryButtonText() const;
    void IsPrimaryButtonEnabled(bool enabled);
};
