// setup.cs - Installieren, Reparieren, Deinstallieren, Prüfen und Debug-Schalter für j2534-for-simplycan.
//
// Eine EXE, die DLL steckt als Ressource darin. Installiert werden genau zwei Dateien
// (DLL und diese EXE für "Ändern/Deinstallieren" in Windows) und zwei Registry-Schlüssel.
// Bau: src\build.bat mit dem C#-Compiler, den Windows mitbringt (.NET Framework 4, C# 5).
//
// Ohne Fenster:  j2534-for-simplycan_setup.exe /install | /repair | /uninstall | /check | /debug:on | /debug:off  [/quiet]
// Ergebnis: 0 = in Ordnung, 1 = Fehler, 2 = unbekannter Aufruf
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: AssemblyTitle("j2534-for-simplycan Setup")]
[assembly: AssemblyProduct("j2534-for-simplycan")]
[assembly: AssemblyDescription("Kostenloses Community-Projekt / free community project")]
[assembly: AssemblyCopyright("GPL-3.0-only")]
[assembly: AssemblyVersion(Core.Version + ".0")]
[assembly: AssemblyFileVersion(Core.Version + ".0")]

class Line
{
    public char Kind;      // '+' in Ordnung, '!' Hinweis, 'x' Fehler, ' ' Überschrift
    public string Text;
}

class Report : List<Line>
{
    public void Head(string t) { Add(new Line { Kind = ' ', Text = t }); }
    public void Ok(string t) { Add(new Line { Kind = '+', Text = t }); }
    public void Hint(string t) { Add(new Line { Kind = '!', Text = t }); }
    public void Error(string t) { Add(new Line { Kind = 'x', Text = t }); }
    public void Test(bool ok, string good, string bad) { if (ok) Ok(good); else Error(bad); }
    public bool Failed { get { return Exists(l => l.Kind == 'x'); } }
}

static class Core
{
    public const string Version = "1.1.1";
    public const string Device = "IXXAT simplyCAN";          // Registry-Schlüssel = Anzeigename in der Diagnosesoftware
    public const string Url = "https://github.com/Meich3000/j2534-for-simplycan";
    const string J2534Root = @"SOFTWARE\PassThruSupport.04.04";
    const string J2534Key = J2534Root + @"\" + Device;
    const string UninstKey = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\j2534-for-simplycan";

#if TEST
    static readonly string Dir = Path.Combine(Path.GetTempPath(), "j2534-for-simplycan_test");
#else
    static readonly string Dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "j2534-for-simplycan");
