// Маршрутизация команд Проводника в окно просмотра, создания или быстрой распаковки.
using Microsoft.UI.Xaml;
namespace Zyl.Desktop;

public partial class App : Application
{
    // Ссылка удерживает главное окно в течение сеанса приложения.
    private Window? window;

    public App()
    {
        UnhandledException += (_, e) =>
        {
            // Последняя необработанная ошибка сохраняется в профиле пользователя.
            var folder = Directory.CreateDirectory(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Zyl"));
            File.WriteAllText(Path.Combine(folder.FullName, "last-error.log"), e.Exception.ToString());
        };
        InitializeComponent();
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        // Имя программы исключается до разбора команды.
        var argv = Environment.GetCommandLineArgs().Skip(1).ToArray();
        if (argv is ["--register"]) { ShellIntegration.Register(); Exit(); return; }
        // Открытие по ассоциации запускает распаковку.
        var mode = argv.Length > 1 ? argv[0] : "extract";
        // Последний аргумент содержит выбранный объект Проводника.
        var path = argv.LastOrDefault();
        if (path != null && mode is "create" or "extract") { System.Diagnostics.Process.Start(NativeProgress.Command(mode, path)); Exit(); return; }
        window = new BrowserWindow(mode, path);
        window.Activate();
    }
}
