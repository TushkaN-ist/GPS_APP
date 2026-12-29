using static Exporter.Languages;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;
using static Exporter.Art;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("UITests")]
[assembly: System.Reflection.AssemblyTitle("PSP Map Exporter")]
[assembly: System.Reflection.AssemblyProduct("PSP Map Exporter")]

namespace Exporter
{
    internal static class Program
    {
        [STAThread]
        static void Main(string[] files)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Languages.Initialize(AppDomain.CurrentDomain.BaseDirectory,
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "GPS_VEC", "exporter.language"));
            var area = Screen.PrimaryScreen.WorkingArea;
            using (var g = Graphics.FromHwnd(IntPtr.Zero))
                Scale = Math.Min(g.DpiX / 96f, Math.Min((area.Width - 32) / 1000f, (area.Height - 52) / 674f));
            Application.Run(new Window(files));
        }
    }

    internal sealed class Window : Canvas
    {
        internal readonly Settings Settings = new Settings();
        internal readonly Field RegionName, Destination;
        private readonly ToolTip tips = new ToolTip { ShowAlways = true };
        private readonly FileList list;
        private readonly ActionButton browse, choose, add, regions, moreRegions, positions, logButton, primary, reset, language, help;
        internal readonly ContextMenuStrip LanguageMenu = new ContextMenuStrip();
        private readonly Stopwatch clock = new Stopwatch();
        private readonly Timer timer = new Timer { Interval = 1000 };
        private readonly StringBuilder journal = new StringBuilder();
        private LogWindow log;
        private readonly string home;
        private string suggestion = "", message = "", caption = "", result = "";
        private bool hovering, closing, splitting, limited;
        private int parts;
        private int percent;
        private Engine engine;
        private enum State { Ready, Running, Stopping, Cancelled, Failed, Finished }
        private State state;
        private bool busy => state == State.Running || state == State.Stopping;

        public Window(string[] inputs, string engineDirectory = null) : base(1000, 674, T("APP_TITLE"))
        {
            home = engineDirectory ?? AppDomain.CurrentDomain.BaseDirectory;
            BackColor = Back; ShowInTaskbar = true; MinimizeBox = true; StartPosition = FormStartPosition.CenterScreen;
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            AllowDrop = true;
            regions = new ActionButton(this, 93, 197, 213, 41, T("DL_TITLE"), Symbol.Download, Tone.Primary, PickRegions);
            regions.BackColor = BlueTint;
            choose = new ActionButton(this, 318, 197, 204, 41, T("CHOOSE"), Symbol.Folder, Tone.Line, Pick);
            choose.BackColor = BlueTint;
            moreRegions = new ActionButton(this, 247, 134, 184, 34, T("DL_TITLE"), Symbol.Download, Tone.Subtle, PickRegions);
            add = new ActionButton(this, 442, 134, 130, 34, T("ADD"), Symbol.Add, Tone.Subtle, Pick);
            list = new FileList(this, tips, Remove);
            RegionName = new Field(this, 46, 338, 526, T("MAP_NAME"), T("MAP_HINT"));
            RegionName.MaxLength = 95;
            Destination = new Field(this, 46, 423, 468, T("OUTPUT"), T("OUTPUT_HINT"));
            Destination.Text = DefaultDestination();
            browse = new ActionButton(this, 524, 423, 48, 40, "", Symbol.Folder, Tone.Line, ChooseDirectory);
            positions = new ActionButton(this, 362, 505, 210, 39, "", Symbol.Right, Tone.Subtle, EditPositions);
            logButton = new ActionButton(this, 634, 505, 320, 39, T("LOG"), Symbol.Log, Tone.Line, ShowLog);
            primary = new ActionButton(this, 735, 603, 241, 50, T("EXPORT"), Symbol.Export, Tone.Primary, PrimaryClick);
            reset = new ActionButton(this, 550, 603, 167, 50, T("NEW_MAP"), Symbol.Add, Tone.Line, Reset);
            language = new ActionButton(this, 690, 30, 145, 40, T("NAME"), Symbol.Globe, Tone.Header, ShowLanguages);
            help = new ActionButton(this, 848, 30, 128, 40, T("HELP"), Symbol.Help, Tone.Header, Help);
            LanguageMenu.Font = Art.Font(15);
            LanguageMenu.MinimumSize = new Size(language.Width, 0);
            foreach (string code in Codes)
            {
                var item = new ToolStripMenuItem(Label(code).Replace("&", "&&")) { Name = code };
                item.Click += (_, e) => ChangeLanguage(code);
                LanguageMenu.Items.Add(item);
            }
            Localize();
            AcceptButton = primary;
            Destination.TextChanged += (_, e) => Changed();
            RegionName.TextChanged += (_, e) => Changed();
            DragEnter += (_, e) =>
            {
                hovering = !busy && (e.Data.GetData(DataFormats.FileDrop) as string[])?.Any(IsPbf) == true;
                e.Effect = hovering ? DragDropEffects.Copy : DragDropEffects.None;
                Invalidate();
            };
            DragLeave += (_, e) => { hovering = false; Invalidate(); };
            DragDrop += (_, e) =>
            {
                hovering = false;
                if (!busy && e.Data.GetData(DataFormats.FileDrop) is string[] files) AddFiles(files);
                Invalidate();
            };
            timer.Tick += (_, e) => Invalidate(R(24, 593, 694, 77));
            FormClosing += ClosingWindow;
            AddFiles(inputs);
        }

        private static string DefaultDestination() =>
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), T("DEFAULT_FOLDER"));

        private void ShowLanguages() => LanguageMenu.Show(language, 0, language.Height);

        private void ChangeLanguage(string code)
        {
            if (busy || Current == code) return;
            bool useDefault = state == State.Ready && Destination.Text == DefaultDestination();
            Use(code);
            if (useDefault) Destination.Text = DefaultDestination();
            if (state == State.Ready && message.Length > 0) message = T("SKIPPED");
            Localize();
            UpdateUI();
        }

        private void Localize()
        {
            Text = T("APP_TITLE");
            language.Text = T("NAME");
            foreach (ToolStripMenuItem item in LanguageMenu.Items) item.Checked = item.Name == Current;
            language.AccessibleName = T("LANGUAGE") + " · " + T("NAME");
            tips.SetToolTip(language, T("LANGUAGE"));
            help.Text = T("HELP");
            choose.Text = T("CHOOSE");
            add.Text = T("ADD");
            regions.Text = moreRegions.Text = T("DL_TITLE");
            tips.SetToolTip(regions, T("DL_SHORTCUT"));
            tips.SetToolTip(moreRegions, T("DL_SHORTCUT"));
            list.AccessibleName = T("INPUT_ACCESS");
            RegionName.SetLabels(T("MAP_NAME"), T("MAP_HINT"));
            tips.SetToolTip(RegionName, T("MAP_HELP"));
            Destination.SetLabels(T("OUTPUT"), T("OUTPUT_HINT"));
            browse.AccessibleName = T("BROWSE");
            tips.SetToolTip(browse, T("BROWSE_HELP"));
            positions.AccessibleName = T("POSITIONS_HELP");
            tips.SetToolTip(positions, T("POSITIONS_HELP"));
            logButton.Text = T("LOG");
            reset.Text = T("NEW_MAP");
            log?.Localize();
            Invalidate(true);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) { timer.Dispose(); tips.Dispose(); LanguageMenu.Dispose(); }
            base.Dispose(disposing);
        }

        private void ClosingWindow(object sender, FormClosingEventArgs e)
        {
            if (!busy || e.CloseReason == CloseReason.WindowsShutDown || e.CloseReason == CloseReason.TaskManagerClosing) return;
            e.Cancel = true;
            if (state == State.Stopping) { closing = true; return; }
            if (MessageBox.Show(this, T("CLOSE_CONFIRM"), T("RUNNING"),
                MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            closing = true;
            if (busy) Stop(); else BeginInvoke((Action)Close);
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys key)
        {
            if (key == Keys.F1) { Help(); return true; }
            if (key == (Keys.Control | Keys.D) && !busy) { PickRegions(); return true; }
            if (key == (Keys.Control | Keys.O) && !busy) { Pick(); return true; }
            return base.ProcessCmdKey(ref msg, key);
        }
        private void Help() { using (var dialog = new Guide()) dialog.ShowDialog(this); }
        private void EditPositions()
        {
            using (var dialog = new Positions(Settings)) if (dialog.ShowDialog(this) == DialogResult.OK) Changed();
        }

        private void ChooseDirectory()
        {
            try
            {
                string path = FolderPicker.Choose(this, Destination.Text);
                if (path != null) Destination.Text = path;
            }
            catch (Exception)
            {
                using (var dialog = new FolderBrowserDialog { Description = T("BROWSE_TITLE"), ShowNewFolderButton = true })
                    if (dialog.ShowDialog(this) == DialogResult.OK) Destination.Text = dialog.SelectedPath;
            }
        }

        private void PickRegions()
        {
            using (var dialog = new RegionPicker())
                if (dialog.ShowDialog(this) == DialogResult.OK) AddFiles(dialog.Files);
        }

        private void Pick()
        {
            using (var dialog = new OpenFileDialog
            {
                Title = T("PICK_TITLE"),
                Multiselect = true,
                Filter = "OpenStreetMap (*.osm.pbf)|*.osm.pbf",
                CheckFileExists = true,
                RestoreDirectory = true
            })
                if (dialog.ShowDialog(this) == DialogResult.OK) AddFiles(dialog.FileNames);
        }

        private static bool IsPbf(string path) => path.EndsWith(".osm.pbf", StringComparison.OrdinalIgnoreCase);
        internal void AddFiles(IEnumerable<string> paths)
        {
            bool rejected = false;
            foreach (string path in paths)
            {
                try
                {
                    if (!IsPbf(path)) { rejected = true; continue; }
                    var info = new FileInfo(path);
                    if (!info.Exists || info.Length == 0) { rejected = true; continue; }
                    int existing = Settings.Files.FindIndex(p => string.Equals(p, info.FullName, StringComparison.OrdinalIgnoreCase));
                    if (existing >= 0)
                    {
                        // The downloader may have refreshed the same cache entry.
                        list.Items[existing] = info;
                        continue;
                    }
                    Settings.Files.Add(info.FullName);
                    list.Items.Add(info);
                }
                catch (Exception) { rejected = true; }
            }
            Suggest();
            Changed();
            if (rejected) { message = T("SKIPPED"); Invalidate(); }
        }
        private void Remove(int index)
        {
            list.Items.RemoveAt(index); Settings.Files.RemoveAt(index); Suggest(); Changed();
        }

        private void Suggest()
        {
            if (RegionName.Text == suggestion || string.IsNullOrWhiteSpace(RegionName.Text))
            {
                suggestion = "";
                if (Settings.Files.Count > 0)
                {
                    var first = MapRegion.FromCache(Settings.Files[0]);
                    suggestion = first?.Name ?? Settings.DefaultTitle(Settings.Files[0]);
                    if (first != null && Settings.Files.Count > 1)
                    {
                        string combined = string.Join(" + ", Settings.Files.Select(p => MapRegion.FromCache(p)?.Name ?? Settings.DefaultTitle(p)));
                        suggestion = Encoding.UTF8.GetByteCount(combined) <= 95 ? combined : first.Name + " +" + (Settings.Files.Count - 1);
                    }
                }
                RegionName.Text = suggestion;
            }
        }
        private void Reset()
        {
            list.Items.Clear(); Settings.Files.Clear();
            suggestion = ""; RegionName.Text = "";
            Settings.Center = Settings.Demo = null;
            Changed();
            regions.Focus();
        }

        private void Changed()
        {
            Settings.Name = RegionName.Text; Settings.Output = Destination.Text;
            state = State.Ready; result = ""; percent = 0; message = ""; caption = "";
            splitting = limited = false; parts = 0;
            UpdateUI();
        }

        private void UpdateUI()
        {
            string issue = Settings.Validate();
            regions.Visible = choose.Visible = Settings.Files.Count == 0;
            moreRegions.Visible = list.Visible = add.Visible = Settings.Files.Count > 0;
            regions.Enabled = moreRegions.Enabled = !busy;
            language.Enabled = positions.Enabled = browse.Enabled = list.Enabled = add.Enabled = !busy;
            RegionName.ReadOnly = Destination.ReadOnly = busy;
            positions.Text = Settings.Container
                ? ".gpsmap  ·  " + Settings.VolumeMiB.ToString(CultureInfo.InvariantCulture) + " " + T("UNIT_MIB")
                : T("FOLDERS_BUTTON");
            reset.Visible = state == State.Finished;
            logButton.Enabled = journal.Length > 0;
            primary.Enabled = state != State.Stopping && (busy || issue == null);
            primary.Text = state == State.Finished ? T("OPEN") : state == State.Stopping ? T("CANCELLING") : busy ? T("CANCEL_EXPORT") : T("EXPORT");
            primary.Symbol = state == State.Finished ? Symbol.Folder : busy ? Symbol.Stop : Symbol.Export;
            primary.Tone = busy ? Tone.Danger : Tone.Primary;
            primary.Invalidate();
            Invalidate();
        }

        private void ShowLog()
        {
            if (log != null && !log.IsDisposed) { log.Activate(); return; }
            log = new LogWindow(journal.ToString());
            log.FormClosed += (_, e) => log = null;
            log.Show(this);
        }
        private void Write(string line)
        {
            if (journal.Length > 120000) journal.Remove(0, journal.Length - 90000);
            string text = DateTime.Now.ToString("HH:mm:ss  ") + line + Environment.NewLine;
            journal.Append(text); log?.Add(text);
        }
        internal void OnLine(string line)
        {
            if (Engine.ProgressLine(line, out int p, out string text))
            {
                if (text.StartsWith("Разделение карты · ", StringComparison.Ordinal)) splitting = true;
                percent = p; caption = Worker(text);
                Write(p + "%  " + caption);
            }
            else Write(LogLine(line));
            Invalidate(R(615, 122, 358, 446));
            Invalidate(R(22, 590, 700, 82));
        }

        private async void PrimaryClick()
        {
            if (state == State.Finished)
            {
                try { Process.Start(new ProcessStartInfo(result) { UseShellExecute = true }); }
                catch (Exception ex) { MessageBox.Show(this, ex.Message, T("OPEN_ERROR"), MessageBoxButtons.OK, MessageBoxIcon.Warning); }
                return;
            }
            if (busy) { Stop(); return; }
            await Export();
        }
        internal bool Complete => state == State.Finished;
        internal int Percent => percent;
        internal string Transcript => journal.ToString();
        internal async Task Export()
        {
            engine = new Engine();
            state = State.Running; clock.Restart(); timer.Start(); percent = 0;
            splitting = limited = false; parts = 0;
            message = ""; caption = T("STARTING");
            Write(F("LOG_EXPORT", Settings.Name.Trim()));
            Write(F("LOG_FOLDER", Settings.Output));
            foreach (string file in Settings.Files) Write(F("LOG_SOURCE", file));
            UpdateUI();
            try
            {
                await engine.RunAsync(home, Settings, new Progress<string>(OnLine));
                if (engine.Ok)
                {
                    state = State.Finished; percent = 100;
                    parts = engine.Parts;
                    limited = parts > 1 && engine.Connected != 7;
                    result = Directory.GetParent(engine.Result).Parent.FullName;
                    Write(F("LOG_INSTALLED", result));
                }
                else if (engine.Cancelled) state = State.Cancelled;
                else { state = State.Failed; message = engine.Error; }
            }
            catch (Exception ex) { state = State.Failed; message = ex.Message; Write(ex.ToString()); }
            clock.Stop(); timer.Stop(); engine = null;
            UpdateUI();
            if (closing) Close();
        }

        internal async void Stop()
        {
            if (state != State.Running) return;
            state = State.Stopping; Write(T("LOG_STOP")); UpdateUI();
            try { await engine.CancelAsync(); }
            catch (Exception ex)
            {
                if (state != State.Stopping || IsDisposed) return;
                state = State.Running; closing = false;
                Write(ex.Message); caption = T("LOG_STOP_FAIL");
                UpdateUI();
            }
        }

        private static string FileNoun(int count)
        {
            if (Current != "ru") return count == 1 ? T("FILE_ONE") : T("FILE_MANY");
            if (count % 100 >= 11 && count % 100 <= 14) return T("FILE_MANY");
            if (count % 10 == 1) return T("FILE_ONE");
            return count % 10 >= 2 && count % 10 <= 4 ? T("FILE_FEW") : T("FILE_MANY");
        }

        public static string SizeLabel(long bytes)
        {
            int u = 0;
            double n = bytes;
            while (n >= 1024 && u < 3) { n /= 1024; u++; }
            return n.ToString("0.#", Current == "ru" ? CultureInfo.GetCultureInfo("ru-RU") : CultureInfo.InvariantCulture) + " " + new[] { T("UNIT_B"), T("UNIT_KB"), T("UNIT_MB"), T("UNIT_GB") }[u];
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            if (e.ClipRectangle.IntersectsWith(R(0, 0, 1000, 100)))
            {
                Header(g, 1000);
                Logo(g, U(25), U(20), U(60));
                Art.Text(g, T("HEADING"), 103, 13, 340, 43, White, 28, true);
                Art.Text(g, T("SUBHEADING"), 104, 54, 352, 28, Hex(0xB9D2E5), 15);
            }
            if (e.ClipRectangle.IntersectsWith(R(24, 122, 570, 442))) PaintInput(g);
            if (e.ClipRectangle.IntersectsWith(R(612, 122, 364, 442))) PaintStages(g);
            if (e.ClipRectangle.IntersectsWith(R(0, 584, 1000, 90))) PaintStatus(g);
        }

        private void PaintInput(Graphics g)
        {
            Round(g, 24, 122, 570, 442, 13, White, Border);
            Art.Text(g, T("INPUT"), 46, 134, 196, 34, Ink, 19, true);
            if (Settings.Files.Count == 0)
            {
                Round(g, 46, 176, 526, 122, 10, BlueTint, hovering ? Blue : Hex(0xA6BFE6), true);
                Art.Text(g, hovering ? T("RELEASE") : T("DROP"), 54, 246, 510, 30, Muted, 14, false, TextFormatFlags.HorizontalCenter);
            }
            else Round(g, 46, 176, 526, 122, 8, White, hovering ? Blue : Border, hovering);
            Art.Text(g, T("MAP_NAME"), 46, 306, 330, 32, Ink, 15, true);
            Art.Text(g, T("MAP_MENU"), 390, 306, 182, 32, Quiet, 13, false, TextFormatFlags.Right);
            RegionName.Frame(g);
            Art.Text(g, T("OUTPUT"), 46, 391, 260, 32, Ink, 15, true);
            Art.Text(g, T("OUTPUT_SUB"), 280, 391, 292, 32, Quiet, 13, false, TextFormatFlags.Right);
            Destination.Frame(g);
            Rule(g, 46, 486, 526);
            Glyph(g, Symbol.Pin, 46, 513, 22, Blue);
            Art.Text(g, T("COORD_TITLE"), 78, 500, 274, 24, Ink, 15, true);
            string points = Settings.Center != null ? (Settings.Demo != null ? T("MANUAL") : T("CUSTOM_CENTER")) :
                Settings.Demo != null ? T("CUSTOM_ROUTE") : T("AUTO");
            Art.Text(g, F("COORD_STATUS", points), 78, 524, 274, 21, Muted, 13);
        }

        private void PaintStages(Graphics g)
        {
            Round(g, 612, 122, 364, 442, 13, White, Border);
            Art.Text(g, T("PROGRESS"), 634, 134, 236, 34, Ink, 19, true);
            var accent = state == State.Failed ? Red : state == State.Finished ? Green : Blue;
            Art.Text(g, percent + " %", 872, 134, 82, 34, accent, 19, true, TextFormatFlags.Right);
            Round(g, 634, 181, 320, 8, 4, Hex(0xE5EDF5));
            if (percent > 0) Round(g, 634, 181, (int)Math.Round(percent * 3.2), 8, 4, accent);
            int current = Array.FindLastIndex(splitting ? Engine.PartThresholds : Engine.Thresholds, n => percent >= n);
            var stages = splitting ? Engine.PartKeys : Engine.StageKeys;
            for (int i = 0; i < 5; i++)
            {
                int y = 215 + i * 53;
                bool ready = state == State.Finished || i < current;
                bool active = !ready && i == current && (busy || state == State.Failed);
                if (i < 4) Round(g, 650, y + 34, 2, 19, 0, ready ? Hex(0x83CFC3) : Border);
                Round(g, 634, y, 34, 34, 17, ready ? Hex(0xD6F8F0) : active ? accent : Back);
                if (ready) Glyph(g, Symbol.Check, 642, y + 8, 18, Green);
                else Art.Text(g, (i + 1).ToString(), 634, y - 1, 34, 34, active ? White : Muted, 14, true, TextFormatFlags.HorizontalCenter);
                Art.Text(g, T(stages[i]), 683, y, 270, 34, active ? accent : ready ? Green : Muted, 15, active || ready);
            }
            Rule(g, 634, 486, 320);
        }

        private void PaintStatus(Graphics g)
        {
            g.FillRectangle(Brushes.White, R(0, 584, 1000, 90)); Rule(g, 0, 584, 1000);
            string size = Settings.Files.Count == 0 ? "" : $"{Settings.Files.Count} {FileNoun(Settings.Files.Count)}   ·   {SizeLabel(list.Items.Cast<FileInfo>().Sum(f => f.Length))}";
            string line1, line2;
            Symbol icon = Symbol.Layers;
            Color color = Blue;
            switch (state)
            {
                case State.Finished:
                    icon = limited ? Symbol.Info : Symbol.Check;
                    color = limited ? Hex(0x9E5800) : Green;
                    line1 = (parts > 1 ? F(limited ? "PARTS_CREATED" : "PARTS_LINKED", parts.ToString()) : T("P_DONE"))
                        + "  ·  " + clock.Elapsed.ToString(@"hh\:mm\:ss");
                    line2 = limited ? T("PARTS_LIMITED") : result;
                    break;
                case State.Failed:
                    icon = Symbol.Info; color = Red; line1 = T("FAILED"); line2 = Worker(message); break;
                case State.Cancelled:
                    icon = Symbol.Stop; color = Quiet; line1 = T("P_CANCELLED"); line2 = T("RETRY"); break;
                case State.Running:
                case State.Stopping:
                    line1 = (state == State.Stopping ? T("STOPPING") : T("CREATING")) + "  ·  " + clock.Elapsed.ToString(@"hh\:mm\:ss");
                    line2 = state == State.Stopping ? T("WAIT") : caption; break;
                default:
                    string issue = Settings.Validate();
                    line1 = issue ?? T("READY");
                    line2 = message != "" ? message : size != "" ? size : T("NEIGHBORS");
                    if (message != "" || issue != null && Settings.Files.Count > 0) { icon = Symbol.Info; color = Red; }
                    break;
            }
            int width = state == State.Finished ? 448 : 638;
            Round(g, 24, 607, 42, 42, 11, color == Green ? Hex(0xD6F8F0) : color == Red ? Hex(0xFFF0F1) : BlueTint);
            Glyph(g, icon, 33, 616, 24, color);
            Art.Text(g, line1, 80, 601, width, 27, color == Red || color == Green ? color : Ink, 15, true);
            Art.Text(g, line2, 80, 628, width, 25, Muted, 14);
        }
    }
}
