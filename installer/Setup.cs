using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows.Forms;

[assembly: AssemblyTitle("Dynamic Shadows Setup")]
[assembly: AssemblyVersion("2.12.0.2")]
static partial class Setup {
    const string Game = "Minecraft.Windows.exe", Title = "Dynamic Shadows 2.12.0 preview";
    const string Shadow = @"mods\DynamicShadows.dll", Loader = "WINHTTP.dll";

    const string Family = "Microsoft.MinecraftUWP_8wekyb3d8bbwe";
    const int MoreData = 122;
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
    static extern int GetPackagesByPackageFamily(string family,ref uint count,
        [Out] IntPtr[] names,ref uint length,IntPtr buffer);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]
    static extern int GetPackagePathByFullName(string name,ref uint length,StringBuilder path);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    static extern uint GetFinalPathNameByHandle(Microsoft.Win32.SafeHandles.SafeFileHandle file,
        StringBuilder path,uint length,uint flags);

    // The registered WindowsApps directory can be a junction into XboxGames.
    static string GameFolder(string folder) {
        try {
            using (var file = File.Open(Path.Combine(folder,Game),FileMode.Open,FileAccess.Read,
                                        FileShare.ReadWrite | FileShare.Delete)) {
                var path = new StringBuilder(32768);
                uint n = GetFinalPathNameByHandle(file.SafeFileHandle,path,(uint)path.Capacity,0);
                string value = path.ToString();
                if (n > 0 && n < path.Capacity && value.StartsWith(@"\\?\") && value.Length>6 && value[5]==':')
                    return Path.GetDirectoryName(value.Substring(4));
            }
        } catch (IOException) {} catch (UnauthorizedAccessException) {}
        return folder;
    }

    static string RegisteredFolder() {
        try {
            uint count=0,length=0;
            if (GetPackagesByPackageFamily(Family,ref count,null,ref length,IntPtr.Zero)!=MoreData ||
                count==0 || length==0) return null;
            var names=new IntPtr[count];
            var buffer=Marshal.AllocHGlobal(checked((int)length*2));
            try {
                if (GetPackagesByPackageFamily(Family,ref count,names,ref length,buffer)!=0) return null;
                for (int i=0;i<count;i++) {
                    string name=Marshal.PtrToStringUni(names[i]);
                    uint n=0;
                    if (GetPackagePathByFullName(name,ref n,null)!=MoreData) continue;
                    var path=new StringBuilder((int)n);
                    if (GetPackagePathByFullName(name,ref n,path)==0 &&
                        File.Exists(Path.Combine(path.ToString(),Game))) return GameFolder(path.ToString());
                }
            } finally { Marshal.FreeHGlobal(buffer); }
        } catch (EntryPointNotFoundException) {}
        return null;
    }

    static void VerifyInstalled(string root) {
        CheckPath(Path.Combine(root,"mods"),true);
        foreach (string name in new[]{Shadow,Loader}) {
            string path=Path.Combine(root,name);
            CheckPath(path,false);
            if (!File.Exists(path) || !File.ReadAllBytes(path).SequenceEqual(Resource(name)))
                throw new IOException("The installed file is missing or has changed.\n" + path +
                    "\nClose Minecraft and run setup again.");
        }
    }

    static string CheckRunningGame(Process game) {
        string folder=GameFolder(Path.GetDirectoryName(game.MainModule.FileName));
        VerifyInstalled(folder);
        string log=Path.Combine(Environment.GetEnvironmentVariable("LOCALAPPDATA") ?? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"DynamicShadows.log");
        string prefix="["+game.Id+"] ";
        if (File.Exists(log) && File.GetLastWriteTimeUtc(log)>=game.StartTime.ToUniversalTime()) {
            string[] lines=File.ReadAllLines(log).Where(line=>line.StartsWith(prefix,StringComparison.Ordinal)).ToArray();
            if (lines.Any(line=>line.Contains("Settings panel ready (F8)")))
                return "Dynamic Shadows loaded in the running game. Press F8 in a world.\n\n"+folder;
            if (lines.Length>0)
                return "The mod started but the F8 panel is not ready. Check the latest message.\n\n"+lines.Last()+"\n\n"+log;
        }
        return "Both files match in the running game's folder, but startup is not confirmed. Wait for the main menu and check again.\n\n"+folder+"\n\nStartup log\n"+log;
    }

    static readonly Version MinimumGameVersion = new Version(1, 26, 50);

    static bool SupportsGameVersion(string value) {
        Version version;
        return Version.TryParse(value, out version) && version >= MinimumGameVersion;
    }

    static byte[] Resource(string name) {
        using (Stream stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(Path.GetFileName(name)))
        using (var data = new MemoryStream()) {
            if (stream == null) throw new IOException("Missing installer file " + name);
            stream.CopyTo(data);
            return data.ToArray();
        }
    }

    static void CheckPath(string path, bool directory) {
        try {
            var attr = File.GetAttributes(path);
            if ((attr & FileAttributes.ReparsePoint) != 0 || ((attr & FileAttributes.Directory) != 0) != directory)
                throw new IOException("Unexpected file, folder or link at " + path);
        } catch (FileNotFoundException) {} catch (DirectoryNotFoundException) {}
    }

    static string BackupFolder(string backups) {
        return Path.Combine(backups,DateTime.Now.ToString("yyyyMMdd-HHmmss-fff") + "-" + Guid.NewGuid().ToString("N").Substring(0,6));
    }

    static string RemoveMod(string root, string backups, Func<string,bool> confirm) {
        string exe = Path.Combine(root,Game);
        string mods = Path.Combine(root,"mods");
        string path = Path.Combine(root,Shadow);
        if (!File.Exists(exe)) throw new IOException("Choose the folder containing " + Game);
        CheckPath(exe,false);
        CheckPath(mods,true);
        CheckPath(path,false);
        if (!File.Exists(path)) return "Dynamic Shadows is not installed in\n" + root;
        byte[] original = File.ReadAllBytes(path);
        string backup = Path.Combine(BackupFolder(backups),Shadow);
        if (!confirm("Remove this file?\n" + path +
            "\n\nSetup will keep WINHTTP.dll, your settings and all other mods.\n\nBackup copy\n" + backup)) return null;

        CheckPath(mods,true);
        CheckPath(path,false);
        if (!File.ReadAllBytes(path).SequenceEqual(original))
            throw new IOException("The mod changed during setup. Check the selected folder and try again.");
        Directory.CreateDirectory(Path.GetDirectoryName(backup));
        using (var output = new FileStream(backup,FileMode.CreateNew,FileAccess.Write))
            output.Write(original,0,original.Length);
        if (!File.ReadAllBytes(backup).SequenceEqual(original)) throw new IOException("Backup verification failed.");
        CheckPath(mods,true);
        CheckPath(path,false);
        if (!File.ReadAllBytes(path).SequenceEqual(original))
            throw new IOException("The mod changed during backup. The file was left in place.");
        File.Delete(path);
        if (File.Exists(path)) throw new IOException("Could not remove " + path);
        return "Dynamic Shadows was removed. You can reinstall it with Install.\n\nBackup copy\n" + backup;
    }

    static string Install(string root, string backups, Func<string,bool> confirm) {
        string exe = Path.Combine(root,Game);
        if (!File.Exists(exe)) throw new IOException("Choose the folder containing " + Game);
        CheckPath(exe,false);
        string mods = Path.Combine(root,"mods");
        CheckPath(mods,true);
        var changes = new List<string>();
        var originals = new Dictionary<string,byte[]>();
        foreach (string name in new[]{Shadow,Loader}) {
            string path = Path.Combine(root,name);
            CheckPath(path,false);
            if (File.Exists(path)) {
                var bytes = File.ReadAllBytes(path);
                if (bytes.SequenceEqual(Resource(name))) continue;
                originals.Add(name,bytes);
            }
            changes.Add(name);
        }
        if (changes.Count == 0) {
            VerifyInstalled(root);
            return "Both files are up to date in\n" + root + "\n\nStart Minecraft, then select Check load in setup.";
        }
        string backup = BackupFolder(backups);
        string info = "Install into " + root + "?\n\n" +
            String.Join("\n",changes.Select(n => (originals.ContainsKey(n) ? "Replace   " : "Add   ") + n));
        if (changes.Contains(Loader)) info += "\n\nThe supplied unsigned WINHTTP.dll loads DLLs in mods when Minecraft starts. Continue only if you trust the loader and installed mods.";
        if (originals.Count > 0) info += "\n\nOriginal files will be saved in\n" + backup;
        if (!confirm(info)) return null;
        foreach (var pair in originals) {
            string dest = Path.Combine(backup,pair.Key);
            Directory.CreateDirectory(Path.GetDirectoryName(dest));
            File.WriteAllBytes(dest,pair.Value);
            if (!File.ReadAllBytes(dest).SequenceEqual(pair.Value)) throw new IOException("Backup verification failed.");
        }
        bool newFolder = !Directory.Exists(mods);
        var completed = new Stack<string>();
        try {
            Directory.CreateDirectory(mods);
            foreach (string name in changes) {
                string path = Path.Combine(root,name);
                string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
                try {
                    byte[] bytes = Resource(name);
                    File.WriteAllBytes(temp,bytes);
                    if (!File.ReadAllBytes(temp).SequenceEqual(bytes)) throw new IOException("Write verification failed for " + name);
                    if (originals.ContainsKey(name)) {
                        if (!File.ReadAllBytes(path).SequenceEqual(originals[name])) throw new IOException("File changed during setup. Retry with Minecraft closed.");
                        File.Replace(temp,path,null);
                    } else File.Move(temp,path);
                    completed.Push(name);
                } finally { if (File.Exists(temp)) File.Delete(temp); }
            }
            VerifyInstalled(root);
        } catch (Exception ex) {
            string error = ex.Message;
            foreach (string name in completed) {
                try {
                    string path = Path.Combine(root,name);
                    if (!File.ReadAllBytes(path).SequenceEqual(Resource(name))) throw new IOException("File changed during recovery.");
                    if (originals.ContainsKey(name)) File.Copy(Path.Combine(backup,name),path,true);
                    else File.Delete(path);
                } catch (Exception e) { error += "\nCheck " + name + " manually. " + e.Message; }
            }
            if (newFolder && Directory.Exists(mods) && !Directory.EnumerateFileSystemEntries(mods).Any()) Directory.Delete(mods);
            throw new IOException(error + (originals.Count > 0 ? "\nBackup folder\n" + backup : ""));
        }
        return "Both files verified in\n" + root + "\n\nStart Minecraft. At the main menu, select Check load in setup. Press F8 in a world to open the panel." +
            (originals.Count > 0 ? "\n\nBackup folder\n" + backup : "");
    }

    static readonly Color Bg = Color.FromArgb(10,10,10), Card = Color.FromArgb(33,33,33),
        Line = Color.FromArgb(82,82,82), Muted = Color.FromArgb(198,198,198);

    static Font Face(float size, bool bold = false) {
        return new Font(bold ? "Segoe UI Semibold" : "Segoe UI", size, FontStyle.Regular, GraphicsUnit.Pixel);
    }

    sealed class ActionButton : Button {
        public bool Primary, CloseMark, Folder;
        bool hover;
        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = false; Invalidate(); }
        protected override void OnPaint(PaintEventArgs e) {
            var g = e.Graphics;
            g.Clear(Bg);
            g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            Color fill = Primary ? (!Enabled ? Line : hover ? Color.Gainsboro : Color.White)
                                 : hover ? Color.FromArgb(52,52,52) : CloseMark ? Bg : Card;
            using (var shape = new System.Drawing.Drawing2D.GraphicsPath())
            using (var brush = new SolidBrush(fill)) {
                shape.AddArc(0,0,9,9,180,90);
                shape.AddArc(Width-10,0,9,9,270,90);
                shape.AddArc(Width-10,Height-10,9,9,0,90);
                shape.AddArc(0,Height-10,9,9,90,90);
                shape.CloseFigure();
                g.FillPath(brush,shape);
            }
            if (CloseMark) {
                using (var p = new Pen(Color.White,1.5f)) {
                    g.DrawLine(p,11,11,21,21);
                    g.DrawLine(p,21,11,11,21);
                }
            } else {
                var flags = TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix;
                flags |= Folder ? TextFormatFlags.PathEllipsis : TextFormatFlags.HorizontalCenter;
                TextRenderer.DrawText(g,Text,Font,new Rectangle(8,0,Width-(Folder?35:16),Height),
                    Primary && Enabled ? Bg : Color.White,flags);
                if (Folder) g.DrawLines(Pens.White,new[]{new Point(Width-23,16),new Point(Width-18,21),new Point(Width-13,16)});
            }
            if (Focused && ShowFocusCues)
                ControlPaint.DrawFocusRectangle(g,new Rectangle(4,4,Width-9,Height-9),Primary?Bg:Color.White,fill);
        }
    }

    sealed class Window : Form {
        Point drag;
        public Window(string subtitle, int height) {
            Text = Title + " Setup";
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(486,height);
            DoubleBuffered = true;
            BackColor = Bg;
            ForeColor = Color.White;
            Font = Face(14);
            var title = Caption("Dynamic Shadows",52,10,350,24,18,true);
            var sub = Caption(subtitle,52,34,365,18,12,false,true);
            foreach (Control c in new Control[]{this,title,sub}) {
                c.MouseDown += delegate(object sender, MouseEventArgs e) {
                    if (e.Button == MouseButtons.Left) drag = PointToClient(MousePosition);
                };
                c.MouseMove += delegate(object sender, MouseEventArgs e) {
                    if (e.Button == MouseButtons.Left && drag.Y < 58)
                        Location = new Point(MousePosition.X-drag.X,MousePosition.Y-drag.Y);
                };
            }
            var close = Action("Close",443,14,32);
            close.CloseMark = true;
            close.TabStop = false;
            close.DialogResult = DialogResult.Cancel;
            close.Click += delegate { Close(); };
            CancelButton = close;
        }
        public Label Caption(string text,int x,int y,int w,int h,int size=14,bool bold=false,bool muted=false,bool right=false) {
            var label = new Label { Text=text, Bounds=new Rectangle(x,y,w,h), Font=Face(size,bold),
                ForeColor=muted?Muted:Color.White, UseMnemonic=false,
                TextAlign=right?ContentAlignment.MiddleRight:ContentAlignment.MiddleLeft };
            Controls.Add(label);
            return label;
        }
        public ActionButton Action(string text,int x,int y,int w,bool primary=false) {
            var button = new ActionButton { Text=text, Bounds=new Rectangle(x,y,w,36), Font=Face(14,primary),
                Cursor=Cursors.Hand, Primary=primary, UseMnemonic=false };
            Controls.Add(button);
            return button;
        }
        protected override void OnPaint(PaintEventArgs e) {
            base.OnPaint(e);
            var g = e.Graphics;
            using (var pen = new Pen(Line)) {
                g.DrawRectangle(pen,0,0,Width-1,Height-1);
                g.DrawLine(pen,18,Height-62,Width-19,Height-62);
            }
            g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            g.FillPie(Brushes.White,19,19,24,24,90,180);
            using (var brush = new SolidBrush(Muted)) {
                g.FillRectangle(brush,34,22,3,18);
                g.FillRectangle(brush,40,26,2,10);
            }
        }
    }

    static bool Prompt(Form owner,string title,string message,string action,bool question) {
        int h = TextRenderer.MeasureText(message,owner.Font,new Size(440,0),
            TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix).Height+24;
        int limit = Math.Max(110,Screen.FromControl(owner).WorkingArea.Height-200);
        bool scroll = h > limit;
        h = Math.Min(Math.Max(h,90),limit);
        using (var dialog = new Window(title,h+132)) {
            dialog.StartPosition = FormStartPosition.CenterParent;
            dialog.ShowInTaskbar = false;
            var body = new TextBox { Text=message.Replace("\r\n","\n").Replace("\n","\r\n"),
                Bounds=new Rectangle(21,65,444,h), Multiline=true, ReadOnly=true, BorderStyle=BorderStyle.None,
                ForeColor=Color.White, BackColor=Bg, ScrollBars=scroll ? ScrollBars.Vertical : ScrollBars.None, TabStop=false };
            dialog.Controls.Add(body);
            if (question) {
                var back = dialog.Action("Back",18,h+82,86);
                back.DialogResult = DialogResult.Cancel;
                dialog.ActiveControl = back;
            }
            var ok = dialog.Action(action,348,h+82,120,true);
            ok.DialogResult = DialogResult.OK;
            if (!question) dialog.ActiveControl = ok;
            return dialog.ShowDialog(owner) == DialogResult.OK;
        }
    }

    static Form CreateWindow() {
        var form = new Window("Setup  /  2.12.0 preview",324);
        var status = form.Caption("Select folder",17,63,185,23,14,true);
        form.Caption("Windows x64   /   D3D11 + D3D12",210,63,261,23,13,false,true,true);
        form.Paint += delegate(object sender, PaintEventArgs e) {
            using (var p = new Pen(Line)) e.Graphics.DrawLine(p,18,92,467,92);
            e.Graphics.FillRectangle(Brushes.White,18,91,78,2);
        };
        form.Caption("Minecraft for Windows (GDK)",17,103,440,24,14,true);
        var path = form.Action("Select game folder",18,134,350);
        path.Folder = true;
        path.AccessibleName = "Minecraft folder";
        path.Font = Face(13);
        var browse = form.Action("Browse...",376,134,92);
        form.Caption("Loader",17,183,120,23);
        form.Caption("WINHTTP.dll",145,183,326,23,14,false,true,true);
        form.Caption("Mod",17,215,120,23);
        form.Caption(@"mods\DynamicShadows.dll",145,215,326,23,14,false,true,true);
        var cancel = form.Action("Cancel",18,274,86);
        cancel.DialogResult = DialogResult.Cancel;
        cancel.Click += delegate { form.Close(); };
        var remove = form.Action("Remove mod",112,274,110);
        var check = form.Action("Check load",230,274,112);
        check.Click += delegate {
            var games=Process.GetProcessesByName("Minecraft.Windows");
            try {
                string message=games.Length==0 ? "Start Minecraft and wait for the main menu, then select Check load again." :
                    games.Length>1 ? "Leave only one Minecraft window open and try again." : CheckRunningGame(games[0]);
                Prompt(form,"Load check",message,"OK",false);
            } catch (Exception e) { Prompt(form,"Load check",e.Message,"OK",false); }
            finally { foreach(var game in games) game.Dispose(); }
        };
        remove.Enabled = false;
        var go = form.Action("Install",350,274,118,true);
        go.Enabled = false;
        var folders = new List<string>();
        var hint = new ToolTip();
        form.Disposed += delegate { hint.Dispose(); };
        Action<string> select = delegate(string folder) {
            if (!folders.Contains(folder)) folders.Add(folder);
            path.Text = folder;
            hint.SetToolTip(path,folder);
            remove.Enabled = File.Exists(Path.Combine(folder,Shadow));
            status.Text = remove.Enabled ? "Mod installed" : "Ready to install";
            go.Enabled = true;
        };
        string registered = RegisteredFolder();
        if (registered != null) folders.Add(registered);
        foreach (var drive in DriveInfo.GetDrives()) {
            if (drive.DriveType != DriveType.Fixed) continue;
            string folder = Path.Combine(drive.Name,@"XboxGames\Minecraft for Windows\Content");
            if (File.Exists(Path.Combine(folder,Game))) {
                folder=GameFolder(folder);
                if (!folders.Contains(folder,StringComparer.OrdinalIgnoreCase)) folders.Add(folder);
            }
        }
        if (registered != null || folders.Count == 1) select(folders[0]);
        browse.Click += delegate {
            using (var pick = new OpenFileDialog { Title = "Select " + Game, Filter = "Minecraft|" + Game, FileName = Game }) {
                if (pick.ShowDialog(form) == DialogResult.OK) select(GameFolder(Path.GetDirectoryName(pick.FileName)));
            }
        };
        path.Click += delegate {
            if (folders.Count < 2) { browse.PerformClick(); return; }
            var menu = new ContextMenuStrip { BackColor=Card, ForeColor=Color.White, ShowImageMargin=false };
            foreach (string item in folders) menu.Items.Add(item,null,delegate { select(item); });
            menu.Closed += delegate { menu.Dispose(); };
            menu.Show(path,0,path.Height);
        };
        string backups = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),@"DynamicShadows\Backups");
        remove.Click += delegate {
            try {
                var games = Process.GetProcessesByName("Minecraft.Windows");
                foreach (var game in games) game.Dispose();
                if (games.Length != 0) throw new IOException("Close Minecraft before removing Dynamic Shadows.");
                string result = RemoveMod(path.Text,backups,
                    msg => Prompt(form,"Remove Dynamic Shadows",msg,"Remove mod",true));
                if (result == null) return;
                select(path.Text);
                Prompt(form,"Mod removal",result,"OK",false);
            } catch (Exception e) { Prompt(form,"Removal stopped",e.Message,"OK",false); }
        };
        go.Click += delegate {
            try {
                if (Process.GetProcessesByName("Minecraft.Windows").Length != 0) throw new IOException("Close Minecraft before installing.");
                if (registered!=null && !String.Equals(path.Text,registered,StringComparison.OrdinalIgnoreCase) &&
                    !Prompt(form,"Different game folder","Windows starts Minecraft from\n"+registered+
                        "\n\nYou selected\n"+path.Text+"\n\nInstall into the selected folder anyway?","Continue",true)) return;
                string version = FileVersionInfo.GetVersionInfo(Path.Combine(path.Text,Game)).FileVersion;
                if (!SupportsGameVersion(version) && !Prompt(form,"Check game version","This build targets Minecraft " + MinimumGameVersion + " or later. Detected version " + (version ?? "unknown") + ". Continue?","Continue",true)) return;
                string result = Install(path.Text,backups,
                    msg => Prompt(form,"Review changes",msg,"Install",true));
                if (result != null) { remove.Enabled=true; status.Text="Files verified"; Prompt(form,"Files verified",result,"OK",false); }
            } catch (Exception e) { Prompt(form,"Installation stopped",e.Message,"OK",false); }
        };
        return form;
    }

    [STAThread]
    public static void Main() {
        Application.EnableVisualStyles();
        using (var form = CreateWindow()) Application.Run(form);
    }
}
