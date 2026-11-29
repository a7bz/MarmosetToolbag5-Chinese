// Marmoset Toolbag 5 简体中文语言包 — 安装/卸载程序
//
// 编译（无需联网、无需 NuGet，使用系统内置 .NET Framework 编译器）：
//   csc.exe /target:winexe /platform:anycpu /optimize+ /langversion:7.3 ^
//           /win32manifest:installer\app.manifest /win32icon:installer\app.ico ^
//           /resource:dist\Toolbag5ChineseLauncher.exe,Toolbag5ChineseLauncher.exe ^
//           /resource:dist\Toolbag5ChineseRuntime.dll,Toolbag5ChineseRuntime.dll ^
//           /resource:dist\Toolbag5Chinese.dat,Toolbag5Chinese.dat ^
//           /out:"dist\Toolbag5_汉化补丁.exe" installer\Setup.cs
//
// 设计要点
//   * 语言包只向安装目录新增三个文件：启动器、运行时 DLL、语言数据。
//     toolbag.exe 与 data\text\english.txt 一个字节都不写。
//   * 三个文件以嵌入资源形式打包，安装包独立可用。
//   * 卸载按状态文件删除新增文件；安装前若有同名文件则原样还原。
//   * 写入 Program Files 需要管理员权限，清单已声明 requireAdministrator。

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

namespace Toolbag5Chinese
{
    internal static class Program
    {
        internal const string AppTitle = "Marmoset Toolbag 5 简体中文语言包";
        internal const string Version = "1.0.0";
        internal const string SupportedBuild = "5.0.3.2（build 5032）";
        internal const string UninstallKey = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Toolbag5_SimplifiedChinese";

        // /dir=… 显式指定安装目录（静默部署与自动化测试用）。
        internal static string OverrideDir;

        // 补丁只新增这几个文件，toolbag.exe / english.txt 都保持原样。
        internal const string LauncherExe = "Toolbag5ChineseLauncher.exe";
        internal const string RuntimeDll = "Toolbag5ChineseRuntime.dll";
        internal const string DataFile = "Toolbag5Chinese.dat";
        internal const string StateFile = "chinese_patch.json";
        internal const string BackupDir = "chinese_patch_backup";

        [STAThread]
        private static void Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool silent = false, uninstall = false;
            foreach (string a in args)
            {
                if (a.Equals("/S", StringComparison.OrdinalIgnoreCase) ||
                    a.Equals("--silent", StringComparison.OrdinalIgnoreCase)) silent = true;
                if (a.Equals("/uninstall", StringComparison.OrdinalIgnoreCase) ||
                    a.Equals("--uninstall", StringComparison.OrdinalIgnoreCase)) uninstall = true;
                if (a.StartsWith("/dir=", StringComparison.OrdinalIgnoreCase) ||
                    a.StartsWith("--dir=", StringComparison.OrdinalIgnoreCase))
                {
                    int eq = a.IndexOf('=');
                    OverrideDir = a.Substring(eq + 1).Trim().Trim('"');
                }
            }

            try
            {
                Trace.Reset();
                Trace.Write($"=== start v{Version} args=[{string.Join(" ", args)}] " +
                          $"silent={silent} uninstall={uninstall} ===");
                Trace.Write("install dir detected: " + (Util.FindInstallDir() ?? "<none>"));
                if (uninstall) Application.Run(new UninstallForm(silent));
                else Application.Run(new InstallForm(silent));
                Trace.Write("=== exit ===");
            }
            catch (Exception ex)
            {
                Trace.Write("FATAL: " + ex);
                if (!silent)
                    MessageBox.Show("程序发生错误：\r\n\r\n" + ex.Message, AppTitle,
                        MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        }
    }

    internal static class Trace
    {
        private static readonly object Gate = new object();
        public static string Path_
        {
            get
            {
                return System.IO.Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                    "Toolbag5Chinese", "setup.log");
            }
        }

        public static void Write(string message)
        {
            try
            {
                lock (Gate)
                {
                    string dir = System.IO.Path.GetDirectoryName(Path_);
                    if (!Directory.Exists(dir)) Directory.CreateDirectory(dir);
                    File.AppendAllText(Path_,
                        DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + "  " + message + "\r\n",
                        new UTF8Encoding(false));
                }
            }
            catch { }
        }

        public static void Reset()
        {
            try
            {
                if (File.Exists(Path_)) File.Delete(Path_);
            }
            catch { }
        }
    }

    // ============================================================ util

