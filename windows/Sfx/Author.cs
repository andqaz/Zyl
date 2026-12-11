// Собирает параметры нового EXE из черновика Zyl. Файл для открытия
// выбирается среди исходников, затем сохраняется как относительное имя записи.
using System;
using System.IO;
using System.Windows.Forms;

namespace Zyl.Sfx
{
    internal sealed class Author : Window
    {
        readonly ComboBox dest = Choice(Texts.Destinations), policy = Choice(Texts.Collisions);
        readonly TextBox password = new TextBox { Width = 420, UseSystemPasswordChar = true };
        readonly TextBox confirmation = new TextBox { Width = 420, UseSystemPasswordChar = true };
        readonly TextBox folder = new TextBox { Width = 420 };
        readonly TextBox launch = new TextBox { Width = 303 };
        readonly CheckBox wait = new CheckBox { Text = Texts.Wait, AutoSize = true }, clean = new CheckBox { Text = Texts.Clean, AutoSize = true };
        static ComboBox Choice(string[] values)
        {
            var box = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 420, FlatStyle = FlatStyle.System };
            box.Items.AddRange(values); box.SelectedIndex = 0; return box;
        }

        internal Author(string[] roots, bool? dark, ArchiveInput archive, bool beside) : base(Texts.Create, dark)
        {
            string original = roots[0];
            if (archive != null)
            {
                Go.Enabled = false;
                password.Text = archive.Password;
                Shown += async (s, e) =>
                {
                    Status.Text = Texts.T("Reading archive…", "Чтение архива…", "Архив оқылуда…");
                    if (!await Work(t => roots = archive.Read(t))) { Close(); return; }
                    Status.Text = "";
                    Sync();
                };
            }
            Caption(Texts.Folder); Row(dest);
            Caption(Texts.T("Subfolder (default: EXE name)", "Имя папки (по умолчанию — имя EXE)", "Қалта атауы (әдепкіде EXE атауы)")); Row(folder);
            Caption(Texts.Conflict); Row(policy);
            Caption(Texts.Password + " (" + Texts.T("optional", "необязательно", "міндетті емес") + ")"); Row(password);
            Caption(Texts.T("Confirm password", "Подтвердите пароль", "Құпиясөзді растаңыз")); Row(confirmation);
            Caption(Texts.Run);
            var line = new FlowLayoutPanel { AutoSize = true, WrapContents = false };
            var browse = new Button { Text = Texts.Select, AutoSize = true }; line.Controls.Add(launch); line.Controls.Add(browse); Row(line);
            browse.Click += (s, e) =>
            {
                if (roots.Length == 0) return;
                using (var picker = new OpenFileDialog { InitialDirectory = Directory.Exists(roots[0]) ? roots[0] : Path.GetDirectoryName(roots[0]) })
                {
                    if (picker.ShowDialog(this) != DialogResult.OK) return;
                    try { launch.Text = Builder.MemberName(roots, picker.FileName); } catch (IOException ex) { MessageBox.Show(this, ex.Message, Text); }
                }
            };
            Row(wait); Row(clean);
            wait.CheckedChanged += (s, e) => Sync(); dest.SelectedIndexChanged += (s, e) => Sync(); launch.TextChanged += (s, e) => Sync();
            Go.Click += async (s, e) =>
            {
                if (!string.Equals(password.Text, confirmation.Text, StringComparison.Ordinal))
                {
                    MessageBox.Show(this, Texts.T("Passwords do not match.", "Пароли не совпадают.", "Құпиясөздер сәйкес келмейді."), Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
                    confirmation.SelectAll(); confirmation.Focus(); return;
                }
                string member = launch.Text.Trim();
                try
                {
                    if (member.Length != 0)
                    {
                        member = Paths.Validate(member);
                        bool found = Array.Exists(roots, root =>
                        {
                            string leaf = Path.GetFileName(root);
                            return File.Exists(root) ? member.Equals(leaf, StringComparison.OrdinalIgnoreCase) :
                                member.StartsWith(leaf + "/", StringComparison.OrdinalIgnoreCase) && File.Exists(Path.Combine(root, member.Substring(leaf.Length + 1)));
                        });
                        if (!found) throw new IOException(Texts.Outside);
                    }
                    string target = beside ? NextSibling(original) : ChooseOutput(original);
                    if (target == null) return;
                    if (string.Equals(target, original, StringComparison.OrdinalIgnoreCase)) throw new IOException(Texts.Outside);
                    var options = new Package
                    {
                        Destination = (Destination)dest.SelectedIndex,
                        Collision = (Collision)policy.SelectedIndex,
                        Folder = folder.Enabled && folder.Text.Trim().Length != 0 ? Paths.Validate(folder.Text.Trim()) : "",
                        Launch = member,
                        Wait = wait.Checked,
                        Clean = clean.Checked
                    };
                    string secret = password.Text;
                    if (await Work(t => Builder.Create(roots, target, options, secret, Report, t, allowReplace: !beside), measured: true)) { DialogResult = DialogResult.OK; Close(); }
                    else Sync();
                }
                catch (Exception ex) { MessageBox.Show(this, ex.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error); }
            };
            Actions(); Sync();
        }
        static string NextSibling(string zip)
        {
            string name = Path.Combine(Path.GetDirectoryName(zip), Path.GetFileNameWithoutExtension(zip));
            string candidate = name + ".exe";
            for (int copy = 2; File.Exists(candidate) || Directory.Exists(candidate); copy++)
                candidate = name + " (" + copy + ").exe";
            return candidate;
        }

        string ChooseOutput(string original)
        {
            using (var save = new SaveFileDialog
            {
                Filter = "Windows SFX (*.exe)|*.exe",
                DefaultExt = "exe",
                AddExtension = true,
                InitialDirectory = Path.GetDirectoryName(original),
                FileName = Path.GetFileNameWithoutExtension(original) + ".exe"
            })
            {
                return save.ShowDialog(this) == DialogResult.OK ? save.FileName : null;
            }
        }

        void Sync()
        {
            folder.Enabled = dest.SelectedIndex == (int)Destination.Beside;
            wait.Enabled = launch.Text.EndsWith(".exe", StringComparison.OrdinalIgnoreCase);
            if (!wait.Enabled) wait.Checked = false;
            clean.Enabled = wait.Checked && dest.SelectedIndex == (int)Destination.Temporary;
            if (!clean.Enabled) clean.Checked = false;
        }
    }
}
