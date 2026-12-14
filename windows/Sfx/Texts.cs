// Строки автономного окна берутся из выбранного языка Zyl при создании
// и из языка интерфейса Windows при извлечении. Резервный язык — английский.
using System.Globalization;
namespace Zyl.Sfx
{
    internal static class Texts
    {
        internal static string Language = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName;
        internal static string T(string en, string ru, string kk) => Language == "ru" ? ru : Language == "kk" ? kk : en;
        internal static string Invalid => T("Invalid archive.", "Некорректный архив.", "Архив жарамсыз.");
        internal static string Link => T("Cannot follow a filesystem link:", "Нельзя переходить по ссылке:", "Сілтемені қолдану мүмкін емес:");
        internal static string Outside => T("Choose an output outside the source files and a launch file from the selection.", "Сохраните архив вне исходных папок. Файл запуска должен входить в архив.", "Архивті бастапқы қалталардан тыс сақтаңыз. Іске қосылатын файл архивте болуы керек.");
        internal static string Duplicate => T("Duplicate archive name.", "Имена в архиве совпадают.", "Архивтегі атаулар қайталанады.");
        internal static string Create => T("Create SFX", "Создать SFX", "SFX жасау");
        internal static string Extract => T("Extract files", "Распаковать файлы", "Файлдарды шығару");
        internal static string Select => T("Browse…", "Обзор…", "Шолу…");
        internal static string Cancel => T("Cancel", "Отмена", "Бас тарту");
        internal static string Password => T("Password", "Пароль", "Құпиясөз");
        internal static string Folder => T("Destination", "Куда распаковать", "Шығару орны");
        internal static string[] Destinations => new[] { T("Folder beside the EXE", "В папку рядом с EXE", "EXE жанындағы қалтаға"), T("Ask when opened", "Спросить при запуске", "Ашқанда сұрау"), T("New temporary folder", "В новую временную папку", "Жаңа уақытша қалтаға") };
        internal static string[] Collisions => new[] { T("Ask before replacing", "Спрашивать перед заменой", "Ауыстыру алдында сұрау"), T("Overwrite", "Перезаписывать", "Үстінен жазу"), T("Update older files only", "Обновлять только старые файлы", "Тек ескі файлдарды жаңарту") };
        internal static string Conflict => T("File already exists", "Если файл уже существует", "Файл бұрыннан бар болса");
        internal static string Run => T("Open after extraction (optional)", "Открыть после распаковки (необязательно)", "Шығарған соң ашу (міндетті емес)");
        internal static string Wait => T("Wait for the program to exit", "Дождаться завершения программы", "Бағдарламаның аяқталуын күту");
        internal static string Clean => T("Then delete the temporary folder", "Затем удалить временную папку", "Содан кейін уақытша қалтаны өшіру");
        internal static string ConfirmRun => T("Open this extracted file?", "Открыть распакованный файл?", "Шығарылған файлды ашу керек пе?");
        internal static string Replace => T("Replace this file?", "Заменить этот файл?", "Осы файл ауыстырылсын ба?");
        internal static string Complete => T("Extracted to", "Файлы распакованы в", "Файлдар шығарылған қалта");
        internal static string Merged => T("This file was skipped and will not be opened.", "Файл пропущен при распаковке. Запуск отменён.", "Бұл файл өткізіліп жіберілді және ашылмайды.");
        internal static string WaitStatus => T("Waiting for the program to exit…", "Ожидание завершения программы…", "Бағдарламаның аяқталуы күтілуде…");
    }
}
