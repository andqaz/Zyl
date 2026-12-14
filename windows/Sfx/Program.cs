// Вход автономного EXE. Загружает встроенные библиотеки и открывает либо
// параметры создания по запросу Zyl, либо извлечение собственного архива.
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Windows.Forms;

namespace Zyl.Sfx
{
    internal static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            var self = Assembly.GetExecutingAssembly();
            AppDomain.CurrentDomain.AssemblyResolve += (s, e) =>
            {
                string resource = "lib." + new AssemblyName(e.Name).Name + ".dll";
                using (var lib = self.GetManifestResourceStream(resource))
                {
                    if (lib == null) return null;
                    using (var copy = new MemoryStream()) { lib.CopyTo(copy); return Assembly.Load(copy.ToArray()); }
                }
            };
            Application.EnableVisualStyles(); Application.SetCompatibleTextRenderingDefault(false);
            try
            {
                Package contents;
                using (var file = File.OpenRead(self.Location)) contents = Package.Read(file);
                if (contents != null) { Application.Run(new Receiver(contents)); return 0; }
                bool beside = args.Length == 4 && args[0] == "--archive-beside";
                bool convert = beside || (args.Length == 4 && args[0] == "--archive");
                if (!convert && (args.Length != 3 || args[0] != "--create")) throw new InvalidOperationException(Texts.T("Open Create archive in Zyl and choose SFX.", "Откройте создание архива в Zyl и выберите SFX.", "Zyl бағдарламасында архив жасау терезесін ашып, SFX таңдаңыз."));
                Texts.Language = args[1];
                using var source = new StreamReader(Console.OpenStandardInput(), new UTF8Encoding(false, true));
                string password = convert ? source.ReadLine() : "";
                var paths = source.ReadToEnd().Split(new[] { '\n' }, StringSplitOptions.RemoveEmptyEntries).Select(p => Path.GetFullPath(p.TrimEnd('\r'))).ToArray();
                if (paths.Length == 0) throw new InvalidDataException(Texts.Invalid);
                using var archive = convert && paths.Length == 1 ? new ArchiveInput(paths[0], password, uint.Parse(args[3])) : null;
                if (convert && archive == null) throw new InvalidDataException(Texts.Invalid);
                using (var author = new Author(paths, args[2] == "2" ? true : args[2] == "1" ? false : (bool?)null, archive, beside))
                    return author.ShowDialog() == DialogResult.OK ? 0 : 2;
            }
            catch (Exception e) { MessageBox.Show(e.Message, "Zyl SFX", MessageBoxButtons.OK, MessageBoxIcon.Error); return 1; }
        }
    }
}
