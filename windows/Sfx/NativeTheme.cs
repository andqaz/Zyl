// Включает штатную отрисовку Win32 и тёмные темы UxTheme для элементов SFX.
// Учитывает системный контраст и повторно применяет тему при смене настроек Windows.
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;

namespace Zyl.Sfx
{
    internal static class NativeTheme
    {
        [DllImport("uxtheme.dll", CharSet = CharSet.Unicode)]
        static extern int SetWindowTheme(IntPtr window, string app, string list);

        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int value, int size);

        internal static void Attach(Form form, bool? preference)
        {
            void RefreshTheme()
            {
                bool dark = !SystemInformation.HighContrast && (preference ??
                    Equals(Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1), 0));
                int enabled = dark ? 1 : 0;
                DwmSetWindowAttribute(form.Handle, 20, ref enabled, sizeof(int));
                Apply(form, dark);
            }
            void Changed(object sender, UserPreferenceChangedEventArgs args)
            {
                if (form.IsHandleCreated && !form.IsDisposed) form.BeginInvoke((Action)RefreshTheme);
            }
            RefreshTheme();
            SystemEvents.UserPreferenceChanged += Changed;
            form.Disposed += (s, e) => SystemEvents.UserPreferenceChanged -= Changed;
        }

        static void Apply(Control control, bool dark)
        {
            if (control is ButtonBase button) button.FlatStyle = FlatStyle.System;
            // Фон клиентской области и цвет текста задаёт контейнер WinForms.
            // Рамки, фокус, нажатие и наведение рисуют сами системные контролы.
            control.BackColor = dark
                ? (control is TextBoxBase || control is ComboBox ? Color.FromArgb(44, 44, 44) : Color.FromArgb(32, 32, 32))
                : Color.Empty;
            control.ForeColor = dark ? Color.WhiteSmoke : Color.Empty;
            SetWindowTheme(control.Handle, dark ? (control is ComboBox || control is TextBoxBase ? "DarkMode_CFD" : "DarkMode_Explorer") : null, null);
            foreach (Control child in control.Controls) Apply(child, dark);
        }
    }
}