    internal static class Util
    {
        /// <summary>Find the Toolbag 5 install directory from the uninstall registry key.</summary>
        public static string FindInstallDir()
        {
            string[] roots =
            {
                @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall",
                @"SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall",
            };
            foreach (RegistryKey hive in new[] { Registry.LocalMachine, Registry.CurrentUser })
            {
                foreach (string root in roots)
                {
                    try
                    {
                        using (RegistryKey k = hive.OpenSubKey(root + @"\MSET_Toolbag5"))
                        {
                            if (k == null) continue;
                            string fromUninstall = k.GetValue("UninstallString") as string;
                            if (!string.IsNullOrEmpty(fromUninstall))
                            {
                                string dir = Path.GetDirectoryName(fromUninstall.Trim('"'));
                                if (IsInstallDir(dir)) return dir;
                            }
                            string loc = k.GetValue("InstallLocation") as string;
                            if (IsInstallDir(loc)) return loc;
                        }
                    }
                    catch { }
                }
            }
            foreach (string drive in new[] { "C:", "D:", "E:", "F:", "G:" })
            {
                string guess = drive + @"\Program Files\Marmoset\Toolbag 5";
                if (IsInstallDir(guess)) return guess;
            }
            return null;
        }

        public static bool IsInstallDir(string dir)
        {
            if (string.IsNullOrEmpty(dir)) return false;
            try
            {
                return File.Exists(Path.Combine(dir, "toolbag.exe"));
            }
            catch { return false; }
        }

        public static bool ToolbagRunning()
        {
            try { return Process.GetProcessesByName("toolbag").Length > 0; }
            catch { return false; }
        }

        public static void KillToolbag()
        {
            foreach (Process p in Process.GetProcessesByName("toolbag"))
            {
                try { p.Kill(); p.WaitForExit(10000); } catch { }
            }
        }

        public static string ExePath { get { return Application.ExecutablePath; } }

