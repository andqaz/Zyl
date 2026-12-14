// Управляет извлечением, решением конфликтов и открытием выбранного файла.
// Автоочистка относится исключительно к созданной для этого запуска папке.
using System;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Zyl.Sfx
{
    internal sealed class Receiver : Window
    {
        readonly Package config;
        readonly TextBox password = new TextBox { Width = 420, UseSystemPasswordChar = true };
        readonly TextBox target = new TextBox { Width = 320 };
        readonly string privateFolder;
        internal Receiver(Package config) : base(Texts.Extract)
        {
            this.config = config;
            string beside = Path.Combine(Path.GetDirectoryName(Builder.Self), config.Folder.Length == 0 ? Path.GetFileNameWithoutExtension(Builder.Self) : config.Folder);
            privateFolder = Path.Combine(Path.GetTempPath(), "Zyl-" + Guid.NewGuid().ToString("N"));
            target.Text = config.Destination == Destination.Temporary ? privateFolder : beside;
            target.ReadOnly = config.Destination != Destination.Choose;
            Caption(Texts.Folder);
            var line = new FlowLayoutPanel { AutoSize = true, WrapContents = false };
            line.Controls.Add(target);
            if (config.Destination == Destination.Choose)
            {
                var choose = new Button { Text = Texts.Select, AutoSize = true };
                choose.Click += (s, e) => Choose(); line.Controls.Add(choose);
            }
            else target.Width = 420;
            Row(line);
            if (config.Password) { Caption(Texts.Password); Row(password); }
            if (config.Launch.Length > 0) { Caption(Texts.Run); Row(new Label { Text = config.Launch, AutoEllipsis = true, Width = 420 }); }
            Go.Click += async (s, e) => await Start();
            Actions();
            Shown += async (s, e) =>
            {
                if (config.Password) { password.Focus(); return; }
                if (config.Destination != Destination.Choose) await Start();
            };
        }
        bool Choose()
        {
            using (var picker = new FolderBrowserDialog { Description = Texts.Folder, SelectedPath = Directory.Exists(target.Text) ? target.Text : Path.GetDirectoryName(Builder.Self) })
            {
                if (picker.ShowDialog(this) != DialogResult.OK) return false;
                target.Text = picker.SelectedPath; return true;
            }
        }

        async Task Start()
        {
            if (Busy) return;
            string dest;
            try { dest = Path.GetFullPath(target.Text); } catch (Exception e) { MessageBox.Show(this, e.Message, Text); return; }
            string secret = password.Text, run = null;
            bool completed = await Work(t =>
            {
                run = Extractor.Extract(Builder.Self, config, dest, secret, path =>
                {
                    var answer = (DialogResult)Invoke(new Func<DialogResult>(() =>
                        MessageBox.Show(this, Texts.Replace + Environment.NewLine + path, Text, MessageBoxButtons.YesNoCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2)));
                    if (answer == DialogResult.Cancel) throw new OperationCanceledException();
                    return answer == DialogResult.Yes;
                }, Report, t);
            }, measured: true);
            if (!completed)
            {
                if (config.Clean && Directory.Exists(privateFolder))
                {
                    try { Paths.RemovePrivateTree(privateFolder); }
                    catch (IOException e) { MessageBox.Show(this, e.Message, Text); }
                }
                password.SelectAll(); password.Focus(); return;
            }
            try
            {
                if (config.Launch.Length != 0 && run == null) { MessageBox.Show(this, Texts.Merged, Text); }
                bool opened = false;
                if (run != null && MessageBox.Show(this, Texts.ConfirmRun + Environment.NewLine + run, Text, MessageBoxButtons.YesNo,
                            MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) == DialogResult.Yes)
                {
                    Paths.EnsureDirectory(Path.GetDirectoryName(run));
                    Paths.NoLink(run);
                    bool executable = Path.GetExtension(run).Equals(".exe", StringComparison.OrdinalIgnoreCase);
                    using (var proc = Process.Start(new ProcessStartInfo(run) { WorkingDirectory = Path.GetDirectoryName(run), UseShellExecute = !executable }))
                    {
                        opened = true;
                        if (config.Wait && executable && proc != null)
                        {
                            Status.Text = Texts.WaitStatus;
                            if (!await Work(t => { while (!proc.WaitForExit(150)) t.ThrowIfCancellationRequested(); })) return;
                            if (config.Clean && dest == privateFolder) Paths.RemovePrivateTree(privateFolder);
                        }
                    }
                }
                if (!opened && config.Clean && Directory.Exists(privateFolder)) Paths.RemovePrivateTree(privateFolder);
                Close();
            }
            catch (Exception e) { MessageBox.Show(this, e.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error); }
        }
    }
}
