// Управляет системным материалом окна и цветами штатных кнопок заголовка.
// Загружает выбор из профиля WinUI и отслеживает смену фактической темы.
#include "Shell.h"
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>
#include <winrt/Windows.UI.h>

void Shell::InitAppearance()
{
    auto colors = [bar = window.AppWindow().TitleBar()](ui::FrameworkElement const &element, auto &&) {
        using winrt::Windows::UI::Color;
        const bool dark = element.ActualTheme() == ui::ElementTheme::Dark;
        const auto ink = dark ? Color{255, 255, 255, 255} : Color{255, 0, 0, 0};
        const Color clear{0, 255, 255, 255};
        bar.ButtonBackgroundColor(clear);
        bar.ButtonInactiveBackgroundColor(clear);
        // При наведении используем 20 % основного цвета. Закрытие оформляет Windows.
        bar.ButtonHoverBackgroundColor(Color{51, ink.R, ink.G, ink.B});
        bar.ButtonPressedBackgroundColor(clear);
        bar.ButtonForegroundColor(ink);
        bar.ButtonInactiveForegroundColor(dark ? Color{255, 120, 120, 120} : Color{255, 153, 153, 153});
        bar.ButtonHoverForegroundColor(ink);
        bar.ButtonPressedForegroundColor(ink);
    };
    root.ActualThemeChanged(colors);
    colors(root, nullptr);
    const auto fallback = static_cast<unsigned>(material);
    auto index = GetPrivateProfileIntW(L"Zyl", L"Backdrop", fallback, (options.profile / L"winui.ini").c_str());
    ApplyMaterial(index <= static_cast<unsigned>(Material::MicaAlt) ? static_cast<Material>(index) : material);
}

void Shell::ApplyMaterial(Material value)
{
    namespace effects = winrt::Microsoft::UI::Composition::SystemBackdrops;
    ui::Media::SystemBackdrop effect{nullptr};
    if (value == Material::Acrylic && effects::DesktopAcrylicController::IsSupported())
        effect = ui::Media::DesktopAcrylicBackdrop{};
    if ((value == Material::Mica || value == Material::MicaAlt) && effects::MicaController::IsSupported())
    {
        ui::Media::MicaBackdrop mica;
        mica.Kind(value == Material::MicaAlt ? effects::MicaKind::BaseAlt : effects::MicaKind::Base);
        effect = mica;
    }
    window.SystemBackdrop(effect);
    item<controls::Border>(L"SolidBackground").Visibility(effect ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    // Слой под рабочей областью приглушает обои Mica Alt, оставляя заголовок открытым.
    bool layered = effect && value == Material::MicaAlt;
    item<controls::Border>(L"WorkspaceLayer").Visibility(layered ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    material = value;
    if (!root.FindName(L"Browser"))
        return;
    auto style = [&](const wchar_t *role) {
        auto key = std::wstring(layered ? L"Alt" : L"Standard") + role;
        return root.Resources().Lookup(winrt::box_value(hstring(key))).as<ui::Style>();
    };
    auto side = style(L"Side");
    auto panel = style(L"Panel");
    for (auto id : {L"Places", L"Composer"})
        item<controls::Border>(id).Style(side);
    for (auto id : {L"Commands", L"Inspector"})
        item<controls::Grid>(id).Style(panel);
    item<controls::Grid>(L"Browser").Style(style(L"List"));
    item<controls::Grid>(L"FileHeader").Style(style(L"Heading"));
}