        /// <summary>安装器自己保留卸载程序的目录（与游戏无关）。</summary>
        public static string DataDir
        {
            get
            {
                return Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                    "Toolbag5Chinese");
            }
        }
    }

    // ============================================================ theme

    internal static class Theme
    {
        public static readonly Color Bg = Color.FromArgb(24, 26, 30);
        public static readonly Color Card = Color.FromArgb(32, 35, 41);
        public static readonly Color CardHi = Color.FromArgb(40, 44, 51);
        public static readonly Color Line = Color.FromArgb(58, 63, 72);
        public static readonly Color Text = Color.FromArgb(232, 235, 240);
        public static readonly Color Dim = Color.FromArgb(150, 157, 168);
        public static readonly Color Accent = Color.FromArgb(88, 166, 255);
        public static readonly Color AccentHi = Color.FromArgb(116, 184, 255);
        public static readonly Color Ok = Color.FromArgb(74, 201, 138);
        public static readonly Color Warn = Color.FromArgb(240, 178, 74);
        public static readonly Color Err = Color.FromArgb(238, 110, 110);

        public static Font Ui(float size, FontStyle style = FontStyle.Regular)
        {
            string[] prefer = { "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI" };
            foreach (string name in prefer)
            {
                try
                {
                    var f = new Font(name, size, style);
                    if (f.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) return f;
                    f.Dispose();
                }
                catch { }
            }
            return new Font(FontFamily.GenericSansSerif, size, style);
        }
    }

    internal static class Draw
    {
        public static GraphicsPath Rounded(Rectangle r, int radius)
        {
            var path = new GraphicsPath();
            if (r.Width <= 0 || r.Height <= 0) return path;
            int d = Math.Max(1, Math.Min(radius * 2, Math.Min(r.Width, r.Height)));
            path.AddArc(r.X, r.Y, d, d, 180, 90);
            path.AddArc(r.Right - d, r.Y, d, d, 270, 90);
            path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
            path.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }
    }

    internal sealed class FlatButton : Button
    {
        public bool Primary;
        private bool _hover;

        public FlatButton()
        {
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer |
                     ControlStyles.ResizeRedraw | ControlStyles.UserPaint, true);
            FlatStyle = FlatStyle.Flat;
            FlatAppearance.BorderSize = 0;
            Cursor = Cursors.Hand;
            Height = 38;
            Font = Theme.Ui(9.5f);
        }

        protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { _hover = false; Invalidate(); base.OnMouseLeave(e); }

        protected override void OnPaint(PaintEventArgs e)
        {
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Color fill = Primary ? (_hover ? Theme.AccentHi : Theme.Accent)
                                 : (_hover ? Theme.CardHi : Theme.Card);
            Color text = Primary ? Color.FromArgb(16, 18, 22) : Theme.Text;
            if (!Enabled) { fill = Theme.Card; text = Theme.Dim; }
            using (var path = Draw.Rounded(new Rectangle(0, 0, Width - 1, Height - 1), 6))
            using (var b = new SolidBrush(fill))
            {
                g.FillPath(b, path);
                if (!Primary) using (var p = new Pen(Theme.Line)) g.DrawPath(p, path);
            }
            TextRenderer.DrawText(g, Text, Font, ClientRectangle, text,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter |
                TextFormatFlags.NoPrefix);
        }
    }

    internal sealed class ProgressBar2 : Control
    {
        private int _value;
        public int Value
        {
            get { return _value; }
            set { _value = Math.Max(0, Math.Min(100, value)); Invalidate(); }
        }

        public ProgressBar2()
        {
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer |
                     ControlStyles.ResizeRedraw | ControlStyles.UserPaint, true);
            Height = 8;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var path = Draw.Rounded(new Rectangle(0, 0, Width - 1, Height - 1), Height / 2))
            using (var b = new SolidBrush(Theme.Card)) g.FillPath(b, path);
            if (_value <= 0) return;
            int w = Math.Max(Height, Width * _value / 100);
            using (var path = Draw.Rounded(new Rectangle(0, 0, w - 1, Height - 1), Height / 2))
            using (var b = new SolidBrush(Theme.Accent)) g.FillPath(b, path);
        }
    }

    // ============================================================ base form

    internal abstract class BaseForm : Form
    {
        protected readonly Label Head = new Label();
        protected readonly Label Sub = new Label();

        protected BaseForm()
        {
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Theme.Bg;
            ForeColor = Theme.Text;
            Font = Theme.Ui(9.5f);
            ClientSize = new Size(620, 452);
            Text = Program.AppTitle;
            Icon = LoadOwnIcon();

            Head.AutoSize = false;
            Head.SetBounds(28, 22, 564, 30);
            Head.Font = Theme.Ui(15f, FontStyle.Bold);
            Head.ForeColor = Theme.Text;
            Head.BackColor = Color.Transparent;
            Head.Text = Program.AppTitle;

            Sub.AutoSize = false;
            Sub.SetBounds(30, 58, 564, 22);
            Sub.Font = Theme.Ui(9f);
            Sub.ForeColor = Theme.Dim;
            Sub.BackColor = Color.Transparent;
            Sub.Text = "为 Marmoset Toolbag 5 安装简体中文界面与提示文本";

            Controls.Add(Head);
            Controls.Add(Sub);
        }

        private static Icon LoadOwnIcon()
        {
            try
            {
                Icon i = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
                if (i != null) return i;
            }
            catch { }
            return null;
        }

        protected static Label MakeLabel(string text, int x, int y, int w, int h, float size,
                                         Color color, FontStyle style = FontStyle.Regular)
        {
            var l = new Label();
            l.AutoSize = false;
            l.SetBounds(x, y, w, h);
            l.Text = text;
            l.Font = Theme.Ui(size, style);
            l.ForeColor = color;
            l.BackColor = Color.Transparent;
            return l;
        }

        protected void SetStatus(string text, Color color)
        {
            if (InvokeRequired) { BeginInvoke(new Action(() => SetStatus(text, color))); return; }
            Sub.Text = text;
            Sub.ForeColor = color;
        }

        /// <summary>Whether this instance runs unattended (/S).</summary>
        protected abstract bool Silent { get; }

        /// <summary>
        /// Ask a yes/no question.  Unattended runs have nobody to answer, so the decision is
        /// logged and the safe default returned.  A silent install must never block on a
        /// modal dialog, which is invisible and looks like a hang.
        /// </summary>
        protected bool Confirm(string message, bool safeDefault)
        {
            Trace.Write("CONFIRM: " + message.Replace("\r\n", " | "));
            if (Silent) return safeDefault;
            return MessageBox.Show(this, message, Program.AppTitle,
                MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes;
        }

        /// <summary>Report an error; in unattended mode it only goes to the log.</summary>
        protected void Fail(string message)
        {
            Trace.Write("FAIL: " + message.Replace("\r\n", " | "));
            if (!Silent)
                MessageBox.Show(this, message, Program.AppTitle,
                    MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
    }

    // ============================================================ install

    internal sealed class InstallForm : BaseForm
    {
        private readonly bool _silent;
        private readonly TextBox _path = new TextBox();
        private readonly FlatButton _browse = new FlatButton();
        private readonly FlatButton _install = new FlatButton();
        private readonly FlatButton _close = new FlatButton();
        private readonly CheckBox _launch = new CheckBox();
        private readonly ProgressBar2 _bar = new ProgressBar2();
        private readonly Label _log = new Label();
        private readonly Panel _card = new Panel();
        private bool _busy;

        protected override bool Silent { get { return _silent; } }

        public InstallForm(bool silent)
        {
            _silent = silent;
            Text = Program.AppTitle + "  v" + Program.Version;
            Sub.Text = "适用于 Marmoset Toolbag " + Program.SupportedBuild + " · 不修改原程序文件";

            _card.SetBounds(28, 92, 564, 152);
            _card.BackColor = Theme.Card;
            _card.Paint += (s, e) =>
            {
                using (var p = new Pen(Theme.Line))
                    e.Graphics.DrawRectangle(p, 0, 0, _card.Width - 1, _card.Height - 1);
            };
            Controls.Add(_card);

            _card.Controls.Add(MakeLabel("Toolbag 5 安装目录", 18, 14, 300, 20, 9f, Theme.Dim));

            _path.SetBounds(18, 38, 448, 26);
            _path.BackColor = Theme.CardHi;
            _path.ForeColor = Theme.Text;
            _path.BorderStyle = BorderStyle.FixedSingle;
            _path.Font = Theme.Ui(9.5f);
            _card.Controls.Add(_path);

            _browse.Text = "浏览…";
            _browse.SetBounds(474, 37, 72, 28);
            _browse.Height = 28;
            _browse.Font = Theme.Ui(9f);
            _browse.Click += (s, e) => Browse();
            _card.Controls.Add(_browse);

            _card.Controls.Add(MakeLabel("本语言包包含", 18, 74, 200, 20, 9f, Theme.Dim));
            _card.Controls.Add(MakeLabel(
                "• 菜单、面板标题、按钮与选项标签汉化\r\n" +
                "• 工具提示与说明文字汉化\r\n" +
                "• 不修改 toolbag.exe，卸载即恢复英文",
                18, 96, 528, 48, 8.8f, Theme.Text));

            _launch.SetBounds(28, 258, 340, 24);
            _launch.Text = "安装完成后启动 Toolbag";
            _launch.ForeColor = Theme.Text;
            _launch.BackColor = Color.Transparent;
            _launch.FlatStyle = FlatStyle.Flat;
            _launch.Checked = true;
            Controls.Add(_launch);

            _bar.SetBounds(28, 296, 564, 8);
            Controls.Add(_bar);

            _log.AutoSize = false;
            _log.SetBounds(28, 310, 564, 34);
            _log.Font = Theme.Ui(8.8f);
            _log.ForeColor = Theme.Dim;
            _log.BackColor = Color.Transparent;
            Controls.Add(_log);

            _install.Text = "开始安装";
            _install.Primary = true;
            _install.SetBounds(376, 370, 100, 38);
            _install.Click += (s, e) => DoInstall();
            Controls.Add(_install);

            _close.Text = "退出";
            _close.SetBounds(492, 370, 100, 38);
            _close.Click += (s, e) => Close();
            Controls.Add(_close);

            string found = Program.OverrideDir ?? Util.FindInstallDir();
            if (found != null) _path.Text = found;
            else SetStatus("未检测到 Toolbag 5，请手动选择安装目录", Theme.Warn);

            if (_silent)
            {
                Opacity = 0;
                ShowInTaskbar = false;
                Shown += (s, e) => { _launch.Checked = false; DoInstall(); };
            }
        }

        private void Browse()
        {
            using (var d = new FolderBrowserDialog())
            {
                d.Description = "请选择 Marmoset Toolbag 5 安装目录（其中包含 toolbag.exe）";
                if (Directory.Exists(_path.Text)) d.SelectedPath = _path.Text;
                if (d.ShowDialog(this) == DialogResult.OK) _path.Text = d.SelectedPath;
            }
        }

        private void Log(string s)
        {
            if (InvokeRequired) { BeginInvoke(new Action(() => Log(s))); return; }
            _log.Text = s;
        }

        private void DoInstall()
        {
            if (_busy) return;
            string dir = _path.Text.Trim().Trim('"');
            if (!Util.IsInstallDir(dir))
            {
                Fail("所选目录中没有找到 toolbag.exe。\r\n请选择正确的 Marmoset Toolbag 5 安装目录。");
                if (_silent) Close();
                return;
            }
            if (Util.ToolbagRunning())
            {
                if (!Confirm("Toolbag 正在运行，需要先关闭才能安装。\r\n\r\n是否立即关闭？", true))
                    return;
                Util.KillToolbag();
                Thread.Sleep(1500);
            }

            _busy = true;
            _install.Enabled = false;
            _browse.Enabled = false;
            _path.Enabled = false;

            var t = new Thread(() => InstallWorker(dir));
            t.IsBackground = true;
            t.Start();
        }

        private void InstallWorker(string dir)
        {
            try
            {
                Trace.Write("install start, dir=" + dir);
                SetProgress(10, "正在检查安装目录…");

                if (!File.Exists(Path.Combine(dir, "toolbag.exe")) ||
                    !File.Exists(Path.Combine(dir, "data", "text", "english.txt")))
                {
                    Fail("安装目录不完整：需要 toolbag.exe 与 data\\text\\english.txt。");
                    FinishAbort();
                    return;
                }

                SetProgress(35, "正在写入汉化文件…");
                PatchInstall.Install(dir);
                Trace.Write("payload files written");

                SetProgress(70, "正在创建快捷方式…");
                try
                {
                    PatchInstall.CreateShortcut(dir);
                }
                catch (Exception ex)
                {
                    Trace.Write("shortcut failed: " + ex.Message);
                }

                SetProgress(85, "正在注册卸载信息…");
                RegistryWriter.Register(dir);

                int names = PatchInstall.Names.Length;
                SetProgress(100, "安装完成");
                SetStatus("汉化安装完成", Theme.Ok);
                Log("完成：新增 " + names + " 个文件，原程序未做任何改动");
                Trace.Write("install success: files=" + names);

                if (InvokeRequired) BeginInvoke(new Action(AfterInstall));
                else AfterInstall();
            }
            catch (Exception ex)
            {
                Trace.Write("EXCEPTION: " + ex);
                SetProgress(0, "");
                SetStatus("安装失败", Theme.Err);
                Fail("安装过程中出现错误：\r\n\r\n" + ex.Message);
                FinishAbort();
            }
        }

        private void AfterInstall()
        {
            _busy = false;
            _install.Enabled = true;
            _browse.Enabled = true;
            _path.Enabled = true;
            _install.Text = "重新安装";
            _close.Text = "完成";

            bool launch = _launch.Checked;
            if (_silent) { Close(); return; }

            MessageBox.Show(this,
                "汉化安装完成。\r\n\r\n" +
                "• 原程序文件未被修改，卸载后即恢复英文\r\n" +
                "• 请用桌面上的「Toolbag 5 中文版」启动；\r\n" +
                "  直接双击 toolbag.exe 仍然是英文界面\r\n" +
                "• 卸载方式：在「设置 → 应用」中找到本语言包并卸载，\r\n" +
                "  或再次运行本程序并选择「卸载汉化」",
                Program.AppTitle, MessageBoxButtons.OK, MessageBoxIcon.Information);

            if (launch)
            {
                try { Process.Start(Path.Combine(_path.Text.Trim(), Program.LauncherExe)); } catch { }
            }
            Close();
        }

        private void FinishAbort()
        {
            if (InvokeRequired) { BeginInvoke(new Action(FinishAbort)); return; }
            _busy = false;
            // An unattended run has no user to dismiss the window, so it must terminate or it
            // would linger invisibly forever.
            if (_silent) { Close(); return; }
            _install.Enabled = true;
            _browse.Enabled = true;
            _path.Enabled = true;
        }

        private void SetProgress(int value, string message)
        {
            if (InvokeRequired) { BeginInvoke(new Action(() => SetProgress(value, message))); return; }
            _bar.Value = value;
            if (!string.IsNullOrEmpty(message)) Log(message);
        }
    }

    // ============================================================ install state

    /// <summary>
    /// 一条安装记录：补丁新增了哪个文件、目标目录里原本有没有同名文件。
    /// 卸载时按记录删除（或还原），所以完全不需要备份 toolbag.exe / english.txt。
    /// </summary>
    internal sealed class StateRecord
    {
        public string Name;
        public bool Existed;
    }

    /// <summary>
    /// 补丁文件管理：只做「新增三个文件 + 状态文件」和「按状态删除/还原」。
    /// 设计原则与原版 exe 完全隔离：这里没有任何写 toolbag.exe 的代码路径。
    /// </summary>
    internal static class PatchInstall
    {
        public static readonly string[] Names =
        {
            Program.LauncherExe, Program.RuntimeDll, Program.DataFile,
        };

        public static string BackupDirOf(string target)
        {
            return Path.Combine(target, Program.BackupDir);
        }

        public static string StatePath(string target)
        {
            return Path.Combine(target, Program.StateFile);
        }

        public static bool IsInstalled(string dir)
        {
            return !string.IsNullOrEmpty(dir) && File.Exists(StatePath(dir));
        }

        /// <summary>安装目录优先从参数/注册表找，找不到再看状态文件。</summary>
        public static string FindInstalled(string explicitDir)
        {
            if (IsInstalled(explicitDir)) return explicitDir;
            string guess = Util.FindInstallDir();
            if (IsInstalled(guess)) return guess;

            // 状态文件也记录过目录；安装信息里保留一份，便于移动过注册表项的情况。
            string info = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                "Toolbag5Chinese", "install.txt");
            if (File.Exists(info))
            {
                foreach (string line in File.ReadAllLines(info))
                {
                    if (!line.StartsWith("dir=", StringComparison.Ordinal)) continue;
                    string d = line.Substring(4).Trim();
                    if (IsInstalled(d)) return d;
                }
            }
            return null;
        }

        public static void Install(string target)
        {
            string source = ExtractPayload();
            foreach (string name in Names)
            {
                if (!File.Exists(Path.Combine(source, name)))
                    throw new InvalidOperationException(
                        "安装包不完整，缺少 " + name + "。请重新下载。");
            }

            // 已有安装记录则先清理，避免同名文件残留
            if (File.Exists(StatePath(target))) Uninstall(target, true);

            string backup = BackupDirOf(target);
            Directory.CreateDirectory(backup);

            var records = new List<StateRecord>();
            foreach (string name in Names)
            {
                string dest = Path.Combine(target, name);
                bool existed = File.Exists(dest);
                if (existed) File.Copy(dest, Path.Combine(backup, name), true);
                File.Copy(Path.Combine(source, name), dest, true);
                records.Add(new StateRecord { Name = name, Existed = existed });
                Trace.Write("wrote " + name);
            }

            SaveState(target, records);

            // 留下安装记录，便于 Portable 与安装包互相识别。
            try
            {
                Directory.CreateDirectory(Util.DataDir);
                File.WriteAllText(Path.Combine(Util.DataDir, "install.txt"),
                    "dir=" + target + "\r\nversion=" + Program.Version + "\r\n",
                    new UTF8Encoding(false));
            }
            catch { }
        }

        /// <summary>按状态文件删除补丁文件；安装前已存在的同名文件会还原。</summary>
        public static void Uninstall(string target, bool quiet = false)
        {
            string backup = BackupDirOf(target);
            List<StateRecord> records = LoadState(target);

            if (records.Count == 0)
            {
                // 没有状态文件时按固定文件名清理，只删我们自己的文件。
                foreach (string name in Names)
                {
                    string dest = Path.Combine(target, name);
                    try
                    {
                        if (File.Exists(dest)) File.Delete(dest);
                        if (!quiet) Trace.Write("removed " + name);
                    }
                    catch (Exception ex) { Trace.Write("remove failed " + name + ": " + ex.Message); }
                }
            }
            else
            {
                foreach (StateRecord rec in records)
                {
                    string dest = Path.Combine(target, rec.Name);
                    string saved = Path.Combine(backup, rec.Name);
                    try
                    {
                        if (rec.Existed && File.Exists(saved)) File.Copy(saved, dest, true);
                        else if (File.Exists(dest)) File.Delete(dest);
                        if (!quiet) Trace.Write("cleaned " + rec.Name);
                    }
                    catch (Exception ex) { Trace.Write("cleanup failed " + rec.Name + ": " + ex.Message); }
                }
            }

            TryDeleteDirectory(backup);
            TryDelete(StatePath(target));
        }

        public static void CreateShortcut(string target)
        {
            string link = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                "Toolbag 5 中文版.lnk");
            string exe = Path.Combine(target, Program.LauncherExe);

            Type shellType = Type.GetTypeFromProgID("WScript.Shell");
            if (shellType == null) return;
            object shell = Activator.CreateInstance(shellType);
            object shortcut = shellType.InvokeMember("CreateShortcut",
                BindingFlags.InvokeMethod, null, shell, new object[] { link });

            Type sc = shortcut.GetType();
            sc.InvokeMember("TargetPath", BindingFlags.SetProperty, null, shortcut, new object[] { exe });
            sc.InvokeMember("WorkingDirectory", BindingFlags.SetProperty, null, shortcut,
                new object[] { target });
            sc.InvokeMember("IconLocation", BindingFlags.SetProperty, null, shortcut,
                new object[] { Path.Combine(target, "toolbag.exe") + ",0" });
            sc.InvokeMember("Description", BindingFlags.SetProperty, null, shortcut,
                new object[] { "Marmoset Toolbag 5（简体中文界面）" });
            sc.InvokeMember("Save", BindingFlags.InvokeMethod, null, shortcut, null);
        }

        public static void RemoveShortcut()
        {
            TryDelete(Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                "Toolbag 5 中文版.lnk"));
        }

        /// <summary>
        /// 安装包把三个文件作为嵌入资源带在自身里，运行时解到临时目录。
        /// 找不到嵌入资源（开发期直接编译运行）时退回读取程序所在目录。
        /// </summary>
        public static string ExtractPayload()
        {
            Assembly asm = Assembly.GetExecutingAssembly();
            bool embedded = true;
            foreach (string n in Names)
            {
                if (asm.GetManifestResourceInfo(n) == null) { embedded = false; break; }
            }
            if (!embedded) return Path.GetDirectoryName(asm.Location);

            string dir = Path.Combine(Path.GetTempPath(),
                "Toolbag5ChineseSetup_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            foreach (string n in Names)
            {
                using (Stream s = asm.GetManifestResourceStream(n))
                {
                    if (s == null) throw new InvalidOperationException("安装包缺少资源：" + n);
                    using (FileStream f = File.Create(Path.Combine(dir, n))) s.CopyTo(f);
                }
            }
            AppDomain.CurrentDomain.ProcessExit += delegate { TryDeleteDirectory(dir); };
            return dir;
        }

        private static void SaveState(string target, List<StateRecord> records)
        {
            var sb = new StringBuilder();
            sb.Append("{\n  \"version\": 1,\n  \"target\": \"").Append(Escape(target)).Append("\",\n");
            sb.Append("  \"files\": [\n");
            for (int i = 0; i < records.Count; i++)
            {
                StateRecord r = records[i];
                sb.Append("    {\"name\": \"").Append(Escape(r.Name))
                  .Append("\", \"existed\": ").Append(r.Existed ? "true" : "false").Append("}");
                if (i + 1 < records.Count) sb.Append(',');
                sb.Append('\n');
            }
            sb.Append("  ]\n}\n");
            File.WriteAllText(StatePath(target), sb.ToString(), new UTF8Encoding(false));
        }

        private static List<StateRecord> LoadState(string target)
        {
            var list = new List<StateRecord>();
            string path = StatePath(target);
            if (!File.Exists(path)) return list;
            foreach (string line in File.ReadAllLines(path, Encoding.UTF8))
            {
                string t = line.Trim();
                if (!t.StartsWith("{\"name\"", StringComparison.Ordinal)) continue;
                string name = ReadJsonString(t, "\"name\": \"");
                if (!string.IsNullOrEmpty(name))
                    list.Add(new StateRecord { Name = name, Existed = t.Contains("\"existed\": true") });
            }
            return list;
        }

        private static string ReadJsonString(string line, string marker)
        {
            int i = line.IndexOf(marker, StringComparison.Ordinal);
            if (i < 0) return null;
            i += marker.Length;
            var sb = new StringBuilder();
            while (i < line.Length && line[i] != '"')
            {
                if (line[i] == '\\' && i + 1 < line.Length)
                {
                    i++;
                    switch (line[i])
                    {
                        case 'n': sb.Append('\n'); break;
                        case 't': sb.Append('\t'); break;
                        case 'r': sb.Append('\r'); break;
                        default: sb.Append(line[i]); break;
                    }
                }
                else sb.Append(line[i]);
                i++;
            }
            return sb.ToString();
        }

        private static string Escape(string s)
        {
            var sb = new StringBuilder();
            foreach (char c in s)
            {
                switch (c)
                {
                    case '\\': sb.Append("\\\\"); break;
                    case '"': sb.Append("\\\""); break;
                    case '\n': sb.Append("\\n"); break;
                    case '\r': sb.Append("\\r"); break;
                    case '\t': sb.Append("\\t"); break;
                    default: sb.Append(c); break;
                }
            }
            return sb.ToString();
        }

        private static void TryDelete(string path)
        {
            try { if (File.Exists(path)) File.Delete(path); }
            catch { }
        }

        private static void TryDeleteDirectory(string path)
        {
            try { if (Directory.Exists(path)) Directory.Delete(path, true); }
            catch { }
        }
    }

    // ============================================================ registry

    internal static class RegistryWriter
    {
        public static void Register(string installDir)
        {
            try
            {
                // Keep a copy of the installer so the uninstall entry always works.
                string self = Util.ExePath;
                string kept = Path.Combine(Util.DataDir, "Toolbag5_汉化补丁.exe");
                Directory.CreateDirectory(Util.DataDir);
                if (!string.Equals(self, kept, StringComparison.OrdinalIgnoreCase))
                    File.Copy(self, kept, true);

                using (RegistryKey k = Registry.LocalMachine.CreateSubKey(Program.UninstallKey))
                {
                    if (k == null) return;
                    k.SetValue("DisplayName", Program.AppTitle);
                    k.SetValue("DisplayVersion", Program.Version);
                    k.SetValue("Publisher", "汉化补丁（非官方）");
                    k.SetValue("InstallLocation", installDir);
                    k.SetValue("DisplayIcon", kept);
                    k.SetValue("UninstallString", "\"" + kept + "\" /uninstall");
                    k.SetValue("QuietUninstallString", "\"" + kept + "\" /uninstall /S");
                    k.SetValue("NoModify", 1, RegistryValueKind.DWord);
                    k.SetValue("NoRepair", 1, RegistryValueKind.DWord);
                    k.SetValue("EstimatedSize", EstimateKb(installDir), RegistryValueKind.DWord);
                }
            }
            catch
            {
                // Registry access is a convenience only; never fail the install over it.
            }
        }

        public static void Unregister()
        {
            try
            {
                Registry.LocalMachine.DeleteSubKeyTree(Program.UninstallKey, false);
            }
            catch { }
        }

        private static int EstimateKb(string installDir)
        {
            try
            {
                int kb = 0;
                foreach (string name in PatchInstall.Names)
                {
                    string p = Path.Combine(installDir, name);
                    if (File.Exists(p)) kb += (int)(new FileInfo(p).Length / 1024);
                }
                return kb;
            }
            catch { return 0; }
        }
    }

    // ============================================================ uninstall

    internal sealed class UninstallForm : BaseForm
    {
        private readonly bool _silent;
        private readonly FlatButton _run = new FlatButton();
        private readonly FlatButton _close = new FlatButton();
        private readonly ProgressBar2 _bar = new ProgressBar2();
        private readonly Label _info = new Label();
        private bool _busy;

        protected override bool Silent { get { return _silent; } }

        public UninstallForm(bool silent)
        {
            _silent = silent;
            Text = Program.AppTitle + " — 卸载";
            Head.Text = "卸载汉化语言包";
            Sub.Text = "删除补丁新增的文件；toolbag.exe 与 english.txt 从未被改动";

            _info.AutoSize = false;
            _info.SetBounds(28, 96, 564, 158);
            _info.BackColor = Theme.Card;
            _info.ForeColor = Theme.Text;
            _info.Font = Theme.Ui(9.2f);
            _info.Padding = new Padding(16, 14, 16, 14);
            _info.Text = "正在检查安装状态…";
            Controls.Add(_info);

            _bar.SetBounds(28, 272, 564, 8);
            Controls.Add(_bar);

            _run.Text = "卸载汉化";
            _run.Primary = true;
            _run.SetBounds(376, 300, 100, 38);
            _run.Click += (s, e) => DoUninstall();
            Controls.Add(_run);

            _close.Text = "退出";
            _close.SetBounds(492, 300, 100, 38);
            _close.Click += (s, e) => Close();
            Controls.Add(_close);

            Load += (s, e) =>
            {
                string dir = PatchInstall.FindInstalled(Program.OverrideDir);
                if (dir != null)
                {
                    _info.Text =
                        "检测到已安装的汉化语言包：\r\n\r\n  " + dir + "\r\n\r\n" +
                        "点击「卸载汉化」将删除 Toolbag5ChineseLauncher.exe、" +
                        "Toolbag5ChineseRuntime.dll 与 Toolbag5Chinese.dat。\r\n" +
                        "toolbag.exe 与 english.txt 保持原样，删除后即恢复英文。";
                }
                else
                {
                    _info.Text = "没有找到已安装的汉化语言包。";
                    _info.ForeColor = Theme.Warn;
                    _run.Enabled = false;
                }
                if (_silent) { Opacity = 0; ShowInTaskbar = false; DoUninstall(); }
            };
        }

        private void DoUninstall()
        {
            if (_busy) return;
            Trace.Write("uninstall start");
            if (Util.ToolbagRunning())
            {
                if (!Confirm("Toolbag 正在运行，需要先关闭才能卸载。\r\n\r\n是否立即关闭？", true))
                    return;
                Util.KillToolbag();
                Thread.Sleep(1500);
            }

            _busy = true;
            _run.Enabled = false;
            try
            {
                string dir = PatchInstall.FindInstalled(Program.OverrideDir);
                Trace.Write("uninstall dir=" + (dir ?? "<null>"));
                if (dir == null)
                {
                    Fail("找不到已安装的汉化语言包。\r\n" +
                         "如果只是删除了文件，Toolbag 本身不受影响，直接运行 toolbag.exe 即为英文。");
                    _run.Enabled = true;
                    _busy = false;
                    if (_silent) Close();
                    return;
                }

                _bar.Value = 30;
                PatchInstall.Uninstall(dir);
                Trace.Write("payload files removed");

                _bar.Value = 75;
                PatchInstall.RemoveShortcut();
                RegistryWriter.Unregister();
                Trace.Write("shortcut and registry entry removed");
                _bar.Value = 100;

                SetStatus("已卸载", Theme.Ok);
                _info.Text = "卸载完成。Toolbag 已恢复英文界面（原程序文件从未被修改）。";
                Trace.Write("uninstall success");

                if (!_silent)
                {
                    MessageBox.Show(this, "汉化已卸载，Toolbag 已恢复英文界面。",
                        Program.AppTitle, MessageBoxButtons.OK, MessageBoxIcon.Information);
                }
                Close();
            }
            catch (Exception ex)
            {
                Trace.Write("UNINSTALL EXCEPTION: " + ex);
                Fail("卸载失败：\r\n\r\n" + ex.Message);
                _run.Enabled = true;
                _busy = false;
            }
        }
    }
}
