// Читает акцент из персонализации Windows для нативных окон и выбирает контрастный текст.
#pragma once
#include <windows.h>
#include <cmath>
#include <winrt/Windows.UI.ViewManagement.h>

/// Возвращает текущий акцент пользователя, включая системный цвет выделения при высокой контрастности.
inline COLORREF SystemAccent(bool highContrast)
{
    if (!highContrast)
    {
        try
        {
            using namespace winrt::Windows::UI::ViewManagement;
            // Системный поставщик цветов учитывает выбранный пользователем акцент.
            UISettings settings;
            // Относительная яркость считается в линейном пространстве sRGB.
            auto linear = [](int byte) {
                // Канал приводится из диапазона байта к единичному интервалу.
                double x = byte / 255.;
                return x <= 0.04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
            };
            for (auto tone :
                 {UIColorType::Accent, UIColorType::AccentDark1, UIColorType::AccentDark2, UIColorType::AccentDark3})
            {
                // WinRT возвращает компоненты цвета отдельно, GDI ожидает COLORREF.
                auto c = settings.GetColorValue(tone);
                if (.2126 * linear(c.R) + .7152 * linear(c.G) + .0722 * linear(c.B) <= .1833 ||
                    tone == UIColorType::AccentDark3)
                    return RGB(c.R, c.G, c.B);
            }
        }
        catch (const winrt::hresult_error &)
        {
        }
    }
    return GetSysColor(COLOR_HIGHLIGHT);
}

/// Белый текст для действий и выделения в обеих темах приложения.
inline constexpr COLORREF AccentText()
{
    return RGB(255, 255, 255);
}
