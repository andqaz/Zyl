// Регистрирует команды Проводника и отдельные ProgID без изменения защищённого выбора пользователя.
using Microsoft.Win32;
using System.Runtime.InteropServices;
namespace Zyl.Desktop;

internal static class ShellIntegration
{
    [DllImport("shell32.dll")] private static extern void SHChangeNotify(int id, uint flags, IntPtr item1, IntPtr item2);
    // Ветка классов хранится в реестре текущего пользователя.
    private static void Write(string path, string name, string value) { using var key = Registry.CurrentUser.CreateSubKey(path); key.SetValue(name, value); }

    internal static void Register()
    {
        // Команды указывают на файлы установленного приложения. Регистрации ассоциаций и команды находятся под Software/Classes.
        var exe = Environment.ProcessPath!; var classes = @"Software\Classes\";
        // Извлечение запускает отдельное окно прогресса.
        var progress = "\"" + NativeProgress.Executable + "\"";
        // Путь Windows экранируется для команды оболочки.
        var quoted = "\"" + exe + "\"";
        foreach (var (ext, icon) in new[] { ("zip", "Zip"), ("7z", "SevenZip") })
        {
            // Для каждого расширения используется свой ProgID.
            var prog = "Zyl.Archive." + ext;
            Write(classes + prog, "", "Zyl · " + ext.ToUpperInvariant());
            Write(classes + prog + @"\DefaultIcon", "", Path.Combine(AppContext.BaseDirectory, "Assets", icon + ".ico"));
            Write(classes + prog + @"\shell\open\command", "", progress + " extract \"%1\"");
            Write(classes + "." + ext + @"\OpenWithProgids", prog, "");
            Write(@"Software\Zyl\Capabilities\FileAssociations", "." + ext, prog);
            // Ветка классов хранится в реестре текущего пользователя.
            var key = classes + "SystemFileAssociations\\." + ext + @"\shell\Zyl.Browse";
            Write(key, "", Text.Get("BrowseVerb")); Write(key, "Icon", exe); Write(key + @"\command", "", quoted + " browse \"%1\"");
        }
        foreach (var kind in new[] { "*", "Directory" })
        {
            // Ветка классов хранится в реестре текущего пользователя.
            var key = classes + kind + @"\shell\Zyl.Create";
            Write(key, "", Text.Get("CreateVerb")); Write(key, "Icon", exe); Write(key + @"\command", "", progress + " create \"%1\"");
        }
        Write(@"Software\Zyl\Capabilities", "ApplicationName", "Zyl");
        Write(@"Software\Zyl\Capabilities", "ApplicationDescription", "Zyl · ZIP / 7z");
        Write(@"Software\RegisteredApplications", "Zyl", @"Software\Zyl\Capabilities");
        SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero);
    }
    // Путь ветки относится к выбранному типу объекта.
    internal static bool Registered { get { using var k = Registry.CurrentUser.OpenSubKey(@"Software\RegisteredApplications"); return k?.GetValue("Zyl") != null; } }
}
