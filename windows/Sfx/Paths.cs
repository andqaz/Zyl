// Проверяет имена записей и физические каталоги до извлечения или запуска.
// Повторные точки обходятся только при удалении собственной временной папки.
using System;
using System.IO;
using System.Text.RegularExpressions;

namespace Zyl.Sfx
{
    internal static class Paths
    {
        static readonly Regex Device = new Regex(@"^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[0-9¹²³])(?:\.|$)", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        internal static string Validate(string name)
        {
            name = name.Replace('\\', '/');
            foreach (var part in name.Split('/'))
            {
                if (part.Length == 0 || part.EndsWith(".") || part.EndsWith(" ") ||
                    part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || Device.IsMatch(part))
                    throw new InvalidDataException(Texts.Invalid + " " + name);
            }
            return name;
        }

        internal static void NoLink(string path)
        {
            try
            {
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) throw new IOException(Texts.Link + " " + path);
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
        }

        internal static void EnsureDirectory(string path)
        {
            var parent = Directory.GetParent(path);
            if (parent != null) EnsureDirectory(parent.FullName);
            NoLink(path);
            Directory.CreateDirectory(path);
        }

        internal static void RemovePrivateTree(string path)
        {
            var attr = File.GetAttributes(path);
            if ((attr & FileAttributes.Directory) == 0) { File.Delete(path); return; }
            if ((attr & FileAttributes.ReparsePoint) == 0)
                foreach (var child in Directory.GetFileSystemEntries(path)) RemovePrivateTree(child);
            Directory.Delete(path);
        }
    }
}
