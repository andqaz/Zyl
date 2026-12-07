// Маршрутизация команд Проводника в окно просмотра, создания или быстрой распаковки.
using Microsoft.UI.Xaml;
namespace Zyl.Desktop;

public partial class App : Application
{
    private Window? window;

    public App()
    {
        UnhandledException += (_, e) =>
        {
            var folder = Directory.CreateDirectory(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Zyl"));
            File.WriteAllText(Path.Combine(folder.FullName, "last-error.log"), e.Exception.ToString());
        };
        InitializeComponent();
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        var argv = Environment.GetCommandLineArgs().Skip(1).ToArray();
        if (argv is ["--register"]) { ShellIntegration.Register(); Exit(); return; }
        var mode = argv.Length > 1 ? argv[0] : "extract";
        var path = argv.LastOrDefault();
        if (path != null && mode is "create" or "extract") { System.Diagnostics.Process.Start(NativeProgress.Command(mode, path)); Exit(); return; }
        window = new BrowserWindow(mode, path);
        window.Activate();
    }
}