#endif
    static readonly string Dll = Path.Combine(Dir, "j2534-for-simplycan.dll");
    static readonly string Exe = Path.Combine(Dir, "j2534-for-simplycan_setup.exe");
    public static readonly string Log = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonDocuments), "j2534-for-simplycan.log");

    static readonly string[] Exports = {
        "PassThruOpen", "PassThruClose", "PassThruConnect", "PassThruDisconnect", "PassThruReadMsgs", "PassThruWriteMsgs",
        "PassThruStartPeriodicMsg", "PassThruStopPeriodicMsg", "PassThruStartMsgFilter", "PassThruStopMsgFilter",
        "PassThruSetProgrammingVoltage", "PassThruReadVersion", "PassThruGetLastError", "PassThruIoctl" };

    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr LoadLibrary(string path);
    [DllImport("kernel32")] static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32", CharSet = CharSet.Ansi)] static extern IntPtr GetProcAddress(IntPtr module, string name);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int OpenFn(IntPtr name, out uint device);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int CloseFn(uint device);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int VersionFn(uint device, byte[] firmware, byte[] dll, byte[] api);

    static readonly bool German = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "de";
    public static string T(string de, string en) { return German ? de : en; }

    static RegistryKey Hklm() { return RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry32); }
    static object Value(string key, string name)
    {
        using (RegistryKey h = Hklm()) using (RegistryKey k = h.OpenSubKey(key)) return k == null ? null : k.GetValue(name);
    }
    static string Text(string key, string name) { return Value(key, name) as string; }

    // ---- Zustand ----
    public static string InstalledVersion { get { return Text(UninstKey, "DisplayVersion") ?? (File.Exists(Dll) ? "?" : null); } }
    static bool EntryIsOurs { get { return string.Equals(Text(J2534Key, "FunctionLibrary"), Dll, StringComparison.OrdinalIgnoreCase); } }

    public static bool Debug
    {
        get { return Value(J2534Key, "Debug") is int && (int)Value(J2534Key, "Debug") != 0; }
        set
        {
            using (RegistryKey h = Hklm()) using (RegistryKey k = h.OpenSubKey(J2534Key, true))
            {
                if (k == null) throw new InvalidOperationException(T("Nicht installiert.", "Not installed."));
                k.SetValue("Debug", value ? 1 : 0, RegistryValueKind.DWord);
            }
        }
    }

    // ---- Prüfungen ----
    static byte[] PackedDll()
    {
        using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("dll"))
        using (MemoryStream m = new MemoryStream()) { s.CopyTo(m); return m.ToArray(); }
    }
    static string Sha(byte[] b) { using (SHA256 h = SHA256.Create()) return BitConverter.ToString(h.ComputeHash(b)); }

    // Programme, die gerade irgendeine j2534-for-simplycan.dll geladen haben (auch aus einem früheren Ordner)
    static string Users()
    {
        List<string> names = new List<string>();
        int self = Process.GetCurrentProcess().Id;
        foreach (Process p in Process.GetProcesses())
        {
            try
            {
                if (p.Id == self || p.Id < 8) continue;
                foreach (ProcessModule m in p.Modules)
                    if (string.Equals(m.ModuleName, "j2534-for-simplycan.dll", StringComparison.OrdinalIgnoreCase)) { names.Add(p.ProcessName + ".exe"); break; }
            }
            catch (Exception) { }          // 64-Bit- und geschützte Prozesse: können die 32-Bit-DLL nicht geladen haben
            finally { p.Dispose(); }
        }
        return string.Join(", ", names.ToArray());
    }

    static string FindPort()               // wie in der DLL: USB-ID 08D8:001D und COM-Port gerade vorhanden
    {
        using (RegistryKey h = Hklm())
        using (RegistryKey usb = h.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\USB\VID_08D8&PID_001D&MI_00"))
        using (RegistryKey com = h.OpenSubKey(@"HARDWARE\DEVICEMAP\SERIALCOMM"))
        {
            if (usb == null || com == null) return null;
            List<string> live = new List<string>();
            foreach (string v in com.GetValueNames()) live.Add(com.GetValue(v) as string);
            foreach (string i in usb.GetSubKeyNames())
                using (RegistryKey p = usb.OpenSubKey(i + @"\Device Parameters"))
                {
                    string port = p == null ? null : p.GetValue("PortName") as string;
                    if (port != null && live.Contains(port)) return port;
                }
            return null;
        }
    }

    public static void CheckBefore(Report r)
    {
        r.Head(T("Voraussetzungen", "Requirements"));
        int build; int.TryParse(Value(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion", "CurrentBuildNumber") as string, out build);
        if (!Environment.Is64BitOperatingSystem) r.Error(T("Windows x64 erforderlich.", "Windows x64 required."));
        else if (build >= 22000) r.Ok("Windows 11 x64 (Build " + build + ")");
        else r.Hint(T("Nur unter Windows 11 getestet, hier läuft Build ", "Only tested on Windows 11, this is build ") + build + ".");

        string users = Users();
        r.Test(users == "", T("Schnittstelle ist frei.", "Interface is not in use."),
            T("In Benutzung durch ", "In use by ") + users + T(". Bitte das Programm schließen.", ". Please close the program."));

        string port = FindPort();
        if (port != null) r.Ok(T("simplyCAN gefunden an ", "simplyCAN found at ") + port + ".");
        else r.Hint(T("Kein simplyCAN angeschlossen. Die Installation geht trotzdem.", "No simplyCAN connected. You can install anyway."));

        string other = Text(J2534Key, "FunctionLibrary");
        if (other != null && !EntryIsOurs) r.Hint(T("Vorhandener J2534-Eintrag wird ersetzt: ", "Existing J2534 entry will be replaced: ") + other);
    }

    public static void CheckAfter(Report r)
    {
        r.Head(T("Installation", "Installation"));
        bool file = File.Exists(Dll);
        r.Test(file && Sha(File.ReadAllBytes(Dll)) == Sha(PackedDll()), T("DLL vorhanden und unverändert.", "DLL present and unmodified."),
            file ? T("DLL weicht von dieser Setup-Version ab.", "DLL differs from this setup version.") : T("DLL fehlt: ", "DLL missing: ") + Dll);
        r.Test(EntryIsOurs && Text(J2534Key, "Name") == Device && Value(J2534Key, "CAN") is int && (int)Value(J2534Key, "CAN") == 1,
            T("J2534-Eintrag „", "J2534 entry “") + Device + T("“ ist richtig.", "” is correct."),
            T("J2534-Eintrag fehlt oder ist falsch.", "J2534 entry is missing or wrong."));
        r.Test(File.Exists(Exe) && Text(UninstKey, "DisplayVersion") == Version, T("Eintrag unter Windows-Apps vorhanden.", "Entry in Windows Apps present."),
            T("Eintrag unter Windows-Apps fehlt oder gehört zu einer anderen Version.", "Entry in Windows Apps is missing or belongs to another version."));
        if (file) CheckDevice(r);
    }

    // Lädt die installierte DLL so, wie es die Diagnosesoftware tut. Auf den CAN-Bus wird dabei nichts gesendet.
    static void CheckDevice(Report r)
    {
        IntPtr m = LoadLibrary(Dll);
        if (m == IntPtr.Zero) { r.Error(T("DLL lässt sich nicht laden, Windows-Fehler ", "DLL cannot be loaded, Windows error ") + Marshal.GetLastWin32Error() + "."); return; }
        try
        {
            foreach (string e in Exports)
                if (GetProcAddress(m, e) == IntPtr.Zero) { r.Error(T("DLL unvollständig: ", "DLL incomplete: ") + e); return; }
            r.Ok(T("DLL lässt sich laden, alle 14 J2534-Funktionen vorhanden.", "DLL loads, all 14 J2534 functions present."));
            if (FindPort() == null) { r.Hint(T("Adaptertest übersprungen: kein simplyCAN angeschlossen.", "Adapter test skipped: no simplyCAN connected.")); return; }

            uint dev; byte[] fw = new byte[80], dll = new byte[80], api = new byte[80];
            int rc = ((OpenFn)Fn(m, "PassThruOpen", typeof(OpenFn)))(IntPtr.Zero, out dev);
            if (rc == 0x0E) { r.Hint(T("Adaptertest übersprungen: simplyCAN wird gerade benutzt.", "Adapter test skipped: simplyCAN is in use.")); return; }
            if (rc != 0) { r.Error(T("simplyCAN antwortet nicht (J2534-Fehler 0x", "simplyCAN does not respond (J2534 error 0x") + rc.ToString("X2") + ")."); return; }
            rc = ((VersionFn)Fn(m, "PassThruReadVersion", typeof(VersionFn)))(dev, fw, dll, api);
            ((CloseFn)Fn(m, "PassThruClose", typeof(CloseFn)))(dev);
            r.Test(rc == 0 && Str(dll) == "j2534-for-simplycan " + Version, T("Adapter antwortet: ", "Adapter responds: ") + Str(fw) + ".",
                T("Unerwartete DLL-Version: ", "Unexpected DLL version: ") + Str(dll));
        }
        finally { FreeLibrary(m); }
    }
    static Delegate Fn(IntPtr m, string name, Type t) { return Marshal.GetDelegateForFunctionPointer(GetProcAddress(m, name), t); }
    static string Str(byte[] b) { return Encoding.ASCII.GetString(b).Split('\0')[0]; }

    public static void Check(Report r)
    {
        CheckBefore(r);
        if (InstalledVersion != null) CheckAfter(r);
    }

    // ---- Aktionen ----
    public static void Install(Report r, bool repair, bool debug)
    {
        CheckBefore(r);
        if (r.Failed) return;
        bool fresh = InstalledVersion == null;
        try
        {
            string self = Assembly.GetExecutingAssembly().Location;
            Directory.CreateDirectory(Dir);
            File.WriteAllBytes(Dll, PackedDll());
            if (!string.Equals(self, Exe, StringComparison.OrdinalIgnoreCase)) File.Copy(self, Exe, true);

            using (RegistryKey h = Hklm())
            {
                if (repair) h.DeleteSubKeyTree(J2534Key, false);      // Reparieren: alle Einstellungen auf Standard
                using (RegistryKey k = h.CreateSubKey(J2534Key))
                {
                    k.SetValue("Name", Device);
                    k.SetValue("Vendor", "j2534-for-simplycan (Community)");
                    k.SetValue("FunctionLibrary", Dll);
                    k.SetValue("CAN", 1, RegistryValueKind.DWord);
                    k.SetValue("Debug", debug ? 1 : 0, RegistryValueKind.DWord);
                }
                using (RegistryKey k = h.CreateSubKey(UninstKey))
                {
                    k.SetValue("DisplayName", T("j2534-for-simplycan – J2534 für IXXAT simplyCAN", "j2534-for-simplycan – J2534 for IXXAT simplyCAN"));
                    k.SetValue("DisplayVersion", Version);
                    k.SetValue("Publisher", T("Community-Projekt (kostenlos)", "Community project (free of charge)"));
                    k.SetValue("URLInfoAbout", Url);
                    k.SetValue("DisplayIcon", Exe);
                    k.SetValue("InstallLocation", Dir);
                    k.SetValue("ModifyPath", "\"" + Exe + "\"");
                    k.SetValue("UninstallString", "\"" + Exe + "\" /uninstall");
                    k.SetValue("QuietUninstallString", "\"" + Exe + "\" /uninstall /quiet");
                    k.SetValue("EstimatedSize", (int)((new FileInfo(Dll).Length + new FileInfo(Exe).Length) / 1024), RegistryValueKind.DWord);
                }
            }
        }
        catch (Exception e)
        {
            r.Error(T("Abgebrochen: ", "Aborted: ") + e.Message);
            if (fresh) Remove();                                      // nichts Halbfertiges zurücklassen
            return;
        }
        CheckAfter(r);
    }

    public static void Uninstall(Report r)
    {
        r.Head(T("Deinstallation", "Uninstall"));
        string users = Users();
        if (users != "") { r.Error(T("In Benutzung durch ", "In use by ") + users + T(". Bitte das Programm schließen.", ". Please close the program.")); return; }
        bool foreign = Text(J2534Key, "FunctionLibrary") != null && !EntryIsOurs;
        try { Remove(); }
        catch (Exception e) { r.Error(T("Abgebrochen: ", "Aborted: ") + e.Message); return; }
        r.Test(!File.Exists(Dll) && !EntryIsOurs && Value(UninstKey, "DisplayVersion") == null,
            T("DLL, J2534-Eintrag, Windows-Apps-Eintrag und Protokoll entfernt.", "DLL, J2534 entry, Windows Apps entry and log removed."),
            T("Nicht vollständig entfernt.", "Not completely removed."));
        if (foreign) r.Hint(T("Ein fremder J2534-Eintrag mit gleichem Namen blieb erhalten.", "A foreign J2534 entry with the same name was kept."));
    }

    static void Remove()
    {
        if (File.Exists(Dll)) File.Delete(Dll);
        if (File.Exists(Log)) File.Delete(Log);
        using (RegistryKey h = Hklm())
        {
            if (EntryIsOurs) h.DeleteSubKeyTree(J2534Key, false);
            using (RegistryKey k = h.OpenSubKey(J2534Root))
                if (k != null && k.SubKeyCount == 0 && k.ValueCount == 0) h.DeleteSubKey(J2534Root, false);
            h.DeleteSubKeyTree(UninstKey, false);
        }
        if (!Directory.Exists(Dir)) return;
        if (string.Equals(Assembly.GetExecutingAssembly().Location, Exe, StringComparison.OrdinalIgnoreCase))
            SelfDelete = true;                                        // läuft selbst noch: erst nach dem Beenden löschbar
        else { File.Delete(Exe); if (Directory.GetFileSystemEntries(Dir).Length == 0) Directory.Delete(Dir); }
    }

    static bool SelfDelete;
    public static void Finish()            // löscht nur diese EXE und den Ordner, falls er danach leer ist
    {
        if (!SelfDelete || InstalledVersion != null) return;
        string sys = Environment.GetFolderPath(Environment.SpecialFolder.System);
        ProcessStartInfo p = new ProcessStartInfo(Path.Combine(sys, "cmd.exe"),
            "/d /c \"ping -n 3 127.0.0.1 >nul & del \"" + Exe + "\" & rd \"" + Dir + "\"\"");
        p.CreateNoWindow = true; p.UseShellExecute = false; p.WorkingDirectory = sys;
        Process.Start(p);
    }
}

class Window : Form
{
    readonly RichTextBox box = new RichTextBox();
    readonly Button install = new Button(), repair = new Button(), remove = new Button(), check = new Button(), log = new Button();
    readonly CheckBox debug = new CheckBox();
    readonly float zoom;
    bool busy;

    static string T(string de, string en) { return Core.T(de, en); }

    public Window(bool uninstall)
    {
        Font = new Font("Segoe UI", 9.5f);
        AutoScaleMode = AutoScaleMode.None;                           // Größen skaliert Put() selbst
        using (Graphics g = CreateGraphics()) zoom = g.DpiX / 96f;
        Text = "j2534-for-simplycan " + Core.Version;
        ClientSize = new Size((int)(640 * zoom), (int)(518 * zoom)); FormBorderStyle = FormBorderStyle.FixedDialog; MaximizeBox = false;
        StartPosition = FormStartPosition.CenterScreen; BackColor = Color.White;

        Add(new Label { Text = T("J2534 für den IXXAT simplyCAN", "J2534 for the IXXAT simplyCAN"), Font = new Font("Segoe UI Semibold", 15f) }, 16, 12, 608, 32);
        Panel free = new Panel { BackColor = Color.FromArgb(255, 243, 205) };
        Add(free, 16, 52, 608, 106);
        Put(free, new Label {
            Text = T("Community-Projekt – kostenlos", "Community project – free of charge"),
            Font = new Font("Segoe UI Semibold", 10.5f) }, 10, 8, 588, 22);
        Put(free, new Label {
            Text = T("Diese Software ist nicht zum Verkauf bestimmt.\nWer dafür bezahlt hat, sollte sein Geld zurückverlangen.",
                     "This software is not meant to be sold.\nIf you paid for it, ask for your money back.") }, 10, 31, 588, 42);
        LinkLabel link = new LinkLabel { Text = Core.Url };
        link.LinkClicked += delegate { Shell(Core.Url); };
        Put(free, link, 10, 76, 588, 22);

        box.ReadOnly = true; box.BorderStyle = BorderStyle.FixedSingle; box.BackColor = Color.White; box.TabStop = false;
        Add(box, 16, 170, 608, 246);

        debug.Text = T("Debug-Protokoll (alle CAN-Daten, auch die Fahrgestellnummer)", "Debug log (all CAN data, including the VIN)");
        Add(debug, 16, 426, 460, 26);
        log.Text = T("Protokoll öffnen", "Open log"); Add(log, 484, 424, 140, 30);
        repair.Text = T("Reparieren", "Repair"); remove.Text = T("Deinstallieren", "Uninstall"); check.Text = T("Prüfen", "Check");
        Add(install, 16, 470, 146, 34); Add(repair, 170, 470, 146, 34); Add(remove, 324, 470, 146, 34); Add(check, 478, 470, 146, 34);

        install.Click += delegate { Run(r => Core.Install(r, false, debug.Checked)); };
        repair.Click += delegate { Run(r => Core.Install(r, true, debug.Checked)); };
        remove.Click += delegate { AskRemove(); };
        check.Click += delegate { Run(Core.Check); };
        log.Click += delegate { Shell(Core.Log); };
        debug.CheckedChanged += delegate
        {
            if (busy || Core.InstalledVersion == null) return;        // vor der Installation nur vormerken
            try { Core.Debug = debug.Checked; } catch (Exception e) { MessageBox.Show(this, e.Message, Text); }
            Sync();
        };
        Activated += delegate { log.Enabled = File.Exists(Core.Log); };
        Shown += delegate { Run(Core.Check); if (uninstall) AskRemove(); };
    }

    void Add(Control c, int x, int y, int w, int h) { Put(this, c, x, y, w, h); }
    void Put(Control parent, Control c, int x, int y, int w, int h)
    {
        parent.Controls.Add(c);
        c.SetBounds((int)(x * zoom), (int)(y * zoom), (int)(w * zoom), (int)(h * zoom));
    }

    // Über den Explorer, damit Browser und Editor ohne Administratorrechte laufen
    static void Shell(string target) { Process.Start(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"), "\"" + target + "\""); }

    void AskRemove()
    {
        if (Core.InstalledVersion != null && MessageBox.Show(this,
            T("j2534-for-simplycan mit Einstellungen und Debug-Protokoll entfernen?", "Remove j2534-for-simplycan including settings and debug log?"),
            Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes) Run(Core.Uninstall);
    }

    void Run(Action<Report> action)
    {
        Report r = new Report();
        foreach (Control c in Controls) c.Enabled = c == box;
        UseWaitCursor = true; box.Text = T("Bitte warten …", "Please wait …"); box.Refresh(); Refresh();
        try { action(r); } catch (Exception e) { r.Error(e.Message); }
        box.Clear();
        foreach (Line l in r)
        {
            box.SelectionColor = l.Kind == '+' ? Color.FromArgb(0, 120, 60) : l.Kind == 'x' ? Color.FromArgb(190, 0, 0) : l.Kind == '!' ? Color.FromArgb(160, 95, 0) : Color.Black;
            box.SelectionFont = new Font("Segoe UI", 9.5f, l.Kind == ' ' ? FontStyle.Bold : FontStyle.Regular);
            box.AppendText((l.Kind == '+' ? "✓  " : l.Kind == 'x' ? "✗  " : l.Kind == '!' ? "!   " : "") + l.Text + "\n");
        }
        box.SelectionFont = new Font("Segoe UI", 9.5f, FontStyle.Bold); box.SelectionColor = Color.Black;
        box.AppendText("\n" + (r.Failed ? T("Es gibt Fehler, siehe oben.", "There are errors, see above.") : Core.InstalledVersion == null
            ? T("Nicht installiert – bereit zur Installation.", "Not installed – ready to install.") : T("Alles in Ordnung.", "Everything is fine.")));
        UseWaitCursor = false;
        foreach (Control c in Controls) c.Enabled = true;
        Sync();
    }

    void Sync()
    {
        string v = Core.InstalledVersion;
        install.Text = v != null && v != Core.Version ? T("Aktualisieren", "Update") : T("Installieren", "Install");
        install.Enabled = v != Core.Version; repair.Enabled = remove.Enabled = v != null;
        log.Enabled = File.Exists(Core.Log);
        busy = true; if (v != null) debug.Checked = Core.Debug; busy = false;
        Text = "j2534-for-simplycan " + Core.Version + " – " + (v == null ? T("nicht installiert", "not installed") : T("installiert: ", "installed: ") + v);
    }
}

static class Program
{
#if TEST      // Testbau: HKLM zeigt auf einen Ordner unter HKCU, Installation nach %TEMP%, keine Adminrechte
    [DllImport("advapi32")] static extern int RegOverridePredefKey(IntPtr key, IntPtr target);
#endif
    [STAThread]
    static int Main(string[] args)
    {
#if TEST
        RegistryKey t = Registry.CurrentUser.CreateSubKey(@"Software\j2534-for-simplycan_test");
        RegOverridePredefKey(new IntPtr(unchecked((int)0x80000002)), t.Handle.DangerousGetHandle());
#endif
        string action = ""; bool quiet = false;
        foreach (string a in args)
            if (a.ToLowerInvariant() == "/quiet") quiet = true;
            else if (action == "") action = a.ToLowerInvariant();
            else return 2;

        int rc = 0;
        if (action == "" || (action == "/uninstall" && !quiet))
        {
            if (quiet) return 2;
            Application.EnableVisualStyles();
            Application.Run(new Window(action != ""));
        }
        else
        {
            Report r = new Report();
            try
            {
                switch (action)
                {
                    case "/install": Core.Install(r, false, Core.Debug); break;
                    case "/repair": Core.Install(r, true, Core.Debug); break;
                    case "/uninstall": Core.Uninstall(r); break;
                    case "/check": Core.Check(r); break;
                    case "/debug:on": Core.Debug = true; r.Ok("Debug = 1, " + Core.Log); break;
                    case "/debug:off": Core.Debug = false; r.Ok("Debug = 0"); break;
                    default: return 2;
                }
            }
            catch (Exception e) { r.Error(e.Message); }
            StringBuilder s = new StringBuilder();
            foreach (Line l in r) s.AppendLine(l.Kind + " " + l.Text);
            if (quiet) Console.Out.Write(s);
            else MessageBox.Show(s.ToString(), "j2534-for-simplycan " + Core.Version, MessageBoxButtons.OK, r.Failed ? MessageBoxIcon.Error : MessageBoxIcon.Information);
            rc = r.Failed ? 1 : 0;
        }
        Core.Finish();
        return rc;
    }
}
