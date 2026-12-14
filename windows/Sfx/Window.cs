// Общая компоновка мастера создания и окна распаковки. Обрабатывает системную
// тему, DPI, ход фоновой операции и безопасную отмену при закрытии окна.
using System;
using System.Drawing;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Zyl.Sfx
{
    internal class Window : Form
    {
        readonly FlowLayoutPanel rows = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown, WrapContents = false, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink };
        protected readonly Button Go = new Button(), Back = new Button();
        protected readonly Label Status = new Label { AutoEllipsis = true, Height = 22, Width = 420 };
        readonly TableLayoutPanel progressRow = new TableLayoutPanel { Width = 420, Height = 24, ColumnCount = 2, RowCount = 1, Visible = false };
        readonly ProgressBar bar = new ProgressBar { Height = 16, Anchor = AnchorStyles.Left | AnchorStyles.Right };
        readonly Label percent = new Label { AutoSize = false, Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleRight };
        CancellationTokenSource task;
        protected bool Busy => task != null;
        readonly bool? themeOverride;
        protected Window(string title, bool? darkOverride = null)
        {
            themeOverride = darkOverride;
            Text = title + " — Zyl";
            Font = SystemFonts.MessageBoxFont;
            AutoScaleMode = AutoScaleMode.Dpi;
            FormBorderStyle = FormBorderStyle.FixedDialog; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen;
            AutoSize = true; AutoSizeMode = AutoSizeMode.GrowAndShrink; Padding = new Padding(18);
            Icon = Icon.ExtractAssociatedIcon(Builder.Self); Controls.Add(rows);
            Go.Text = title; Back.Text = Texts.Cancel; AcceptButton = Go; CancelButton = Back;
            Back.Click += (s, e) => { if (Busy) task.Cancel(); else Close(); };
            FormClosing += (s, e) => { if (Busy) { task.Cancel(); e.Cancel = true; } };
        }
        protected void Row(Control c) { rows.Controls.Add(c); }
        protected void Caption(string label) { Row(new Label { Text = label, AutoSize = true, Margin = new Padding(0, 8, 0, 3) }); }
        protected void Actions()
        {
            progressRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            progressRow.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 52));
            progressRow.Controls.Add(bar, 0, 0);
            progressRow.Controls.Add(percent, 1, 0);
            Row(Status); Row(progressRow);
            var buttons = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.RightToLeft, Width = 420, WrapContents = false, Anchor = AnchorStyles.Right };
            foreach (var b in new[] { Back, Go }) { b.AutoSize = true; b.Padding = new Padding(12, 3, 12, 3); buttons.Controls.Add(b); }
            Row(buttons);
            NativeTheme.Attach(this, themeOverride);
        }
        protected async Task<bool> Work(Action<CancellationToken> action, bool measured = false)
        {
            task = new CancellationTokenSource();
            if (measured) { SetPercent(0); progressRow.Visible = true; }
            foreach (Control c in rows.Controls) if (c != progressRow && c != Status && !c.Contains(Back)) c.Enabled = false;
            Go.Enabled = false;
            try { await Task.Run(() => action(task.Token)); if (measured) { SetPercent(100); progressRow.Refresh(); } return true; }
            catch (OperationCanceledException) { return false; }
            catch (Exception e)
            {
                // Пул оборачивает ошибки работников; пользователю нужна причина
                // из конкретной записи, в том числе знакомое сообщение о пароле.
                if (e is AggregateException aggregate) e = aggregate.Flatten().InnerExceptions[0];
                // При закрытии недописанной записи SharpZipLib может заменить
                // исключение отмены ошибкой размера или CRC.
                if (e is OperationCanceledException ||
                    (task.IsCancellationRequested && e is ICSharpCode.SharpZipLib.Zip.ZipException)) return false;
                string message = e is ICSharpCode.SharpZipLib.Zip.ZipException
                    ? Texts.T("Check the password and archive integrity.", "Проверьте пароль и целостность архива.", "Құпиясөз бен архивтің бүтіндігін тексеріңіз.")
                    : e.Message;
                MessageBox.Show(this, message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                return false;
            }
            finally
            {
                foreach (Control c in rows.Controls) c.Enabled = true;
                Go.Enabled = true; progressRow.Visible = false; task.Dispose(); task = null;
            }
        }
        void SetPercent(int value)
        {
            bar.Value = value;
            percent.Text = value + " %";
        }

        protected void Report(string name, int value)
        {
            Invoke(new Action(() => { Status.Text = name; SetPercent(value); }));
        }
    }
}
